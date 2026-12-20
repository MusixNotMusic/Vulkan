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
    float transmission;
    float ior;
    float thicknessScale;
    float attenuationDistance;
    float dispersion;
    float transmissionRoughness;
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
    vec4 skyTint;
} scene;

// Scene-set binding 1: WDAS cloud density volume (empty 1x1x1 volume when the
// cloud pass is disabled). Sampled by MATERIAL_PBR for cloud immersion.
layout(set = 0, binding = 1) uniform sampler3D uCloudVolume;

layout(location = 0) out vec4 outColor;

const int MATERIAL_UNLIT = 1;
const int MATERIAL_RING = 4;
const int MATERIAL_RECEIVES_RING_SHADOW = 16;
const int MATERIAL_PBR = 32;
const int MATERIAL_PBR_TRANSMISSIVE = 128;
const int MATERIAL_PBR_BTDF_ONLY = 256;
const int MATERIAL_PBR_BSSRDF = 512;
const int MATERIAL_PBR_WATER_POOL = 1024;
const int MATERIAL_PBR_POOL_TILES = 2048;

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

// ---------------------------------------------------------------------------
// Studio environment / stage helpers for the transmissive PBR (BTDF) lobe.
// The dragon scene uses a procedural studio sky texture for the visible
// background and the same studio softbox layout, plus an analytic checker
// floor trace, so refracted/reflected rays see consistent stage lighting
// without requiring a screen-space refraction pass.
// ---------------------------------------------------------------------------
vec3 studioEnvironment(vec3 dir, vec3 sunDir) {
    float up = clamp(dir.y, -1.0, 1.0);
    vec3 skyColor = scene.pbrSkyAmbient.rgb * 1.15;
    vec3 groundColor = scene.pbrGroundAmbient.rgb * 0.85;
    vec3 base = mix(groundColor, skyColor, smoothstep(-0.15, 0.55, up));
    float horizon = pow(1.0 - abs(up), 2.0);
    base += horizon * vec3(0.08, 0.085, 0.09);

    vec3 keyDir = normalize(vec3(0.62, 0.46, 0.63));
    vec3 fillDir = normalize(vec3(-0.58, 0.30, -0.76));
    float keyDot = max(dot(dir, keyDir), 0.0);
    float fillDot = max(dot(dir, fillDir), 0.0);
    float key = pow(keyDot, 18.0);
    float keyHalo = pow(keyDot, 3.0) * 0.28;
    float fill = pow(fillDot, 14.0);
    base += vec3(1.0, 0.91, 0.76) * (key * 3.6 + keyHalo * 0.8);
    base += vec3(0.38, 0.52, 0.76) * (fill * 1.25);

    float sun = max(dot(dir, sunDir), 0.0);
    base += scene.lightColor.rgb * scene.lightPosition.w *
            (pow(sun, 64.0) * 1.2 + pow(sun, 6.0) * 0.12);
    return base;
}

vec3 stageFloorColor(vec3 p, vec3 sunDir) {
    const float FLOOR_CELL = 0.6;
    vec2 cell = floor(p.xz / FLOOR_CELL);
    float parity = mod(cell.x + cell.y, 2.0);
    vec3 albedo = mix(vec3(0.155, 0.175, 0.210), vec3(0.0105, 0.0125, 0.0165), parity);
    float nDotL = max(sunDir.y, 0.0);
    vec3 sunColor = sunTint(sunDir) * scene.lightColor.rgb * scene.lightPosition.w * SUN_ENERGY;
    vec3 ambient = mix(scene.pbrGroundAmbient.rgb, scene.pbrSkyAmbient.rgb, 0.85);
    return albedo * (ambient + sunColor * nDotL / PI);
}

vec3 traceStageEnvironment(vec3 origin, vec3 dir, vec3 sunDir) {
    if (dir.y < -1.0e-4 && origin.y > 1.0e-4) {
        float t = -origin.y / dir.y;
        if (t > 0.0) {
            return stageFloorColor(origin + dir * t, sunDir);
        }
    }
    return studioEnvironment(dir, sunDir);
}

vec3 refractOrReflect(vec3 incident, vec3 normal, float eta, vec3 fallback) {
    vec3 r = refract(incident, normal, eta);
    float lenSq = dot(r, r);
    if (lenSq < 1.0e-8) {
        return fallback;
    }
    return r * inversesqrt(lenSq);
}

