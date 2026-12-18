#version 460

layout(location = 0) in vec3 vWorldPosition;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec2 vUV;
layout(location = 3) in vec3 vColor;

// Set 1 binding 0: base color (sRGB). For MATERIAL_PBR: RGB = albedo, A = roughness.
layout(set = 1, binding = 0) uniform sampler2D uTexture;
// Set 1 binding 1: auxiliary map (bound via attachAuxTexture). For MATERIAL_PBR:
// RGB = tangent-space normal (linear), A = metallic.
layout(set = 1, binding = 1) uniform sampler2D uAuxTexture;

layout(push_constant) uniform PushConstants {
    mat4 model;
    vec4 baseColor;
    int materialFlags;
    float specular;
    float emissive;
    float roughness;
    float metallic;
    float padding;
} pc;

layout(set = 0, binding = 0) uniform Scene {
    mat4 viewProj;
    mat4 inverseViewProj;
    vec4 cameraPosition;
    vec4 lightPosition;
    vec4 lightColor;
    vec4 ambient;
    ivec4 flags;
    vec4 skyParams;
    vec4 ringCenter;
    vec4 ringNormal;
    vec4 ringParams;
    vec4 occluders[16];
    vec4 cloudShape;
    vec4 cloudLook;
    vec4 cloudQuality;
    vec4 pbrSkyAmbient;
    vec4 pbrGroundAmbient;
    vec4 pbrFog;
} scene;

// Scene-set binding 1: WDAS cloud density volume (empty 1x1x1 volume when the
// cloud pass is disabled). Sampled by MATERIAL_PBR for cloud immersion.
layout(set = 0, binding = 1) uniform sampler3D uCloudVolume;

layout(location = 0) out vec4 outColor;

const int MATERIAL_UNLIT = 1;
const int MATERIAL_RING = 4;
const int MATERIAL_RECEIVES_RING_SHADOW = 16;
const int MATERIAL_PBR = 32;

const float PI = 3.14159265359;
const float SUN_ENERGY = 12.5;
// Same world-space bounding box as shaders/cloud.frag.
const vec3 CLOUD_VOLUME_MIN = vec3(-4000.0, 700.0, -4912.0);
const vec3 CLOUD_VOLUME_SIZE = vec3(8000.0, 5440.0, 9824.0);
const float CLOUD_EXTINCTION = 0.013;