// ---------------------------------------------------------------------------
// Procedural water pool (MATERIAL_PBR_WATER_POOL)
//
// Demonstrates all three PBR transport lobes in one surface:
//   * BRDF : Fresnel-weighted GGX water surface reflection (sun highlight +
//            studio/outdoor sky environment) with animated procedural waves;
//   * BTDF : Snell refraction into the water volume, analytic pool basin
//            (mosaic tile floor/walls), Beer-Lambert spectral absorption and
//            sunlight attenuation, plus animated caustics on the tiles;
//   * BSSRDF: multiple-scattering volume in-scatter in the water interior
//            (depth/path-dependent diffused turquoise glow) approximating
//            subsurface scattering through the participating medium.
// ---------------------------------------------------------------------------
const float POOL_HALF_X = 4.0;
const float POOL_HALF_Z = 2.5;
const float POOL_WATER_Y = -0.10;
const float POOL_BOTTOM_Y = -1.50;
const float POOL_TILE_SIZE = 0.25;

vec3 poolSkyEnvironment(vec3 dir, vec3 sunDir) {
    float up = clamp(dir.y, 0.0, 1.0);
    vec3 zenith = vec3(0.025, 0.09, 0.26);
    vec3 horizon = vec3(0.20, 0.32, 0.46);
    vec3 lin = mix(horizon, zenith, pow(up, 0.52));
    float sunDot = max(dot(dir, sunDir), 0.0);
    float warm = pow(sunDot, 4.0) * 0.30 * max(0.0, 1.0 - up * 0.55);
    lin = mix(lin, vec3(0.55, 0.42, 0.28), warm);
    lin += scene.lightColor.rgb * scene.lightPosition.w *
           (pow(sunDot, 384.0) * 3.5 + pow(sunDot, 24.0) * 0.35 + pow(sunDot, 4.0) * 0.10);
    return lin * scene.skyTint.rgb;
}

vec3 poolWaveNormal(vec2 p, float t) {
    float p1 = dot(p, vec2(1.30, 0.35)) * 2.2 + t * 1.6;
    float p2 = dot(p, vec2(-0.55, 1.15)) * 3.1 - t * 2.0;
    float p3 = dot(p, vec2(0.90, -0.80)) * 4.3 + t * 2.5;
    float p4 = dot(p, vec2(0.30, 0.60)) * 6.7 - t * 3.0;
    float p5 = dot(p, vec2(-1.20, 0.20)) * 8.9 + t * 3.5;
    vec2 grad = vec2(1.30, 0.35) * 2.2 * 0.016 * cos(p1) +
                vec2(-0.55, 1.15) * 3.1 * 0.011 * cos(p2) +
                vec2(0.90, -0.80) * 4.3 * 0.007 * cos(p3) +
                vec2(0.30, 0.60) * 6.7 * 0.004 * cos(p4) +
                vec2(-1.20, 0.20) * 8.9 * 0.0022 * cos(p5);
    return normalize(vec3(-grad.x, 1.0, -grad.y));
}

vec3 poolTileAlbedo(vec3 p, vec3 normal, out vec2 tileUv) {
    if (abs(normal.y) > 0.5) {
        tileUv = p.xz;
    } else if (abs(normal.x) > 0.5) {
        tileUv = vec2(p.z, p.y);
    } else {
        tileUv = vec2(p.x, p.y);
    }
    vec2 cell = floor(tileUv / POOL_TILE_SIZE);
    vec2 f = fract(tileUv / POOL_TILE_SIZE);
    float edge = min(min(f.x, 1.0 - f.x), min(f.y, 1.0 - f.y));
    float grout = 1.0 - smoothstep(0.045, 0.085, edge);
    float h = hash13(vec3(cell, normal.x * 13.0 + normal.z * 29.0 + normal.y * 47.0));
    vec3 tile = vec3(0.04, 0.24, 0.42);
    if (h < 0.22) {
        tile = vec3(0.035, 0.20, 0.38);
    } else if (h < 0.50) {
        tile = vec3(0.09, 0.42, 0.60);
    } else if (h < 0.78) {
        tile = vec3(0.40, 0.70, 0.80);
    } else if (h < 0.93) {
        tile = vec3(0.72, 0.85, 0.88);
    } else {
        tile = vec3(0.11, 0.50, 0.58);
    }
    tile *= 0.82 + 0.36 * fract(h * 17.31);
    return mix(tile, vec3(0.18, 0.21, 0.22), grout);
}

float poolCaustics(vec2 uv, float t) {
    vec2 p = uv * 1.65;
    vec2 q = p + vec2(sin(p.y * 0.9 + t * 0.55), cos(p.x * 1.1 - t * 0.45)) * 0.65;
    float a = abs(sin(q.x * 2.3 + t * 1.05) + sin(q.y * 2.1 - t * 0.80));
    float b = abs(sin(q.x * 1.7 - t * 0.65) + sin(q.y * 1.9 + t * 0.75));
    float c = 1.0 / (0.55 + a * a + b * b);
    return clamp(pow(c, 1.35) * 0.30, 0.0, 2.2);
}

bool tracePoolInterior(vec3 origin, vec3 dir, out vec3 hitPos, out vec3 hitNormal, out float hitDist) {
    float best = 1.0e9;
    vec3 n = vec3(0.0, 1.0, 0.0);
    if (dir.y < -1.0e-5) {
        float tFloor = (POOL_BOTTOM_Y - origin.y) / dir.y;
        if (tFloor > 0.0 && tFloor < best) {
            best = tFloor;
            n = vec3(0.0, 1.0, 0.0);
        }
    }
    if (dir.x > 1.0e-5) {
        float t = (POOL_HALF_X - origin.x) / dir.x;
        if (t > 0.0 && t < best) {
            best = t;
            n = vec3(-1.0, 0.0, 0.0);
        }
    } else if (dir.x < -1.0e-5) {
        float t = (-POOL_HALF_X - origin.x) / dir.x;
        if (t > 0.0 && t < best) {
            best = t;
            n = vec3(1.0, 0.0, 0.0);
        }
    }
    if (dir.z > 1.0e-5) {
        float t = (POOL_HALF_Z - origin.z) / dir.z;
        if (t > 0.0 && t < best) {
            best = t;
            n = vec3(0.0, 0.0, -1.0);
        }
    } else if (dir.z < -1.0e-5) {
        float t = (-POOL_HALF_Z - origin.z) / dir.z;
        if (t > 0.0 && t < best) {
            best = t;
            n = vec3(0.0, 0.0, 1.0);
        }
    }
    if (best > 1.0e8) {
        hitPos = origin;
        hitNormal = n;
        hitDist = 0.0;
        return false;
    }
    hitPos = origin + dir * best;
    hitNormal = n;
    hitDist = best;
    return true;
}

vec3 poolTileLighting(vec3 hitPos, vec3 hitNormal, vec3 sunDir, vec3 sunColor, float t, vec3 sigma,
                      vec3 waterColor) {
    vec2 tileUv;
    vec3 tileAlbedo = poolTileAlbedo(hitPos, hitNormal, tileUv);
    float tileNDotL = max(dot(hitNormal, sunDir), 0.0);
    float sunPath = max(POOL_WATER_Y - hitPos.y, 0.0) / max(sunDir.y, 0.18);
    if (abs(hitNormal.y) < 0.5) {
        sunPath += 0.55;
    }
    vec3 sunT = exp(-sigma * sunPath * 0.70);
    float caustic = poolCaustics(tileUv, t);
    float causticFactor = 0.55 + 0.90 * caustic;
    vec3 directTile = sunColor * sunT * tileNDotL * causticFactor * sunVisibility(hitPos) * (1.0 / PI) * 0.82;
    vec3 ambientUnderwater = mix(scene.pbrGroundAmbient.rgb, scene.pbrSkyAmbient.rgb, 0.9) * 1.15 *
                             mix(vec3(1.0), waterColor, 0.30);
    return tileAlbedo * (directTile + ambientUnderwater * 0.75);
}

vec3 poolVolumeInScatter(float pathLen, vec3 sigma, vec3 waterColor, vec3 sunDir, vec3 sunColor, vec3 rayDir,
                         float visibility) {
    vec3 scatterTint = mix(waterColor, vec3(0.45, 0.85, 0.92), 0.55);
    float sigmaAvg = dot(sigma, vec3(1.0 / 3.0));
    float pathFactor = 1.0 - exp(-max(pathLen, 0.0) * sigmaAvg * 0.90);
    float scatterPhase = 0.65 + 0.35 * max(dot(rayDir, -sunDir), 0.0);
    float sunLevel = 0.35 + 0.25 * max(sunDir.y, 0.0);
    vec3 scatterLight = sunColor * visibility * sunLevel * scatterPhase +
                        scene.pbrSkyAmbient.rgb * 1.15;
    return scatterTint * scatterLight * pathFactor * 0.075;
}