vec3 acesToneMap(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

// Analytic soft shadow from spherical bodies. This gives eclipse shadows and
// self-shadowing of the night side without any shadow map resolution limits.
float sunVisibility(vec3 worldPosition) {
    vec3 toSun = scene.lightPosition.xyz - worldPosition;
    float distanceToSun = length(toSun);
    vec3 lightDir = toSun / max(distanceToSun, 1.0e-5);
    float visibility = 1.0;

    for (int i = 0; i < 16; ++i) {
        if (i >= scene.flags.x) {
            break;
        }
        vec4 occluder = scene.occluders[i];
        vec3 toCenter = occluder.xyz - worldPosition;
        float alongRay = dot(toCenter, lightDir);
        if (alongRay <= 0.0 || alongRay >= distanceToSun) {
            continue;
        }

        float distanceSquared = max(dot(toCenter, toCenter) - alongRay * alongRay, 0.0);
        float distanceToAxis = sqrt(distanceSquared);
        float radius = occluder.w;
        float soft = smoothstep(radius * 0.88, radius * 1.18, distanceToAxis);
        visibility = min(visibility, soft);
    }
    return visibility;
}

// ---------------------------------------------------------------------------
// PBR helpers (Cook-Torrance GGX metallic-roughness)
// ---------------------------------------------------------------------------
float distributionGGX(float nDotH, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float d = nDotH * nDotH * (a2 - 1.0) + 1.0;
    return a2 / max(PI * d * d, 1.0e-7);
}

float geometrySmith(float nDotV, float nDotL, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    float gv = nDotV / (nDotV * (1.0 - k) + k);
    float gl = nDotL / (nDotL * (1.0 - k) + k);
    return gv * gl;
}

vec3 fresnelSchlick(float cosTheta, vec3 f0) {
    float t = pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
    return f0 + (1.0 - f0) * t;
}

// ---------------------------------------------------------------------------
// Cloud integration helpers (mirror the scattering model of cloud.frag)
// ---------------------------------------------------------------------------
float cloudDensityLod(vec3 p, float lod) {
    vec3 uvw = (p - CLOUD_VOLUME_MIN) / CLOUD_VOLUME_SIZE;
    if (any(lessThan(uvw, vec3(0.0))) || any(greaterThan(uvw, vec3(1.0)))) {
        return 0.0;
    }
    float encoded = textureLod(uCloudVolume, uvw, lod).r;
    return encoded * encoded;
}

float henyeyGreenstein(float cosTheta, float g) {
    float g2 = g * g;
    float denominator = max(1.0 + g2 - 2.0 * g * cosTheta, 1.0e-4);
    return (1.0 - g2) / (4.0 * PI * pow(denominator, 1.5));
}

float cloudPhase(float cosTheta, float silver) {
    float base = 0.62 * henyeyGreenstein(cosTheta, 0.55) +
                 0.31 * henyeyGreenstein(cosTheta, -0.20) + 0.07;
    return base + henyeyGreenstein(cosTheta, 0.92) * 0.30 * silver;
}

float multiScatterTransmittance(float opticalDepth) {
    return 0.54 * exp(-opticalDepth * 0.90) +
           0.26 * exp(-opticalDepth * 0.42) +
           0.13 * exp(-opticalDepth * 0.18) +
           0.07 * exp(-opticalDepth * 0.055);
}

vec3 sunTint(vec3 sunDir) {
    float t = smoothstep(0.0, 0.32, sunDir.y);
    return mix(vec3(1.0, 0.58, 0.30), vec3(1.0, 0.98, 0.92), t);
}

// Radiance of the cloud sea around point p, matched to cloud.frag.
vec3 cloudRadiance(vec3 p, vec3 sunDir, vec3 viewDir, float densityHint) {
    float densityScale = scene.cloudShape.y;
    float silver = scene.cloudLook.w;
    vec3 sunColor = sunTint(sunDir) * scene.lightColor.rgb * scene.lightPosition.w * SUN_ENERGY;
    float cosTheta = dot(-viewDir, sunDir);
    float phase = cloudPhase(cosTheta, silver);
    float opticalDepth = max(densityHint, 0.35) * 70.0 * densityScale * CLOUD_EXTINCTION;
    float lightTransmittance = multiScatterTransmittance(opticalDepth);
    vec3 ambientSky = vec3(0.034, 0.054, 0.094);
    float heightFraction = clamp((p.y - CLOUD_VOLUME_MIN.y) / CLOUD_VOLUME_SIZE.y, 0.0, 1.0);
    float ambientOcclusion = mix(0.55, 1.0, smoothstep(0.0, 0.45, heightFraction));
    vec3 radiance = vec3(0.98) * (sunColor * phase * lightTransmittance + ambientSky * ambientOcclusion);
    return radiance;
}

float hash13(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return fract((p.x + p.y) * p.z);
}

float valueNoise3(vec3 p) {
    vec3 i = floor(p);
    vec3 f = fract(p);
    vec3 u = f * f * (3.0 - 2.0 * f);
    float n000 = hash13(i);
    float n100 = hash13(i + vec3(1.0, 0.0, 0.0));
    float n010 = hash13(i + vec3(0.0, 1.0, 0.0));
    float n110 = hash13(i + vec3(1.0, 1.0, 0.0));
    float n001 = hash13(i + vec3(0.0, 0.0, 1.0));
    float n101 = hash13(i + vec3(1.0, 0.0, 1.0));
    float n011 = hash13(i + vec3(0.0, 1.0, 1.0));
    float n111 = hash13(i + vec3(1.0, 1.0, 1.0));
    float nx00 = mix(n000, n100, u.x);
    float nx10 = mix(n010, n110, u.x);
    float nx01 = mix(n001, n101, u.x);
    float nx11 = mix(n011, n111, u.x);
    return mix(mix(nx00, nx10, u.y), mix(nx01, nx11, u.y), u.z);
}

float fbm3(vec3 p) {
    float sum = 0.0;
    float amplitude = 0.5;
    for (int i = 0; i < 4; ++i) {
        sum += valueNoise3(p) * amplitude;
        p = p * 2.03 + vec3(17.1, 3.7, 9.2);
        amplitude *= 0.5;
    }
    return sum;
}

// Local, animated cloud-surface density around the cloud deck height
// (scene.pbrFog.x = deck height, .y = thickness, .z = strength).
// Returns a normalised density in [0, 1] (0 = clear air, 1 = deep inside cloud).
float localCloudDensity(vec3 p) {
    float deck = scene.pbrFog.x;
    float thickness = max(scene.pbrFog.y, 0.05);
    float t = scene.skyParams.x;
    float wind = 0.6 + 0.4 * scene.cloudLook.x;
    vec3 q = vec3(p.x * 0.62 + t * 0.09 * wind, p.y * 0.95 + t * 0.015, p.z * 0.62 - t * 0.045 * wind);
    float billow = fbm3(q);
    // Fine wisps drifting through the larger billows.
    float wisp = fbm3(q * 2.7 + vec3(-t * 0.16 * wind, 5.3, t * 0.06));
    float surface = deck + (billow - 0.5) * thickness * 1.5 + (wisp - 0.5) * thickness * 0.35;
    float depth = (surface - p.y) / thickness;
    return clamp(smoothstep(-0.28, 0.82, depth), 0.0, 1.0);
}

// Integrates cloud fog between point p and the camera. `toCamera` points from
// the fragment toward the eye. Returns transmittance and the in-scattered
// cloud radiance that sits between the fragment and the camera.
void cloudFogAt(vec3 p, vec3 toCamera, vec3 sunDir, out float transmittance, out vec3 fogColor) {
    transmittance = 1.0;
    fogColor = vec3(0.0);
    if (scene.flags.y == 0) {
        return;
    }
    float strength = scene.pbrFog.z;
    float densityScale = scene.cloudShape.y;

    // 1) Coarse WDAS density: if the fragment is literally inside the cloud
    //    body, accumulate optical depth over the first few metres to camera.
    float realDensity = cloudDensityLod(p, 0.0);
    if (realDensity > 0.002 && densityScale > 0.0) {
        float localTau = 0.0;
        float stepSize = 1.6;
        for (int i = 0; i < 10; ++i) {
            vec3 q = p + toCamera * (stepSize * (float(i) + 0.5));
            float d = cloudDensityLod(q, 0.0);
            localTau += d * stepSize * densityScale * CLOUD_EXTINCTION;
            if (d <= 0.0) {
                break;
            }
        }
        float tReal = exp(-localTau);
        float densityHint = max(realDensity, 0.25);
        vec3 radiance = cloudRadiance(p, sunDir, toCamera, densityHint);
        fogColor = radiance * (1.0 - tReal);
        transmittance = tReal;
    }

    // 2) Local billowing cloud surface around the deck height: smooth sub-voxel
    //    detail so the character can sink into the cloud top gracefully.
    if (strength > 0.0) {
        float thickness = max(scene.pbrFog.y, 0.05);
        float depth = (scene.pbrFog.x - p.y) / thickness;
        // Quick reject: only pixels within a few thicknesses of the deck.
        if (depth > -2.2 && depth < 2.6) {
            const int FOG_STEPS = 9;
            float marchLength = thickness * 2.6;
            float dt = marchLength / float(FOG_STEPS);
            float sigma = 1.15 * strength / thickness;
            float tau = 0.0;
            float weight = 0.0;
            float weightSum = 0.0;
            for (int i = 0; i < FOG_STEPS; ++i) {
                float s = dt * (float(i) + 0.5);
                vec3 q = p + toCamera * s;
                float d = localCloudDensity(q);
                tau += d * dt * sigma;
                weight += d;
                weightSum += 1.0;
                if (q.y > scene.pbrFog.x + thickness * 1.9) {
                    break;
                }
            }
            float tLocal = exp(-tau);
            if (tLocal < 0.999) {
                vec3 radiance = cloudRadiance(p, sunDir, toCamera, max(realDensity, weight / max(weightSum, 1.0)));
                // Combined: local fog sits in front of whatever real-density fog remains.
                fogColor = fogColor * tLocal + radiance * (1.0 - tLocal);
                transmittance *= tLocal;
            }
        }
    }
}

vec3 shadePbr(vec3 worldPosition, vec3 geometricNormal, vec3 viewDir, vec3 lightDir, vec3 sunDir) {
    vec4 baseSample = texture(uTexture, vUV);
    vec4 auxSample = texture(uAuxTexture, vUV);

    vec3 albedo = baseSample.rgb * pc.baseColor.rgb * vColor;
    float roughness = clamp(baseSample.a * pc.roughness, 0.045, 1.0);
    float metallic = clamp(auxSample.a * pc.metallic, 0.0, 1.0);

    // Tangent-space normal -> world space using a derivative cotangent frame
    // (the mesh vertex layout carries no explicit tangents).
    vec3 nTex = auxSample.rgb * 2.0 - 1.0;
    nTex.xy *= 1.0;  // packed maps follow the OpenGL (Y+) convention
    vec3 N = normalize(geometricNormal);
    vec3 dp1 = dFdx(worldPosition);
    vec3 dp2 = dFdy(worldPosition);
    vec2 duv1 = dFdx(vUV);
    vec2 duv2 = dFdy(vUV);
    vec3 dp2perp = cross(dp2, N);
    vec3 dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float invMax = inversesqrt(max(max(dot(T, T), dot(B, B)), 1.0e-12));
    mat3 tbn = mat3(T * invMax, B * invMax, N);
    vec3 normal = normalize(tbn * nTex);
    if (dot(normal, viewDir) < 0.0 && dot(normal, N) < 0.0) {
        // Keep normal maps from flipping the surface fully backwards.
        normal = normalize(normal + N * 0.5);
    }

    float nDotV = max(dot(normal, viewDir), 1.0e-4);
    float nDotL = max(dot(normal, lightDir), 0.0);
    float vDotH = max(dot(viewDir, normalize(viewDir + lightDir)), 0.0);
    float nDotH = max(dot(normal, normalize(viewDir + lightDir)), 0.0);

    vec3 f0 = mix(vec3(0.04), albedo, metallic);
    float visibility = sunVisibility(worldPosition);
    vec3 sunColor = sunTint(sunDir) * scene.lightColor.rgb * scene.lightPosition.w * SUN_ENERGY;

    float D = distributionGGX(nDotH, roughness);
    float G = geometrySmith(nDotV, nDotL, roughness);
    vec3 F = fresnelSchlick(vDotH, f0);
    vec3 specular = (D * G * F) / max(4.0 * nDotV * nDotL, 1.0e-4);
    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    vec3 direct = (kD * albedo / PI + specular) * sunColor * nDotL * visibility;

    // Hemispheric ambient: sky irradiance from above, bounce (cloud sea) below.
    float upness = smoothstep(-1.0, 1.0, normal.y);
    vec3 hemi = mix(scene.pbrGroundAmbient.rgb, scene.pbrSkyAmbient.rgb, upness);
    // Sun-facing hemisphere picks up additional sky glow.
    hemi *= 0.75 + 0.35 * max(dot(normal, sunDir), 0.0);
    vec3 ambientDiffuse = albedo * (1.0 - metallic) * hemi;

    vec3 R = reflect(-viewDir, normal);
    float rUp = smoothstep(-0.35, 0.55, R.y);
    vec3 envColor = mix(scene.pbrGroundAmbient.rgb, scene.pbrSkyAmbient.rgb, rUp);
    vec3 fEnv = f0 + (max(vec3(1.0 - roughness), f0) - f0) * pow(clamp(1.0 - nDotV, 0.0, 1.0), 5.0);
    float specOcclusion = mix(1.0, 0.30, roughness * roughness);
    vec3 ambientSpecular = envColor * fEnv * specOcclusion;

    vec3 color = direct + ambientDiffuse + ambientSpecular;

    // Cloud immersion: fog the fragment toward the local cloud radiance.
    float fogTransmittance = 1.0;
    vec3 fogColor = vec3(0.0);
    cloudFogAt(worldPosition, viewDir, sunDir, fogTransmittance, fogColor);
    color = color * fogTransmittance + fogColor;

    return color;
}

void main() {
    vec4 texel = texture(uTexture, vUV);
    bool isPbr = (pc.materialFlags & MATERIAL_PBR) != 0;
    vec3 albedo = texel.rgb * pc.baseColor.rgb * vColor;
    float alpha = isPbr ? 1.0 : texel.a * pc.baseColor.a;

    vec3 color;
    if ((pc.materialFlags & MATERIAL_UNLIT) != 0) {
        color = albedo * max(pc.emissive, 0.0);
    } else if (isPbr) {
        vec3 normal = normalize(vNormal);
        vec3 toLight = scene.lightPosition.xyz - vWorldPosition;
        vec3 lightDir = normalize(toLight);
        vec3 viewDir = normalize(scene.cameraPosition.xyz - vWorldPosition);
        color = shadePbr(vWorldPosition, normal, viewDir, lightDir, lightDir);
    } else {
        vec3 normal = normalize(vNormal);
        vec3 toLight = scene.lightPosition.xyz - vWorldPosition;
        vec3 lightDir = normalize(toLight);
        vec3 toCamera = scene.cameraPosition.xyz - vWorldPosition;
        vec3 viewDir = normalize(toCamera);

        float nDotL = max(dot(normal, lightDir), 0.0);
        float visibility = sunVisibility(vWorldPosition);

        // A soft, banded shadow from Saturn's ring plane onto the planet.
        if ((pc.materialFlags & MATERIAL_RECEIVES_RING_SHADOW) != 0 && scene.ringParams.z > 0.0) {
            vec3 ringNormal = normalize(scene.ringNormal.xyz);
            float denominator = dot(lightDir, ringNormal);
            if (abs(denominator) > 1.0e-4) {
                float distanceToSun = length(toLight);
                float t = dot(scene.ringCenter.xyz - vWorldPosition, ringNormal) / denominator;
                if (t > 0.0 && t < distanceToSun) {
                    vec3 hit = vWorldPosition + lightDir * t;
                    vec3 radialVector = hit - scene.ringCenter.xyz;
                    radialVector -= ringNormal * dot(radialVector, ringNormal);
                    float radial = length(radialVector);
                    float inner = scene.ringParams.x;
                    float outer = scene.ringParams.y;
                    if (radial > inner && radial < outer) {
                        float bands = 0.74 + 0.26 * sin(radial * 22.0);
                        float edge = smoothstep(inner, inner * 1.03, radial) *
                                     (1.0 - smoothstep(outer * 0.97, outer, radial));
                        visibility *= 1.0 - clamp(bands * edge * scene.ringParams.z, 0.0, 0.75);
                    }
                }
            }
        }

        if ((pc.materialFlags & MATERIAL_RING) != 0) {
            // Thin ring sheets are lit from both sides.
            nDotL = abs(dot(normal, lightDir));
            visibility *= 0.85;
        }

        vec3 diffuse = albedo * scene.lightColor.rgb * nDotL * visibility;
        vec3 ambient = albedo * scene.ambient.rgb;

        // Soft studio fill from the camera, so night sides still reveal their
        // terrain instead of becoming completely black silhouettes.
        float viewFacing = max(dot(normal, viewDir), 0.0);
        vec3 fill = albedo * vec3(0.16f, 0.18f, 0.24f) * (0.30 + 0.70 * viewFacing) * 0.85;

        vec3 halfVector = normalize(lightDir + viewDir);
        float shininess = exp2(mix(2.0, 8.0, 1.0 - pc.roughness));
        float specular = pow(max(dot(normal, halfVector), 0.0), shininess) * pc.specular * visibility;
        vec3 specularColor = scene.lightColor.rgb * specular;

        float rim = pow(1.0 - viewFacing, 3.0) * 0.10 * visibility;
        vec3 rimColor = scene.lightColor.rgb * rim;

        color = ambient + fill + diffuse + specularColor + rimColor;
    }

    color *= scene.ambient.w;
    color = acesToneMap(color);
    outColor = vec4(color, clamp(alpha, 0.0, 1.0));
}