float fresnelDielectricInternal(float cosI, float ior) {
    cosI = clamp(cosI, 0.0, 1.0);
    float eta = ior;  // water -> air
    float sinT2 = eta * eta * (1.0 - cosI * cosI);
    if (sinT2 >= 1.0) {
        return 1.0;  // total internal reflection
    }
    float cosT = sqrt(max(1.0 - sinT2, 0.0));
    float rs = (eta * cosI - cosT) / max(eta * cosI + cosT, 1.0e-5);
    float rp = (cosI - eta * cosT) / max(cosI + eta * cosT, 1.0e-5);
    return clamp(0.5 * (rs * rs + rp * rp), 0.0, 1.0);
}

// Ray leaving the water surface upward into air: passes through the deck hole
// to the sky, or hits the underside of the surrounding stone deck/coping.
vec3 traceOutsidePool(vec3 origin, vec3 dir, vec3 sunDir) {
    if (dir.y > 1.0e-4) {
        float tDeck = -origin.y / dir.y;  // deck plane y = 0
        if (tDeck > 0.0) {
            vec3 hit = origin + dir * tDeck;
            bool insideHole = abs(hit.x) < 3.94 && abs(hit.z) < 2.44;
            bool underDeck = abs(hit.x) < 13.0 && abs(hit.z) < 10.0;
            if (underDeck && !insideHole) {
                vec3 stone = vec3(0.27, 0.245, 0.205);
                vec3 ambient = mix(scene.pbrGroundAmbient.rgb, scene.pbrSkyAmbient.rgb, 0.30);
                return stone * (ambient * 0.65 + vec3(0.012, 0.010, 0.008));
            }
        }
    }
    return poolSkyEnvironment(dir, sunDir);
}

vec3 shadePoolWater(vec3 worldPosition, vec3 viewDir, vec3 lightDir, vec3 sunDir) {
    float t = scene.skyParams.x;
    vec3 N = poolWaveNormal(worldPosition.xz, t);
    float nDotV = max(dot(N, viewDir), 1.0e-4);

    float brdfW = clamp(pc.specular, 0.0, 1.0);
    float btdfW = clamp(pc.baseColor.a, 0.0, 1.0);
    float bssW = clamp(pc.transmission, 0.0, 1.0);
    float ior = clamp(pc.ior, 1.05, 2.0);
    float f0Scalar = (ior - 1.0) / (ior + 1.0);
    f0Scalar *= f0Scalar;
    vec3 f0 = vec3(f0Scalar);
    float roughness = clamp(pc.roughness, 0.02, 1.0);

    vec3 sunColor = sunTint(sunDir) * scene.lightColor.rgb * scene.lightPosition.w * SUN_ENERGY;
    float visibility = sunVisibility(worldPosition);

    if (scene.cameraPosition.y < POOL_WATER_Y) {
        // Underwater camera at the underside of the water surface. Exact
        // internal Fresnel + Snell window: rays within the critical angle see
        // the outside world through refraction; steeper rays undergo total
        // internal reflection and mirror the underwater tiled basin. BRDF
        // (reflection), BTDF (Snell transmission to outside) and BSSRDF
        // (camera-to-surface volume in-scatter) compose per mode weights.
        vec3 waterColor = clamp(pc.baseColor.rgb, vec3(0.01), vec3(1.0));
        vec3 sigma = -log(waterColor) * (1.0 / max(pc.attenuationDistance, 0.05));
        vec3 rd = -viewDir;
        float cosI = clamp(dot(rd, N), 0.0, 1.0);
        float Fint = fresnelDielectricInternal(cosI, ior);
        vec3 T = refract(rd, -N, ior);
        vec3 outside = vec3(0.0);
        if (dot(T, T) > 1.0e-6) {
            outside = traceOutsidePool(worldPosition, normalize(T), sunDir);
        }

        vec3 Rdir = reflect(rd, N);
        if (Rdir.y > -0.02) {
            Rdir.y = -0.02;
            Rdir = normalize(Rdir);
        }
        vec3 hitPos;
        vec3 hitNormal;
        float hitDist;
        bool hit = tracePoolInterior(worldPosition, Rdir, hitPos, hitNormal, hitDist);
        vec3 reflectedTile = vec3(0.0);
        if (hit) {
            vec3 tileLit = poolTileLighting(hitPos, hitNormal, sunDir, sunColor, t, sigma, waterColor);
            reflectedTile = tileLit * exp(-sigma * hitDist);
        }
        vec3 reflectedScene = reflectedTile +
                              poolVolumeInScatter(hitDist, sigma, waterColor, sunDir, sunColor, Rdir, visibility) * bssW;

        float camDist = distance(scene.cameraPosition.xyz, worldPosition);
        vec3 viewTCam = exp(-sigma * camDist);
        vec3 camInScatter = poolVolumeInScatter(camDist, sigma, waterColor, sunDir, sunColor, rd, visibility);
        if (brdfW > 0.5 && btdfW < 0.01 && bssW < 0.01) {
            return reflectedScene * (Fint + 0.35 * (1.0 - Fint)) * viewTCam;
        }
        vec3 surfaceColor = reflectedScene * Fint * brdfW + outside * (1.0 - Fint) * btdfW;
        return surfaceColor * viewTCam + camInScatter * bssW;
    }

    // ---- BRDF: water surface GGX reflection + sky environment --------------
    vec3 R = reflect(-viewDir, N);
    R.y = max(R.y, 0.03);
    R = normalize(R);
    vec3 envRefl = poolSkyEnvironment(R, sunDir);
    vec3 Fv = fresnelSchlick(nDotV, f0);
    float nDotL = max(dot(N, lightDir), 0.0);
    vec3 H = normalize(viewDir + lightDir);
    float nDotH = max(dot(N, H), 0.0);
    float vDotH = max(dot(viewDir, H), 0.0);
    float D = distributionGGX(nDotH, roughness);
    float G = geometrySmith(nDotV, nDotL, roughness);
    vec3 F = fresnelSchlick(vDotH, f0);
    vec3 specDirect = (D * G * F) / max(4.0 * nDotV * nDotL, 1.0e-4) * sunColor * nDotL * visibility;
    vec3 reflection = envRefl * Fv * mix(0.95, 0.45, roughness * roughness) + specDirect;

    // ---- BTDF: Snell refraction into the pool + analytic basin --------------
    vec3 incident = -viewDir;
    vec3 T = refract(incident, N, 1.0 / ior);
    if (dot(T, T) < 1.0e-6) {
        T = reflect(incident, N);
    }
    T = normalize(T);
    if (T.y > -0.02) {
        T.y = -0.02;
        T = normalize(T);
    }

    vec3 hitPos;
    vec3 hitNormal;
    float hitDist;
    bool hit = tracePoolInterior(worldPosition, T, hitPos, hitNormal, hitDist);
    vec3 waterColor = clamp(pc.baseColor.rgb, vec3(0.01), vec3(1.0));
    vec3 sigma = -log(waterColor) * (1.0 / max(pc.attenuationDistance, 0.05));
    vec3 viewT = exp(-sigma * hitDist);

    vec3 transmittedTile = vec3(0.0);
    if (hit) {
        vec3 tileLit = poolTileLighting(hitPos, hitNormal, sunDir, sunColor, t, sigma, waterColor);
        transmittedTile = tileLit * viewT;
    }

    // ---- BSSRDF: multiple-scattering volume in-scatter (participating medium)
    vec3 inScatter = poolVolumeInScatter(hitDist, sigma, waterColor, sunDir, sunColor, T, visibility);

    // ---- Energy composition per requested lobe ------------------------------
    vec3 transmitted = (vec3(1.0) - Fv) * (transmittedTile * btdfW + inScatter * bssW);
    vec3 color;
    if (brdfW > 0.5 && btdfW < 0.01 && bssW < 0.01) {
        // BRDF-only inspection: opaque reflective water surface
        vec3 deepTint = mix(waterColor, vec3(0.02, 0.08, 0.12), 0.45) *
                        (scene.pbrSkyAmbient.rgb + scene.pbrGroundAmbient.rgb) * 1.4;
        color = envRefl * (Fv + 0.42 * (1.0 - Fv)) + specDirect + deepTint * 0.22;
    } else {
        color = reflection * brdfW + transmitted;
    }
    return color;
}

// Underwater pool wall/floor tiles (MATERIAL_PBR_POOL_TILES). Seen directly by
// an underwater camera; from above they are hidden behind the opaque water
// surface. Applies tile lighting, caustics, camera-path water absorption and
// optional BSSRDF volume in-scatter along the camera-to-tile path.
vec3 shadePoolInterior(vec3 worldPosition, vec3 geometricNormal, vec3 viewDir, vec3 sunDir) {
    float t = scene.skyParams.x;
    vec3 N = normalize(geometricNormal);
    vec3 waterColor = clamp(pc.baseColor.rgb, vec3(0.01), vec3(1.0));
    vec3 sigma = -log(waterColor) * (1.0 / max(pc.attenuationDistance, 0.05));
    vec3 sunColor = sunTint(sunDir) * scene.lightColor.rgb * scene.lightPosition.w * SUN_ENERGY;
    float visibility = sunVisibility(worldPosition);
    vec3 tileLit = poolTileLighting(worldPosition, N, sunDir, sunColor, t, sigma, waterColor);
    float camDist = distance(scene.cameraPosition.xyz, worldPosition);
    vec3 viewT = exp(-sigma * camDist);
    float bssW = clamp(pc.transmission, 0.0, 1.0);
    vec3 inScatter = poolVolumeInScatter(camDist, sigma, waterColor, sunDir, sunColor, -viewDir, visibility);
    return tileLit * viewT + inScatter * bssW;
}

vec3 shadePbr(vec3 worldPosition, vec3 geometricNormal, vec3 viewDir, vec3 lightDir, vec3 sunDir) {
    vec4 baseSample = texture(uTexture, vUV);
    vec4 auxSample = texture(uAuxTexture, vUV);

    bool isSubsurface = (pc.materialFlags & MATERIAL_PBR_BSSRDF) != 0;
    bool isTransmissive = !isSubsurface && (pc.materialFlags & MATERIAL_PBR_TRANSMISSIVE) != 0;
    bool btdfOnly = isTransmissive && (pc.materialFlags & MATERIAL_PBR_BTDF_ONLY) != 0;
    bool usesThicknessAlpha = isTransmissive || isSubsurface;

    vec3 surfaceTint = baseSample.rgb * vColor;
    vec3 albedo = usesThicknessAlpha ? surfaceTint : surfaceTint * pc.baseColor.rgb;
    float roughness = usesThicknessAlpha ? clamp(pc.roughness, 0.02, 1.0)
                                         : clamp(baseSample.a * pc.roughness, 0.045, 1.0);
    float metallic = usesThicknessAlpha ? 0.0 : clamp(auxSample.a * pc.metallic, 0.0, 1.0);
    float transmission = isTransmissive ? clamp(pc.transmission, 0.0, 1.0) : 0.0;
    float subsurfaceStrength = isSubsurface ? clamp(pc.transmission, 0.0, 1.0) : 0.0;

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
    vec3 halfVector = normalize(viewDir + lightDir);
    float vDotH = max(dot(viewDir, halfVector), 0.0);
    float nDotH = max(dot(normal, halfVector), 0.0);

    float ior = usesThicknessAlpha ? clamp(pc.ior, 1.0 + 1.0e-3, 3.0) : 1.5;
    float f0Scalar = (ior - 1.0) / (ior + 1.0);
    f0Scalar *= f0Scalar;
    vec3 f0 = usesThicknessAlpha ? vec3(f0Scalar) : mix(vec3(0.04), albedo, metallic);

    float visibility = sunVisibility(worldPosition);
    vec3 sunColor = sunTint(sunDir) * scene.lightColor.rgb * scene.lightPosition.w * SUN_ENERGY;

    float D = distributionGGX(nDotH, roughness);
    float G = geometrySmith(nDotV, nDotL, roughness);
    vec3 F = fresnelSchlick(vDotH, f0);
    vec3 specular = (D * G * F) / max(4.0 * nDotV * nDotL, 1.0e-4);
    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    // For dielectric transmission the surface diffuse is extinguished by the
    // BTDF lobe; for BSSRDF the standard diffuse term is replaced entirely by
    // the subsurface diffusion lobe below.
    float diffuseTransmissionScale = isSubsurface ? 0.0 : (isTransmissive ? max(0.0, 1.0 - transmission) : 1.0);
    vec3 directDiffuse = kD * albedo / PI * sunColor * nDotL * visibility * diffuseTransmissionScale;
    vec3 directSpecular = specular * sunColor * nDotL * visibility;

    // Hemispheric ambient: sky irradiance from above, bounce (cloud sea) below.
    float upness = smoothstep(-1.0, 1.0, normal.y);
    vec3 hemi = mix(scene.pbrGroundAmbient.rgb, scene.pbrSkyAmbient.rgb, upness);
    hemi *= 0.75 + 0.35 * max(dot(normal, sunDir), 0.0);
    vec3 ambientDiffuse = albedo * (1.0 - metallic) * hemi * diffuseTransmissionScale;

    vec3 R = reflect(-viewDir, normal);
    vec3 fEnv = f0 + (max(vec3(1.0 - roughness), f0) - f0) * pow(clamp(1.0 - nDotV, 0.0, 1.0), 5.0);
    float specOcclusion = mix(1.0, 0.30, roughness * roughness);
    vec3 envColor;
    vec3 ambientSpecular;
    if (usesThicknessAlpha) {
        float roughnessBlur = clamp(roughness * pc.transmissionRoughness, 0.0, 0.85);
        vec3 reflDir = normalize(mix(R, normal, roughnessBlur));
        envColor = traceStageEnvironment(worldPosition, reflDir, sunDir);
        ambientSpecular = envColor * fEnv * mix(0.90, 0.35, roughness * roughness);
    } else {
        float rUp = smoothstep(-0.35, 0.55, R.y);
        envColor = mix(scene.pbrGroundAmbient.rgb, scene.pbrSkyAmbient.rgb, rUp);
        ambientSpecular = envColor * fEnv * specOcclusion;
    }

    vec3 color = directDiffuse + directSpecular + ambientDiffuse + ambientSpecular;

    if (isTransmissive && transmission > 1.0e-4) {
        vec3 Nface = dot(normal, viewDir) >= 0.0 ? normal : -normal;
        float roughnessMix = clamp(roughness * pc.transmissionRoughness, 0.0, 0.85);
        float thickness = max(baseSample.a, 0.0) * max(pc.thicknessScale, 0.0);
        vec3 attenuationColor = clamp(pc.baseColor.rgb, vec3(1.0e-3), vec3(1.0));
        vec3 sigma = -log(attenuationColor) * (1.0 / max(pc.attenuationDistance, 1.0e-4));
        vec3 volumeT = exp(-sigma * thickness);

        vec3 incident = -viewDir;
        vec3 fallback = reflect(incident, Nface);
        float dispersion = clamp(pc.dispersion, 0.0, 0.12);
        vec3 transmittedEnv;
        if (dispersion > 1.0e-4) {
            vec3 rR = refractOrReflect(incident, Nface, 1.0 / (ior * (1.0 - dispersion)), fallback);
            vec3 rG = refractOrReflect(incident, Nface, 1.0 / ior, fallback);
            vec3 rB = refractOrReflect(incident, Nface, 1.0 / (ior * (1.0 + dispersion)), fallback);
            rR = normalize(mix(rR, incident, roughnessMix));
            rG = normalize(mix(rG, incident, roughnessMix));
            rB = normalize(mix(rB, incident, roughnessMix));
            vec3 envR = traceStageEnvironment(worldPosition, rR, sunDir);
            vec3 envG = traceStageEnvironment(worldPosition, rG, sunDir);
            vec3 envB = traceStageEnvironment(worldPosition, rB, sunDir);
            transmittedEnv = vec3(envR.r, envG.g, envB.b);
        } else {
            vec3 r = refractOrReflect(incident, Nface, 1.0 / ior, fallback);
            r = normalize(mix(r, incident, roughnessMix));
            transmittedEnv = traceStageEnvironment(worldPosition, r, sunDir);
        }

        vec3 Fv = fresnelSchlick(nDotV, f0);
        vec3 btdf = (vec3(1.0) - Fv) * transmission * volumeT * transmittedEnv;

        // Approximate forward (back-lit) direct transmission through the
        // volume: strongest when the sun is behind the dragon relative to the
        // view direction, tinted by the same Beer-Lambert volume transmittance.
        float backLight = max(dot(-Nface, lightDir), 0.0);
        vec3 directTransmission = sunColor * visibility * transmission * volumeT * attenuationColor *
                                  (0.06 + 0.35 * backLight) * 0.22;

        if (btdfOnly) {
            color = btdf + directTransmission;
        } else {
            color += btdf + directTransmission;
        }
    } else if (btdfOnly) {
        color = vec3(0.0);
    }

    // BSSRDF subsurface scattering approximation:
    //   * replaces the standard diffuse BRDF with wrapped multi-scattering
    //     diffusion (light bleeds around the terminator);
    //   * wavelength-dependent Beer-Lambert absorption from the thickness map
    //     gives thin features brighter scattering and thick cores deeper color;
    //   * a back/forward translucent lobe transports light that entered from
    //     the far side of the object toward the viewer (windowing/backlit glow);
    //   * dielectric Fresnel (1 - F) controls how much light enters the volume.
    if (isSubsurface && subsurfaceStrength > 1.0e-4) {
        vec3 scatterColor = clamp(pc.baseColor.rgb, vec3(1.0e-3), vec3(1.0));
        float thickness = max(baseSample.a, 0.0) * max(pc.thicknessScale, 0.0);
        vec3 sigma = -log(scatterColor) * (1.0 / max(pc.attenuationDistance, 1.0e-4));
        vec3 thinTrans = exp(-sigma * thickness * 0.50);

        // Wrapped diffuse approximates multiple scattering around the
        // terminator instead of a hard Lambert cutoff.
        float wrap = 0.55;
        float wrapDot = clamp((dot(normal, lightDir) + wrap) / (1.0 + wrap), 0.0, 1.0);
        vec3 Nface = dot(normal, viewDir) >= 0.0 ? normal : -normal;
        float backLight = max(dot(-Nface, lightDir), 0.0);
        float forwardView = clamp(dot(viewDir, -lightDir), 0.0, 1.0);

        // Grazing back-light travels a longer path through the interior.
        float thinPath = thickness / max(backLight * 0.85 + 0.15, 0.15);
        vec3 backTrans = exp(-sigma * thinPath);

        // Multiple-scattering albedo boost for bright saturated scattering.
        vec3 multiScatterAlbedo = scatterColor / max(vec3(1.0) - scatterColor * 0.60, vec3(0.05));

        // Keep the secondary scattering energy well below the direct BRDF
        // highlight: diffuse transport is normalized by 1/PI and attenuated by
        // the multiple-scattering albedo, while the forward lobe is a subtle
        // back-lit rim/volume glow.
        float sssScale = 0.36;
        vec3 diffuseIrradiance = sunColor * visibility * wrapDot * (1.0 / PI) * sssScale;
        vec3 hemiIn = mix(scene.pbrGroundAmbient.rgb, scene.pbrSkyAmbient.rgb,
                          smoothstep(-0.6, 0.8, normal.y)) * 1.35;
        vec3 volumeLight = diffuseIrradiance * (0.55 + 0.45 * thinTrans) +
                           hemiIn * (0.55 + 0.45 * thinTrans) * (0.75 + 0.25 * nDotV) * sssScale * 1.25;
        vec3 subsurface = multiScatterAlbedo * volumeLight;

        vec3 forwardLight = sunColor * visibility * backTrans *
                            (0.25 + 0.75 * backLight) * (0.35 + 0.65 * forwardView) *
                            (1.0 / PI) * sssScale * 0.90;
        subsurface += multiScatterAlbedo * forwardLight * 0.60;

        vec3 Fv = fresnelSchlick(nDotV, f0);
        subsurface *= (vec3(1.0) - Fv);
        color += subsurface * subsurfaceStrength;
    }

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
        if ((pc.materialFlags & MATERIAL_PBR_WATER_POOL) != 0) {
            color = shadePoolWater(vWorldPosition, viewDir, lightDir, lightDir);
        } else if ((pc.materialFlags & MATERIAL_PBR_POOL_TILES) != 0) {
            color = shadePoolInterior(vWorldPosition, normal, viewDir, lightDir);
        } else {
            color = shadePbr(vWorldPosition, normal, viewDir, lightDir, lightDir);
        }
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
