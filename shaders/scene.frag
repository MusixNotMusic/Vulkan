#version 460

#ifndef BVH_ACCEL_VARIANT
#define BVH_ACCEL_VARIANT 0
#endif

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
const int MATERIAL_PBR_GLASS_DSDF = 4096;
const int MATERIAL_PBR_BVH_SCENE = 8192;
const int MATERIAL_PBR_SAMPLING_SCENE = 16384;
const int MATERIAL_PBR_RAYDIFF_SCENE = 32768;
const int MATERIAL_PBR_TEXMAPPING_SCENE = 65536;
const int MATERIAL_PBR_IMAGETEX_SCENE = 131072;
const int MATERIAL_PBR_BUMPFLOOR_SCENE = 262144;
const int MATERIAL_PBR_DRAGONFOG_SCENE = 524288;
const int MATERIAL_PBR_DRAGONFOG_FOG = 1048576;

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
    // Keep this in lock-step with sky.frag (and the generated pool_sky.png
    // gradient) so the sky seen through the underwater Snell window matches
    // the real sky background when the camera crosses the water surface.
    float up = clamp(dir.y, 0.0, 1.0);
    vec3 zenith = vec3(0.025, 0.09, 0.26);
    vec3 horizon = vec3(0.20, 0.32, 0.46);
    vec3 lin = mix(horizon, zenith, pow(up, 0.52));
    if (dir.y < 0.0) {
        float depth = min(1.0, -dir.y / 0.55);
        lin = mix(lin, vec3(0.04, 0.045, 0.055), depth);
    }
    float sunDot = max(dot(dir, sunDir), 0.0);
    vec3 glow = scene.lightColor.rgb * scene.lightPosition.w *
                (pow(sunDot, 900.0) * 1.15 + pow(sunDot, 64.0) * 0.055 + pow(sunDot, 8.0) * 0.012);
    return (lin + glow) * scene.skyTint.rgb;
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
    // Use the quantised axis-aligned face normal in the hash: tiny per-pixel
    // interpolation jitter in the normalised interpolated normal otherwise
    // pushes hash tiles near a palette threshold across the boundary and
    // produces screen-horizontal stripe artifacts inside bright tiles.
    vec3 faceNormal = round(normal);
    float h = hash13(vec3(cell, faceNormal.x * 13.0 + faceNormal.z * 29.0 + faceNormal.y * 47.0));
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

// Dry / wet tile lighting for the pool wall band above the waterline (also
// used by refracted rays that hit the pool wall between the water surface and
// the deck). Wetness darkens the tile and adds a soft sheen near the waterline.
vec3 poolDryTileLighting(vec3 hitPos, vec3 hitNormal, vec3 sunDir, vec3 sunColor) {
    vec2 tileUv;
    vec3 albedo = poolTileAlbedo(hitPos, hitNormal, tileUv);
    float nDotL = max(dot(hitNormal, sunDir), 0.0);
    float visibility = sunVisibility(hitPos);
    vec3 direct = sunColor * nDotL * visibility * (1.0 / PI) * 0.82;
    vec3 ambient = mix(scene.pbrGroundAmbient.rgb, scene.pbrSkyAmbient.rgb, 0.75) * 0.88;
    float above = max(hitPos.y - POOL_WATER_Y, 0.0);
    float wet = 1.0 - smoothstep(0.015, 0.16, above);
    vec3 wetAlbedo = albedo * mix(1.0, 0.66, wet);
    vec3 V = normalize(scene.cameraPosition.xyz - hitPos);
    vec3 H = normalize(V + sunDir);
    float spec = pow(max(dot(hitNormal, H), 0.0), 64.0) * wet * visibility;
    vec3 sheen = scene.pbrSkyAmbient.rgb * (0.10 * wet);
    return wetAlbedo * (direct + ambient) + sunColor * spec * 0.30 + sheen;
}

// Ray leaving the water surface upward into air: passes through the deck hole
// to the sky, hits the tile wall band above the waterline, or hits the
// underside of the surrounding stone deck/coping.
vec3 traceOutsidePool(vec3 origin, vec3 dir, vec3 sunDir, vec3 sunColor) {
    if (dir.y > 1.0e-4) {
        // Nearest vertical tile wall between waterline and deck.
        float tWall = 1.0e9;
        vec3 wallN = vec3(0.0);
        if (dir.x > 1.0e-5) {
            float tw = (POOL_HALF_X - origin.x) / dir.x;
            if (tw > 0.0 && tw < tWall) {
                vec3 h = origin + dir * tw;
                if (abs(h.z) <= POOL_HALF_Z && h.y > POOL_WATER_Y - 0.02 && h.y <= 0.0001) {
                    tWall = tw;
                    wallN = vec3(-1.0, 0.0, 0.0);
                }
            }
        } else if (dir.x < -1.0e-5) {
            float tw = (-POOL_HALF_X - origin.x) / dir.x;
            if (tw > 0.0 && tw < tWall) {
                vec3 h = origin + dir * tw;
                if (abs(h.z) <= POOL_HALF_Z && h.y > POOL_WATER_Y - 0.02 && h.y <= 0.0001) {
                    tWall = tw;
                    wallN = vec3(1.0, 0.0, 0.0);
                }
            }
        }
        if (dir.z > 1.0e-5) {
            float tw = (POOL_HALF_Z - origin.z) / dir.z;
            if (tw > 0.0 && tw < tWall) {
                vec3 h = origin + dir * tw;
                if (abs(h.x) <= POOL_HALF_X && h.y > POOL_WATER_Y - 0.02 && h.y <= 0.0001) {
                    tWall = tw;
                    wallN = vec3(0.0, 0.0, -1.0);
                }
            }
        } else if (dir.z < -1.0e-5) {
            float tw = (-POOL_HALF_Z - origin.z) / dir.z;
            if (tw > 0.0 && tw < tWall) {
                vec3 h = origin + dir * tw;
                if (abs(h.x) <= POOL_HALF_X && h.y > POOL_WATER_Y - 0.02 && h.y <= 0.0001) {
                    tWall = tw;
                    wallN = vec3(0.0, 0.0, 1.0);
                }
            }
        }

        float tDeck = -origin.y / dir.y;  // deck plane y = 0
        if (tDeck > 0.0) {
            vec3 hit = origin + dir * tDeck;
            bool insideHole = abs(hit.x) < 3.94 && abs(hit.z) < 2.44;
            bool underDeck = abs(hit.x) < 13.0 && abs(hit.z) < 10.0;
            if (tWall < tDeck) {
                vec3 h = origin + dir * tWall;
                h.y = clamp(h.y, POOL_WATER_Y, 0.0);
                return poolDryTileLighting(h, wallN, sunDir, sunColor);
            }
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
            outside = traceOutsidePool(worldPosition, normalize(T), sunDir, sunColor);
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

// Pool wall/floor tiles (MATERIAL_PBR_POOL_TILES). Below the waterline they
// are seen by an underwater camera (water absorption, caustics and optional
// BSSRDF in-scatter); the wall band above the waterline is visible from the
// air side and uses dry/wet tile shading so the basin closes up to the deck.
vec3 shadePoolInterior(vec3 worldPosition, vec3 geometricNormal, vec3 viewDir, vec3 sunDir) {
    float t = scene.skyParams.x;
    vec3 N = normalize(geometricNormal);
    vec3 sunColor = sunTint(sunDir) * scene.lightColor.rgb * scene.lightPosition.w * SUN_ENERGY;
    if (worldPosition.y > POOL_WATER_Y) {
        return poolDryTileLighting(worldPosition, N, sunDir, sunColor);
    }
    vec3 waterColor = clamp(pc.baseColor.rgb, vec3(0.01), vec3(1.0));
    vec3 sigma = -log(waterColor) * (1.0 / max(pc.attenuationDistance, 0.05));
    float visibility = sunVisibility(worldPosition);
    vec3 tileLit = poolTileLighting(worldPosition, N, sunDir, sunColor, t, sigma, waterColor);
    float camDist = distance(scene.cameraPosition.xyz, worldPosition);
    vec3 viewT = exp(-sigma * camDist);
    float bssW = clamp(pc.transmission, 0.0, 1.0);
    vec3 inScatter = poolVolumeInScatter(camDist, sigma, waterColor, sunDir, sunColor, -viewDir, visibility);
    return tileLit * viewT + inScatter * bssW;
}

// ---------------------------------------------------------------------------
// DSDF (Dirac-delta scattering distribution) glass cup with water on a table
// (MATERIAL_PBR_GLASS_DSDF, ABI v7)
//
// The whole scene is ray traced procedurally by a camera-facing full-screen
// quad. Every glass/water/air boundary is a perfectly smooth dielectric
// interface whose DSDF is a pair of Dirac delta distributions:
//   BRDF: f_r(wi -> wo) = F(theta) * delta(wo - reflect(wi)) / |cos(theta_o)|
//   BTDF: f_t(wi -> wo) = (1-F(theta)) * delta(wo - refract(wi)) * eta^2 / |cos(theta_o)|
// so reflection/refraction have no blur lobe at all (roughness 0). The ray
// tracer deterministically splits each incident ray into the Fresnel-weighted
// Dirac reflection and refraction branches (iterative stack, up to 5 interface
// events), producing the sharp glints, thick-base refraction, inverted
// secondary reflections and total internal reflection of a complex glass cup.
// The cup is an analytic SDF shell (outer cylinder minus open cavity) filled by
// a water cylinder region; Beer-Lambert absorption and optional scattering act
// inside glass and water.
//
// Field mapping for MATERIAL_PBR_GLASS_DSDF (MeshDraw):
//   textureId      -> uTexture    = equirect studio environment (sRGB, repeat)
//   attachAuxTexture -> uAuxTexture = table wood albedo (sRGB) + roughness A
//   baseColor.rgb  = water absorption tint (Beer-Lambert color)
//   baseColor.a    = water fill fraction 0..1
//   specular       = DSDF mode: 0 full (delta BRDF+BTDF), 1 delta-BRDF only,
//                    2 delta-BTDF only
//   transmission   = water volume scattering weight (0..1)
//   ior            = glass index of refraction (1.5)
//   thicknessScale = glass absorption density multiplier (1.0)
//   attenuationDistance = water absorption distance in metres
//   dispersion     = RGB spectral dispersion strength (0..0.05)
// ---------------------------------------------------------------------------
const int GC_AIR = 0;
const int GC_GLASS = 1;
const int GC_WATER = 2;
const float GC_TABLE_Y = 0.75;
const float GC_TABLE_THICK = 0.045;
const float GC_CUP_R = 0.043;
const float GC_CUP_H = 0.125;
const float GC_CAVITY_R = 0.038;
const float GC_CAVITY_BASE = 0.020;
const float GC_WATER_IOR = 1.333;
const float GC_HIT_EPS = 0.00012;
const float GC_PROBE = 0.00032;
const float GC_RAY_OFFSET = 0.00035;
const vec3 GC_GLASS_SIGMA_BASE = vec3(9.0, 2.6, 4.6);
const int GC_MAX_STACK = 12;
const float GC_CUP_EDGE = 0.0035;

// Interior room that surrounds the still life: warm plaster/wainscot walls,
// wooden floorboards, ceiling and wooden-framed windows on three walls. The
// default camera looks into the back-wall window corner.
const float GC_ROOM_MINX = -2.35;
const float GC_ROOM_MAXX = 2.45;
const float GC_ROOM_MINZ = -2.10;
const float GC_ROOM_MAXZ = 2.70;
const float GC_ROOM_CEIL = 2.65;
const float GC_BASEBOARD_H = 0.12;
const float GC_WAINSCOT_H = 0.78;
const float GC_CHAIRRAIL_H = 0.84;
const float GC_WINDOW_FRAME = 0.075;
const float GC_WINDOW_SILL = 0.110;
const float GC_WINDOW_BAR = 0.020;

// Rounded tumbler shell: a rounded cylinder (slightly rounded rim and base
// edge) minus the open inner cavity. The SDF gradient stays well defined on
// the rounded edge for smooth specular highlights.
float gcSdOuter(vec3 p) {
    vec3 q = p - vec3(0.0, GC_TABLE_Y + GC_CUP_H * 0.5, 0.0);
    float rad = length(q.xz);
    vec2 d = vec2(rad - (GC_CUP_R - GC_CUP_EDGE), abs(q.y) - (GC_CUP_H * 0.5 - GC_CUP_EDGE));
    return length(max(d, vec2(0.0))) + min(max(d.x, d.y), 0.0) - GC_CUP_EDGE;
}

float gcSdCavity(vec3 p) {
    vec3 q = p - vec3(0.0, GC_TABLE_Y, 0.0);
    return max(length(q.xz) - GC_CAVITY_R, GC_CAVITY_BASE - q.y);
}

float gcSdGlass(vec3 p) {
    return max(gcSdOuter(p), -gcSdCavity(p));
}

float gcSdWater(vec3 p, float waterY) {
    if (waterY <= GC_CAVITY_BASE + 1.0e-4) {
        return 1.0;
    }
    vec3 q = p - vec3(0.0, GC_TABLE_Y, 0.0);
    return max(length(q.xz) - GC_CAVITY_R, max(GC_CAVITY_BASE - q.y, q.y - waterY));
}

int gcMediumAt(vec3 p, float waterY) {
    if (gcSdWater(p, waterY) < 0.0) {
        return GC_WATER;
    }
    if (gcSdGlass(p) < 0.0) {
        return GC_GLASS;
    }
    return GC_AIR;
}

vec3 gcNormalGlass(vec3 p) {
    const float e = 0.00022;
    const vec2 k = vec2(1.0, -1.0);
    return normalize(k.xyy * gcSdGlass(p + k.xyy * e) +
                     k.yyx * gcSdGlass(p + k.yyx * e) +
                     k.yxy * gcSdGlass(p + k.yxy * e) +
                     k.xxx * gcSdGlass(p + k.xxx * e));
}

vec3 gcNormalWater(vec3 p, float waterY) {
    const float e = 0.00022;
    const vec2 k = vec2(1.0, -1.0);
    vec3 n = normalize(k.xyy * gcSdWater(p + k.xyy * e, waterY) +
                       k.yyx * gcSdWater(p + k.yyx * e, waterY) +
                       k.yxy * gcSdWater(p + k.yxy * e, waterY) +
                       k.xxx * gcSdWater(p + k.xxx * e, waterY));
    vec3 q = p - vec3(0.0, GC_TABLE_Y, 0.0);
    if (n.y > 0.25 && abs(q.y - waterY) < 0.004) {
        float t = scene.skyParams.x;
        float nx = cos(q.x * 220.0 + q.z * 95.0 + t * 2.6) * 0.020 +
                   cos(q.x * 80.0 - q.z * 165.0 - t * 1.8) * 0.012;
        float nz = cos(q.z * 240.0 + q.x * 75.0 - t * 2.2) * 0.020 +
                   cos(q.z * 90.0 - q.x * 150.0 + t * 2.3) * 0.012;
        n = normalize(vec3(n.x - nx, n.y, n.z - nz));
    }
    return n;
}

bool gcRayHitsCupSphere(vec3 ro, vec3 rd, float radius) {
    vec3 c = vec3(0.0, GC_TABLE_Y + GC_CUP_H * 0.5, 0.0);
    vec3 oc = ro - c;
    float b = dot(oc, rd);
    float cc = dot(oc, oc) - radius * radius;
    float h = b * b - cc;
    if (h < 0.0) {
        return false;
    }
    return cc <= 0.0 || (-b - sqrt(h)) > 0.0;
}

bool gcRayHitsCupBounding(vec3 ro, vec3 rd) {
    return gcRayHitsCupSphere(ro, rd, 0.086);
}

// Sphere trace through air toward the glass/water union. Works both outside
// the cup and inside the empty part of the cavity (the open cup mouth lets
// air rays reach the inner wall and water surface).
float gcTraceAirToCup(vec3 o, vec3 d, float waterY, float tMax) {
    float t = 0.0;
    for (int i = 0; i < 72; ++i) {
        vec3 p = o + d * t;
        float sd = min(gcSdGlass(p), gcSdWater(p, waterY));
        if (sd < GC_HIT_EPS) {
            return t;
        }
        t += max(sd * 0.85, 0.00025);
        if (t >= tMax) {
            break;
        }
    }
    return -1.0;
}

vec3 gcSunColor(vec3 sunDir) {
    return sunTint(sunDir) * scene.lightColor.rgb * scene.lightPosition.w * SUN_ENERGY;
}

vec3 gcEnvRadianceLod(vec3 dir, vec3 sunDir, float lod) {
    float u = atan(dir.z, dir.x) / (2.0 * PI) + 0.5;
    float v = acos(clamp(dir.y, -1.0, 1.0)) / PI;
    vec3 c = textureLod(uTexture, vec2(u, v), lod).rgb;
    c *= 1.04 * scene.skyTint.rgb;
    float s = max(dot(dir, sunDir), 0.0);
    vec3 glow = scene.lightColor.rgb * scene.lightPosition.w * scene.skyTint.rgb *
                (pow(s, 420.0) * 2.4 + pow(s, 24.0) * 0.04);
    return c + glow * exp(-lod * 0.45);
}

vec3 gcEnvRadiance(vec3 dir, vec3 sunDir) {
    return gcEnvRadianceLod(dir, sunDir, 0.0);
}

vec3 gcWoodAlbedo(vec3 p, vec3 n, out float roughness) {
    vec2 uv;
    float shade = 1.0;
    if (abs(n.y) > 0.5) {
        // Tabletop: three walnut boards running along X with darker seams.
        float z = p.z + 0.27;
        float board = floor(clamp(z / 0.18, 0.0, 2.0));
        float zl = z - board * 0.18;
        float seam = smoothstep(0.0, 0.0055, zl) * (1.0 - smoothstep(0.1745, 0.18, zl));
        uv = vec2(p.x * 1.55 + board * 0.37 + 0.13, p.z * 2.70 + board * 0.23 + 0.31);
        shade = mix(0.16, 1.0, seam) * (0.91 + 0.065 * board);
    } else if (abs(n.x) > 0.5) {
        uv = vec2(p.y * 2.4, p.z * 2.1) + vec2(0.41, 0.17);
    } else {
        uv = vec2(p.y * 2.4, p.x * 2.1) + vec2(0.07, 0.53);
    }
    vec4 t = textureLod(uAuxTexture, uv, 0.0);
    roughness = clamp(t.a, 0.16, 0.70);
    return t.rgb * shade;
}

// Procedural daylight garden / sky seen through the room windows.
vec3 gcOutdoorRadiance(vec3 dir, vec3 sunDir) {
    vec3 d = normalize(dir);
    float y = d.y;
    float az = atan(d.z, d.x);
    vec3 hor = vec3(0.96, 0.95, 0.90);
    vec3 zen = vec3(0.15, 0.39, 0.86);
    float t = pow(clamp(y * 4.0 + 0.08, 0.0, 1.0), 0.72);
    vec3 col = mix(hor, zen, t);
    float s = max(dot(d, sunDir), 0.0);
    col += scene.lightColor.rgb * scene.lightPosition.w * scene.skyTint.rgb *
           (pow(s, 900.0) * 7.0 + pow(s, 40.0) * 0.55 + pow(s, 6.0) * 0.10);
    // Fair-weather cumulus clouds: three octaves with crisp edges.
    vec2 cp = d.xz / max(y + 0.50, 0.26);
    float n1 = valueNoise3(vec3(cp * 4.2 + vec2(3.1, -1.7), 0.37));
    float n2 = valueNoise3(vec3(cp * 8.6 - vec2(1.4, 2.2), 1.91));
    float n3 = valueNoise3(vec3(cp * 16.5 + vec2(0.7, 4.3), 3.13));
    float cl = n1 * 0.55 + n2 * 0.30 + n3 * 0.15;
    float cloudMask = smoothstep(0.525, 0.615, cl + (y - 0.09) * 0.35) *
                      smoothstep(0.040, 0.075, y);
    vec3 cloudCol = vec3(1.12, 1.09, 1.02) * (0.86 + 0.28 * cl);
    col = mix(col, cloudCol, cloudMask * 0.88);
    // Distant hazy blue-green hills.
    float hillH = 0.056 + 0.020 * valueNoise3(vec3(az * 1.9, 0.4, 2.1)) + 0.008 * sin(az * 6.0 + 0.5);
    float hillVar = valueNoise3(vec3(az * 3.8, 1.1, 0.7));
    vec3 hillCol = mix(vec3(0.27, 0.39, 0.37), vec3(0.40, 0.51, 0.44), hillVar);
    float hillMask = (1.0 - smoothstep(hillH - 0.005, hillH + 0.005, y)) * smoothstep(0.015, 0.03, y);
    col = mix(col, hillCol, hillMask * 0.90);
    // Garden tree line / hedge in the lower band, with leafy silhouette bumps.
    float treeH = 0.038 + 0.016 * valueNoise3(vec3(az * 3.7, 0.9, 1.3)) +
                  0.007 * valueNoise3(vec3(az * 19.0, 2.2, 3.1)) +
                  0.005 * sin(az * 41.0 + 0.7);
    float leaf = smoothstep(0.25, 0.78, valueNoise3(vec3(az * 20.0, y * 34.0, 2.7)));
    vec3 trees = mix(vec3(0.022, 0.062, 0.020), vec3(0.100, 0.195, 0.055), leaf) +
                 vec3(0.018, 0.030, 0.010) * scene.lightColor.rgb;
    float treeMask = (1.0 - smoothstep(treeH - 0.005, treeH + 0.005, y)) *
                     smoothstep(-0.015, 0.003, y);
    col = mix(col, trees, treeMask);
    float lawnMask = 1.0 - smoothstep(-0.035, -0.005, y);
    vec3 lawn = vec3(0.115, 0.225, 0.070) * (0.80 + 0.32 * valueNoise3(vec3(d.xz * 19.0, 2.3)));
    col = mix(col, lawn, lawnMask);
    return col * 0.86;
}

// The room has one large window: on the back wall (wall 0). The other walls
// are solid white plaster, so all daylight enters through this single window.
void gcWindowSpec(int wall, out vec2 center, out vec2 halfExt) {
    if (wall == 0) {
        center = vec2(-0.45, 1.64);
        halfExt = vec2(0.85, 0.78);
    } else {
        center = vec2(0.0, 0.0);
        halfExt = vec2(0.0, 0.0);
    }
}

vec2 gcWallUV(vec3 p, int wall) {
    if (wall == 1 || wall == 3) {
        return vec2(p.z, p.y);
    }
    return vec2(p.x, p.y);
}

int gcWallFromNormal(vec3 n) {
    if (n.z > 0.5) return 0;
    if (n.x < -0.5) return 1;
    if (n.z < -0.5) return 2;
    if (n.x > 0.5) return 3;
    return -1;
}

// outerMask: inside the wooden window casing rect; glassMask: inside a glass
// pane (casing and 2x2 muntin bars removed). `soft` feathers edges in metres.
void gcWindowMasks(vec2 uv, int wall, float soft, out float outerMask, out float glassMask) {
    vec2 c;
    vec2 h;
    gcWindowSpec(wall, c, h);
    if (h.x <= 0.0) {
        outerMask = 0.0;
        glassMask = 0.0;
        return;
    }
    vec2 d = abs(uv - c);
    outerMask = (1.0 - smoothstep(h.x - soft, h.x + soft, d.x)) *
                (1.0 - smoothstep(h.y - soft, h.y + soft, d.y));
    float ix = 1.0 - smoothstep(h.x - GC_WINDOW_FRAME - soft, h.x - GC_WINDOW_FRAME + soft, d.x);
    float iyTop = 1.0 - smoothstep(h.y - GC_WINDOW_FRAME - soft, h.y - GC_WINDOW_FRAME + soft, d.y);
    float yBottom = c.y - h.y + GC_WINDOW_SILL;
    float yTop = c.y + h.y - GC_WINDOW_FRAME;
    float iyBottom = smoothstep(yBottom - soft, yBottom + soft, uv.y);
    float barX = smoothstep(GC_WINDOW_BAR - soft, GC_WINDOW_BAR + soft, d.x);
    // 2 columns x 3 rows of panes (two horizontal muntins).
    float rowH = (yTop - yBottom) / 3.0;
    float barY1 = smoothstep(GC_WINDOW_BAR - soft, GC_WINDOW_BAR + soft, abs(uv.y - (yBottom + rowH)));
    float barY2 = smoothstep(GC_WINDOW_BAR - soft, GC_WINDOW_BAR + soft, abs(uv.y - (yBottom + 2.0 * rowH)));
    glassMask = outerMask * ix * iyTop * iyBottom * barX * barY1 * barY2;
}

// Exit distance of a ray leaving the room box from the inside.
float gcRoomExit(vec3 ro, vec3 rd, out vec3 nOut) {
    float best = 1.0e9;
    nOut = vec3(0.0, 1.0, 0.0);
    float t;
    if (rd.x > 1.0e-6) {
        t = (GC_ROOM_MAXX - ro.x) / rd.x;
        if (t > 1.0e-4 && t < best) { best = t; nOut = vec3(-1.0, 0.0, 0.0); }
    } else if (rd.x < -1.0e-6) {
        t = (GC_ROOM_MINX - ro.x) / rd.x;
        if (t > 1.0e-4 && t < best) { best = t; nOut = vec3(1.0, 0.0, 0.0); }
    }
    if (rd.y > 1.0e-6) {
        t = (GC_ROOM_CEIL - ro.y) / rd.y;
        if (t > 1.0e-4 && t < best) { best = t; nOut = vec3(0.0, -1.0, 0.0); }
    } else if (rd.y < -1.0e-6) {
        t = (0.0 - ro.y) / rd.y;
        if (t > 1.0e-4 && t < best) { best = t; nOut = vec3(0.0, 1.0, 0.0); }
    }
    if (rd.z > 1.0e-6) {
        t = (GC_ROOM_MAXZ - ro.z) / rd.z;
        if (t > 1.0e-4 && t < best) { best = t; nOut = vec3(0.0, 0.0, -1.0); }
    } else if (rd.z < -1.0e-6) {
        t = (GC_ROOM_MINZ - ro.z) / rd.z;
        if (t > 1.0e-4 && t < best) { best = t; nOut = vec3(0.0, 0.0, 1.0); }
    }
    return best > 1.0e8 ? -1.0 : best;
}

// Soft sunlight patch from a room window: trace from p toward the sun to the
// room boundary and test whether that exit lands on a glass pane.
float gcSunPatch(vec3 p, vec3 sunDir) {
    vec3 nOut;
    float t = gcRoomExit(p, sunDir, nOut);
    if (t < 0.0) {
        return 0.0;
    }
    int wall = gcWallFromNormal(nOut);
    if (wall < 0 || wall > 2) {
        return 0.0;
    }
    vec3 pe = p + sunDir * t;
    float outerMask;
    float glassMask;
    gcWindowMasks(gcWallUV(pe, wall), wall, 0.025, outerMask, glassMask);
    return glassMask;
}

float gcBoxHit(vec3 ro, vec3 rd, vec3 c, vec3 h, out vec3 n) {
    vec3 safe = vec3(
        abs(rd.x) > 1.0e-7 ? rd.x : (rd.x >= 0.0 ? 1.0e-7 : -1.0e-7),
        abs(rd.y) > 1.0e-7 ? rd.y : (rd.y >= 0.0 ? 1.0e-7 : -1.0e-7),
        abs(rd.z) > 1.0e-7 ? rd.z : (rd.z >= 0.0 ? 1.0e-7 : -1.0e-7));
    vec3 inv = 1.0 / safe;
    vec3 o = ro - c;
    vec3 t0 = (-h - o) * inv;
    vec3 t1 = (h - o) * inv;
    vec3 tmin = min(t0, t1);
    vec3 tmax = max(t0, t1);
    float tNear = max(max(tmin.x, tmin.y), tmin.z);
    float tFar = min(min(tmax.x, tmax.y), tmax.z);
    n = vec3(0.0);
    if (tNear > tFar || tFar < 1.0e-4 || tNear < 1.0e-4) {
        return -1.0;
    }
    if (tNear == tmin.x) {
        n = vec3(rd.x < 0.0 ? 1.0 : -1.0, 0.0, 0.0);
    } else if (tNear == tmin.y) {
        n = vec3(0.0, rd.y < 0.0 ? 1.0 : -1.0, 0.0);
    } else {
        n = vec3(0.0, 0.0, rd.z < 0.0 ? 1.0 : -1.0);
    }
    return tNear;
}

// External (non-cup) scene: wooden table top + apron + four legs inside the
// room (walls with windows, wooden floorboards, ceiling).
// kind: 0 none, 1 table top, 2 wood legs/apron, 3 floor, 4 wall, 5 ceiling.
float gcTraceExternal(vec3 ro, vec3 rd, out vec3 n, out int kind) {
    float best = 1.0e9;
    n = vec3(0.0, 1.0, 0.0);
    kind = 0;

    // Enclosing room box (camera and bounce rays always start inside).
    vec3 rn;
    float t = gcRoomExit(ro, rd, rn);
    if (t > 0.0) {
        best = t;
        n = rn;
        if (abs(rn.y) > 0.5) {
            kind = (rn.y > 0.0) ? 3 : 5;
        } else {
            kind = 4;
        }
    }

    vec3 tn;
    t = gcBoxHit(ro, rd, vec3(0.0, GC_TABLE_Y - GC_TABLE_THICK * 0.5, 0.0),
                 vec3(0.38, GC_TABLE_THICK * 0.5, 0.27), tn);
    if (t > 0.0 && t < best) {
        best = t;
        n = tn;
        kind = 1;
    }
    float legH = GC_TABLE_Y - GC_TABLE_THICK;
    t = gcBoxHit(ro, rd, vec3(0.0, GC_TABLE_Y - GC_TABLE_THICK - 0.024, 0.0),
                 vec3(0.33, 0.024, 0.22), tn);
    if (t > 0.0 && t < best) {
        best = t;
        n = tn;
        kind = 2;
    }
    for (int i = 0; i < 4; ++i) {
        float sx = (i == 0 || i == 1) ? 1.0 : -1.0;
        float sz = (i == 0 || i == 2) ? 1.0 : -1.0;
        t = gcBoxHit(ro, rd, vec3(sx * 0.33, legH * 0.5, sz * 0.22),
                     vec3(0.026, legH * 0.5, 0.026), tn);
        if (t > 0.0 && t < best) {
            best = t;
            n = tn;
            kind = 2;
        }
    }
    if (kind == 0) {
        return -1.0;
    }
    return best;
}

vec3 gcShadeExternal(vec3 p, vec3 d, vec3 n, int kind, vec3 sunDir, float dist) {
    vec3 sunCol = gcSunColor(sunDir);
    vec3 V = -normalize(d);
    float nDotV = max(dot(n, V), 0.0);
    float nDotL = max(dot(n, sunDir), 0.0);
    vec3 hemi = mix(scene.pbrGroundAmbient.rgb, scene.pbrSkyAmbient.rgb, 0.5 + 0.5 * n.y);

    if (kind == 4) {
        // White plaster wall / white painted wainscot + trim; the single back
        // window has a white casing, 2x2 glass panes with white muntins and a
        // procedural daylight garden view. Sunlight only enters through it.
        int wall = gcWallFromNormal(n);
        vec2 uv = gcWallUV(p, wall);
        float nz = valueNoise3(p * vec3(1.7, 2.1, 1.7));
        vec3 plaster = vec3(0.76, 0.745, 0.71) * (0.95 + 0.09 * nz);
        plaster *= mix(0.95, 1.02, clamp(p.y / GC_ROOM_CEIL, 0.0, 1.0));
        float outerMask = 0.0;
        float glassMask = 0.0;
        gcWindowMasks(uv, wall, 0.0025, outerMask, glassMask);
        float frameMask = max(outerMask - glassMask, 0.0);
        float sunSpot = (nDotL > 0.01) ? gcSunPatch(p + n * 0.004, sunDir) : 0.0;

        vec3 wallAlb;
        if (p.y < GC_BASEBOARD_H) {
            wallAlb = vec3(0.88, 0.865, 0.83) *
                      (0.90 + 0.10 * (1.0 - smoothstep(GC_BASEBOARD_H - 0.02, GC_BASEBOARD_H, p.y)));
        } else if (p.y < GC_WAINSCOT_H) {
            // White painted paneled wainscot with subtle vertical grooves.
            float gp = uv.x / 0.34 + 0.13;
            float g = abs(fract(gp + 0.5) - 0.5) * 0.34;
            float groove = smoothstep(0.0, 0.015, g);
            float bevel = smoothstep(0.012, 0.026, g) * (1.0 - smoothstep(0.026, 0.044, g));
            wallAlb = vec3(0.80, 0.785, 0.75) * mix(0.78, 1.0, groove) + vec3(0.020) * bevel;
        } else if (p.y < GC_CHAIRRAIL_H) {
            wallAlb = vec3(0.90, 0.885, 0.85);
        } else {
            wallAlb = plaster;
        }

        vec2 wc;
        vec2 wh;
        gcWindowSpec(wall, wc, wh);
        float spill = 0.0;
        float sillShadow = 0.0;
        float casingAO = 0.0;
        if (wh.x > 0.0) {
            vec2 wq = max(abs(uv - wc) - wh, vec2(0.0));
            float wd = length(wq);
            spill = exp(-wd * 4.5);
            casingAO = exp(-wd * 24.0) * 0.42;
            float belowY = (wc.y - wh.y) - uv.y;
            if (belowY > 0.0 && abs(uv.x - wc.x) < wh.x + 0.05) {
                sillShadow = exp(-belowY / 0.11) * 0.32;
            }
        }

        // Bright white interior: strong bounce fill so plaster reads white.
        vec3 wallLight = hemi * 2.35 + vec3(0.14, 0.132, 0.118);
        float cornerDist = (wall == 0 || wall == 2) ? min(p.x - GC_ROOM_MINX, GC_ROOM_MAXX - p.x)
                                                    : min(p.z - GC_ROOM_MINZ, GC_ROOM_MAXZ - p.z);
        float ao = mix(0.88, 1.0, smoothstep(0.0, 0.26, p.y)) *
                   mix(0.85, 1.0, smoothstep(0.0, 0.35, GC_ROOM_CEIL - p.y)) *
                   mix(0.62, 1.0, smoothstep(0.0, 0.55, cornerDist));
        ao *= 1.0 - casingAO;
        vec3 wallCol = wallAlb * (wallLight * ao + sunCol * (sunSpot * nDotL * 0.85) / PI +
                                  scene.lightColor.rgb * (spill * 0.28));
        wallCol *= 1.0 - sillShadow;

        vec3 frameAlb = vec3(0.92, 0.905, 0.87);
        vec3 frameCol = frameAlb * (hemi * 2.50 + vec3(0.16, 0.15, 0.13) +
                                    scene.lightColor.rgb * 0.08 +
                                    sunCol * (sunSpot * nDotL * 0.45) / PI);

        vec3 glassCol = gcOutdoorRadiance(d, sunDir);
        return wallCol * (1.0 - outerMask) + frameCol * frameMask + glassCol * glassMask;
    }

    if (kind == 5) {
        // White ceiling with soft corner AO.
        vec3 albedo = vec3(0.84, 0.825, 0.79) * (0.95 + 0.08 * valueNoise3(p * vec3(1.4, 1.8, 1.4)));
        float edge = min(min(p.x - GC_ROOM_MINX, GC_ROOM_MAXX - p.x),
                         min(p.z - GC_ROOM_MINZ, GC_ROOM_MAXZ - p.z));
        float ao = mix(0.74, 1.0, smoothstep(0.0, 0.45, edge));
        return albedo * ((hemi * 2.10 + vec3(0.12, 0.112, 0.10)) * ao);
    }

    if (kind == 3) {
        // Classic black & white checkerboard tile floor with beveled tile
        // edges, recessed grout lines, per-tile tone variation, polished black /
        // satin white gloss, wall/table contact AO and the ray-traced window
        // sunlight patch.
        const float TILE = 0.36;
        vec2 tp = p.xz / TILE;
        vec2 cell = floor(tp);
        vec2 f = fract(tp) - 0.5;
        float parity = mod(cell.x + cell.y, 2.0);
        float isWhite = 1.0 - parity;
        float edgeX = 0.5 - abs(f.x);
        float edgeZ = 0.5 - abs(f.y);
        float edge = min(edgeX, edgeZ);
        float groutW = 0.013 / TILE;
        float bevelW = 0.030 / TILE;
        vec3 fn = vec3(0.0, 1.0, 0.0);
        float bevelSlope = 0.62;
        if (edgeX < bevelW) {
            fn.x += sign(f.x) * bevelSlope * (1.0 - edgeX / bevelW);
        }
        if (edgeZ < bevelW) {
            fn.z += sign(f.y) * bevelSlope * (1.0 - edgeZ / bevelW);
        }
        fn = normalize(fn);
        float inGrout = 1.0 - smoothstep(groutW * 0.35, groutW * 1.15, edge);

        float veinA = valueNoise3(vec3(p.x * 8.5, 0.3, p.z * 8.5));
        float veinB = valueNoise3(vec3(p.x * 3.0 + 4.0, 1.7, p.z * 3.0));
        vec3 whiteAlb = vec3(0.72, 0.71, 0.68) * (0.92 + 0.12 * veinB + 0.05 * veinA);
        whiteAlb *= 1.0 - 0.20 * smoothstep(0.55, 0.80, abs(veinA - 0.5) * 2.0);
        vec3 blackAlb = vec3(0.030, 0.032, 0.036) * (0.80 + 0.45 * veinB);
        vec3 albedo = mix(blackAlb, whiteAlb, isWhite);
        float roughness = mix(0.11, 0.28, isWhite);
        float tileTone = 0.93 + 0.14 * fract(sin(dot(cell, vec2(12.9898, 78.233))) * 43758.5453);
        albedo *= tileTone;
        vec3 groutAlb = vec3(0.10, 0.095, 0.085);
        albedo = mix(albedo, groutAlb, inGrout);
        roughness = mix(roughness, 0.85, inGrout);

        float ao = 1.0 - 0.65 * inGrout;
        ao *= mix(0.60, 1.0, smoothstep(groutW, bevelW * 1.5, edge));
        vec2 q = abs(p.xz) - vec2(0.38, 0.27);
        float outside = length(max(q, vec2(0.0)));
        float foot = exp(-outside / 0.13);
        ao *= mix(1.0, 0.42, foot);
        float tableShadow = 1.0;
        vec2 shCenter = -sunDir.xz * (GC_TABLE_Y / max(sunDir.y, 0.22));
        float sh = length((p.xz - shCenter) / vec2(0.52, 0.42));
        tableShadow *= mix(1.0, 0.40, 1.0 - smoothstep(0.55, 1.30, sh));
        tableShadow *= mix(1.0, 0.48, exp(-outside / 0.14));
        float wdist = min(min(p.x - GC_ROOM_MINX, GC_ROOM_MAXX - p.x),
                          min(p.z - GC_ROOM_MINZ, GC_ROOM_MAXZ - p.z));
        ao *= mix(0.60, 1.0, smoothstep(0.0, 0.30, wdist));

        float sunSpot = (nDotL > 0.01) ? gcSunPatch(p + vec3(0.0, 0.004, 0.0), sunDir) : 0.0;
        sunSpot *= tableShadow;
        float nDotLF = max(dot(fn, sunDir), 0.0);
        vec3 floorLight = hemi * 1.30 + vec3(0.05, 0.045, 0.040);
        // Directional room fill from the window so beveled tile edges show a
        // clear light/dark chamfer for a raised, three-dimensional tile look.
        vec3 roomKeyDir = normalize(vec3(-0.15, 0.72, -0.68));
        float roomKey = max(dot(fn, roomKeyDir), 0.0);
        float bevelShade = mix(0.70, 1.22, clamp(roomKey, 0.0, 1.0));
        vec3 col = albedo * (floorLight * bevelShade * ao +
                             sunCol * (0.95 * sunSpot * nDotLF) / PI);

        vec3 V = -normalize(d);
        float nDotV = max(dot(fn, V), 0.0);
        vec3 Fv = fresnelSchlick(nDotV, vec3(0.045));
        vec3 envRefl = gcEnvRadianceLod(reflect(d, fn), sunDir, roughness * 8.0 + 0.5);
        float reflWeight = mix(0.92, 0.50, isWhite) * (1.0 - inGrout * 0.85);
        col += envRefl * Fv * (reflWeight * ao);

        vec3 H = normalize(V + sunDir);
        float nDotH = max(dot(fn, H), 0.0);
        float nDotLMod = max(dot(fn, sunDir), 0.0);
        float D = distributionGGX(nDotH, roughness);
        float G = geometrySmith(nDotV, nDotLMod, roughness);
        vec3 F = fresnelSchlick(max(dot(V, H), 0.0), vec3(0.045));
        vec3 specDirect = (D * G * F) / max(4.0 * nDotV * nDotLMod, 1.0e-4) *
                          (sunCol * 0.022) * (nDotLMod * sunSpot);
        col += specDirect;
        return col;
    }

    // kind 1: table top, kind 2: apron/legs (walnut planks + PBR wood texture)
    float roughness;
    vec3 albedo = gcWoodAlbedo(p, n, roughness);
    float ao = 1.0;
    float sunShadow = 1.0;
    vec3 causticAdd = vec3(0.0);
    float sunSpot = (nDotL > 0.01 && sunDir.y > 0.02) ? gcSunPatch(p + n * 0.004, sunDir) : 0.0;
    if (kind == 1) {
        float r = length(p.xz);
        float contact = exp(-max(r - GC_CUP_R, 0.0) / 0.024);
        ao *= mix(1.0, 0.45, contact);
        if (sunDir.y > 0.05) {
            // Parallel sunlight is blocked by the cylinder swept along the sun
            // ray (capsule shadow from the cup base to the top-rim projection).
            vec2 shift = -sunDir.xz * (GC_CUP_H / max(sunDir.y, 0.12));
            float segLen = length(shift);
            vec2 segDir = segLen > 1.0e-4 ? shift / segLen : vec2(0.0, 1.0);
            float proj = dot(p.xz, segDir);
            float along = clamp(proj, 0.0, segLen);
            float perp = abs(dot(p.xz, vec2(-segDir.y, segDir.x)));
            float dSeg = length(vec2(proj - along, perp));
            float shadowMask = 1.0 - smoothstep(GC_CUP_R * 0.80, GC_CUP_R * 1.24, dSeg);
            shadowMask *= mix(1.0, 0.82, clamp(proj / max(segLen, 1.0e-4), 0.0, 1.0));
            sunShadow *= mix(1.0, 0.22, shadowMask);
            // Focused aqua caustic lens near the far end of the shadow.
            vec2 cCenter = shift * 0.78;
            vec2 cq = p.xz - cCenter;
            float cr = length(cq);
            float ang = atan(cq.y, cq.x);
            float wob = 0.0030 * sin(ang * 5.0 + scene.skyParams.x * 0.8) +
                        0.0020 * sin(ang * 3.0 - scene.skyParams.x * 0.5);
            float r2 = cr + wob;
            float ring = (1.0 - smoothstep(GC_CUP_R * 0.78, GC_CUP_R * 1.06, r2)) *
                         smoothstep(GC_CUP_R * 0.18, GC_CUP_R * 0.50, r2);
            float swirl = 0.45 + 0.55 * sin(cq.x * 180.0 +
                                            sin(cq.y * 150.0 + scene.skyParams.x * 1.1) * 2.1);
            float caus = ring * (0.25 + 0.75 * swirl * swirl) *
                         mix(0.25, 1.0, clamp(pc.baseColor.a, 0.0, 1.0));
            causticAdd = mix(sunCol, sunCol * vec3(0.70, 0.96, 1.0), 0.70) * (caus * 0.25) * sunSpot;
        }
    } else {
        float base = exp(-max(p.y, 0.0) / 0.04);
        ao *= mix(1.0, 0.72, base);
        sunSpot *= 0.60;
    }

    vec3 directSun = sunCol * 1.35;
    vec3 diffuse = albedo * (directSun * (nDotL * sunSpot * sunShadow) / PI + hemi * 0.55) * ao;
    diffuse += albedo * causticAdd * ao;

    vec3 F0 = (kind == 1) ? vec3(0.050) : vec3(0.035);
    vec3 Fv = fresnelSchlick(nDotV, F0);
    vec3 R = reflect(d, n);
    // Rough surfaces sample a blurrier environment mip so the glossy varnish
    // reflects the room light as a soft sheen.
    vec3 envRefl = gcEnvRadianceLod(R, sunDir, roughness * 13.0);
    float reflWeight = (kind == 1) ? 0.28 : 0.25;
    vec3 specular = envRefl * Fv * (reflWeight * ao);

    vec3 H = normalize(V + sunDir);
    float nDotH = max(dot(n, H), 0.0);
    float vDotH = max(dot(V, H), 0.0);
    float D = distributionGGX(nDotH, roughness);
    float G = geometrySmith(nDotV, nDotL, roughness);
    vec3 F = fresnelSchlick(vDotH, F0);
    vec3 specDirect = (D * G * F) / max(4.0 * nDotV * nDotL, 1.0e-4) *
                      (sunCol * 0.018) * (nDotL * sunSpot * sunShadow);
    return diffuse + specular + specDirect;
}

// Deterministic DSDF ray-sum for one spectral IOR channel. Every interface
// splits the path into its Dirac reflection and Dirac refraction lobes with
// exact dielectric Fresnel weights; an explicit stack keeps the loop
// non-recursive. `mode`: 0 = full DSDF, 1 = delta-BRDF only, 2 = delta-BTDF only.
vec3 gcTraceChannel(vec3 ro, vec3 rd, float glassIor, int mode) {
    vec3 sunDir = normalize(scene.lightPosition.xyz);
    float fill = clamp(pc.baseColor.a, 0.0, 1.0);
    float waterY = GC_CAVITY_BASE + fill * (GC_CUP_H - GC_CAVITY_BASE - 0.004);
    vec3 waterTint = clamp(pc.baseColor.rgb, vec3(0.04), vec3(1.0));
    vec3 waterSigma = -log(waterTint) / max(pc.attenuationDistance, 0.04);
    vec3 glassSigma = GC_GLASS_SIGMA_BASE * max(pc.thicknessScale, 0.0);
    float waterScatter = clamp(pc.transmission, 0.0, 1.0);

    bool allowRefl = (mode != 2);
    bool allowTrans = (mode != 1);
    float minWeight = (mode == 0) ? 0.012 : 0.004;

    vec3 stO[GC_MAX_STACK];
    vec3 stD[GC_MAX_STACK];
    vec3 stW[GC_MAX_STACK];
    int stM[GC_MAX_STACK];
    int stL[GC_MAX_STACK];
    int sp = 0;
    stO[0] = ro;
    stD[0] = rd;
    stW[0] = vec3(1.0);
    stM[0] = GC_AIR;
    stL[0] = 0;
    sp = 1;

    vec3 accum = vec3(0.0);
    int guard = 0;
    while (sp > 0 && guard < 64) {
        --sp;
        vec3 w = stW[sp];
        if (max(w.r, max(w.g, w.b)) < minWeight) {
            continue;
        }
        ++guard;
        vec3 o = stO[sp];
        vec3 d = stD[sp];
        int med = stM[sp];
        int lvl = stL[sp];

        vec3 p = vec3(0.0);
        vec3 Ng = vec3(0.0, 1.0, 0.0);
        int nextM = GC_AIR;
        float nCur = 1.0;
        float nNext = 1.0;
        bool haveInterface = false;

        if (med == GC_AIR) {
            vec3 en;
            int ekind;
            float tExt = gcTraceExternal(o, d, en, ekind);
            float tMaxCup = (tExt > 0.0) ? min(tExt, 2.5) : 2.5;
            float tCup = -1.0;
            if (gcRayHitsCupBounding(o, d)) {
                tCup = gcTraceAirToCup(o, d, waterY, tMaxCup);
            }
            if (tCup > 0.0 && (tExt < 0.0 || tCup < tExt)) {
                p = o + d * tCup;
                // Decide which solid the air ray entered from the relative SDF
                // distances: robust even for grazing rays where a ray-direction
                // probe would barely penetrate the surface.
                float sdG = gcSdGlass(p);
                float sdW = gcSdWater(p, waterY);
                nextM = (sdW < sdG) ? GC_WATER : GC_GLASS;
                Ng = (nextM == GC_WATER) ? gcNormalWater(p, waterY) : gcNormalGlass(p);
                nCur = 1.0;
                nNext = (nextM == GC_WATER) ? GC_WATER_IOR : glassIor;
                haveInterface = true;
            } else {
                if (tExt > 0.0) {
                    accum += w * gcShadeExternal(o + d * tExt, d, en, ekind, sunDir, tExt);
                } else {
                    accum += w * gcEnvRadiance(d, sunDir);
                }
                continue;
            }
        } else if (med == GC_GLASS) {
            float tSeg = 0.0;
            bool hit = false;
            for (int i = 0; i < 34; ++i) {
                vec3 q = o + d * tSeg;
                float sd = gcSdGlass(q);
                if (sd > -GC_HIT_EPS) {
                    hit = true;
                    break;
                }
                tSeg += max(-sd * 0.85, 0.00012);
                if (tSeg > 0.40) {
                    break;
                }
            }
            if (!hit) {
                continue;
            }
            w *= exp(-glassSigma * tSeg);
            if (max(w.r, max(w.g, w.b)) < minWeight) {
                continue;
            }
            p = o + d * tSeg;
            // Gradient of the current medium points outward into the next
            // medium; probe along the normal instead of the ray direction so
            // even grazing exits classify reliably.
            Ng = gcNormalGlass(p);
            nextM = gcMediumAt(p + Ng * GC_PROBE, waterY);
            if (nextM == GC_GLASS) {
                nextM = gcMediumAt(p + Ng * (GC_PROBE * 3.0), waterY);
            }
            if (nextM == GC_GLASS) {
                nextM = gcMediumAt(p + d * (GC_PROBE * 2.0), waterY);
            }
            if (nextM == GC_GLASS) {
                nextM = GC_AIR;
            }
            nCur = glassIor;
            nNext = (nextM == GC_WATER) ? GC_WATER_IOR : 1.0;
            haveInterface = true;
        } else {
            float tSeg = 0.0;
            bool hit = false;
            for (int i = 0; i < 34; ++i) {
                vec3 q = o + d * tSeg;
                float sd = gcSdWater(q, waterY);
                if (sd > -GC_HIT_EPS) {
                    hit = true;
                    break;
                }
                tSeg += max(-sd * 0.85, 0.00012);
                if (tSeg > 0.40) {
                    break;
                }
            }
            if (!hit) {
                continue;
            }
            if (waterScatter > 0.001) {
                float sigmaAvg = dot(waterSigma, vec3(1.0 / 3.0));
                float sf = (1.0 - exp(-sigmaAvg * tSeg)) * waterScatter;
                vec3 sl = mix(scene.pbrGroundAmbient.rgb, scene.pbrSkyAmbient.rgb, 0.72) * 1.15 +
                          gcSunColor(sunDir) * (0.10 / PI);
                accum += w * waterTint * sl * (sf * 0.50);
            }
            w *= exp(-waterSigma * tSeg);
            if (max(w.r, max(w.g, w.b)) < minWeight) {
                continue;
            }
            p = o + d * tSeg;
            Ng = gcNormalWater(p, waterY);
            nextM = gcMediumAt(p + Ng * GC_PROBE, waterY);
            if (nextM == GC_WATER) {
                nextM = gcMediumAt(p + Ng * (GC_PROBE * 3.0), waterY);
            }
            if (nextM == GC_WATER) {
                nextM = gcMediumAt(p + d * (GC_PROBE * 2.0), waterY);
            }
            if (nextM == GC_WATER) {
                nextM = GC_AIR;
            }
            nCur = GC_WATER_IOR;
            nNext = (nextM == GC_GLASS) ? glassIor : 1.0;
            haveInterface = true;
        }

        if (!haveInterface) {
            continue;
        }

        // N always faces the incident medium (dot(d, N) < 0).
        vec3 N = (dot(d, Ng) > 0.0) ? -Ng : Ng;
        float cosI = clamp(-dot(d, N), 0.0, 1.0);
        float eta = nCur / nNext;
        float sinT2 = eta * eta * max(1.0 - cosI * cosI, 0.0);
        bool tir = sinT2 >= 1.0;
        float F = 1.0;
        if (!tir) {
            float cosT = sqrt(max(1.0 - sinT2, 0.0));
            float rs = (nCur * cosI - nNext * cosT) / max(nCur * cosI + nNext * cosT, 1.0e-5);
            float rp = (nNext * cosI - nCur * cosT) / max(nNext * cosI + nCur * cosT, 1.0e-5);
            F = clamp(0.5 * (rs * rs + rp * rp), 0.0, 1.0);
        }

        if (allowRefl && lvl < 5) {
            vec3 rw = w * F;
            if (max(rw.r, max(rw.g, rw.b)) >= minWeight && sp < GC_MAX_STACK) {
                vec3 R = normalize(reflect(d, N));
                stO[sp] = p + N * GC_RAY_OFFSET;
                stD[sp] = R;
                stW[sp] = rw;
                stM[sp] = med;
                stL[sp] = lvl + 1;
                ++sp;
            }
        }
        if (allowTrans && !tir && lvl < 5) {
            vec3 tw = w * (1.0 - F);
            if (max(tw.r, max(tw.g, tw.b)) >= minWeight) {
                vec3 T = normalize(refract(d, N, eta));
                // The outer bottom of the cup rests directly on the table top
                // (zero air gap): transmit onto the wood surface instead of
                // spawning a ray inside the table volume.
                if (med == GC_GLASS && nextM == GC_AIR && Ng.y < -0.5 && p.y <= GC_TABLE_Y + 0.0025) {
                    vec3 tp = vec3(p.x, GC_TABLE_Y, p.z);
                    accum += tw * gcShadeExternal(tp, T, vec3(0.0, 1.0, 0.0), 1, sunDir, 0.5);
                } else if (sp < GC_MAX_STACK) {
                    stO[sp] = p - N * GC_RAY_OFFSET;
                    stD[sp] = T;
                    stW[sp] = tw;
                    stM[sp] = nextM;
                    stL[sp] = lvl + 1;
                    ++sp;
                }
            }
        }
    }
    return accum;
}

vec3 gcShadeGlassCupRay(vec3 ro, vec3 rd) {
    vec3 sunDir = normalize(scene.lightPosition.xyz);
    int mode = int(clamp(pc.specular, 0.0, 2.0) + 0.5);
    float glassIor = clamp(pc.ior, 1.05, 2.2);
    float dispersion = clamp(pc.dispersion, 0.0, 0.08);

    if (!gcRayHitsCupBounding(ro, rd)) {
        vec3 n;
        int kind;
        float t = gcTraceExternal(ro, rd, n, kind);
        if (t > 0.0) {
            return gcShadeExternal(ro + rd * t, rd, n, kind, sunDir, t);
        }
        return gcEnvRadiance(rd, sunDir);
    }

    // Trace one channel per spectral IOR around the base index (R slightly
    // lower, B slightly higher). A dynamic loop keeps a single copy of the
    // DSDF tracer in the compiled shader, which avoids large inlined code.
    int channels = (dispersion > 1.0e-4) ? 3 : 1;
    vec3 result = vec3(0.0);
    for (int c = 0; c < channels; ++c) {
        float scale = 1.0;
        if (channels == 3) {
            scale = (c == 0) ? (1.0 - dispersion) : ((c == 1) ? 1.0 : (1.0 + dispersion));
        }
        vec3 col = gcTraceChannel(ro, rd, glassIor * scale, mode);
        if (channels == 1) {
            result = col;
        } else {
            result[c] = col[c];
        }
    }
    return result;
}

// Adaptive 4x rotated-grid supersampling (RGSS): pixels whose camera ray can
// touch the glass cup (checked against an enlarged bounding sphere that also
// covers the silhouette) average four sub-pixel rays built from the
// screen-space ray differentials, keeping the rim, waterline, base and
// dispersion fringes crisp. The rest of the studio scene shades once per pixel.
vec3 gcShadeGlassCupScene(vec3 ro, vec3 rd, vec3 rayDx, vec3 rayDy) {
    int samples = gcRayHitsCupSphere(ro, rd, 0.095) ? 4 : 1;
    vec3 acc = vec3(0.0);
    for (int s = 0; s < samples; ++s) {
        vec2 o = vec2(0.0);
        if (samples > 1) {
            if (s == 0) {
                o = vec2(-0.375, -0.125);
            } else if (s == 1) {
                o = vec2(0.125, -0.375);
            } else if (s == 2) {
                o = vec2(0.375, 0.125);
            } else {
                o = vec2(-0.125, 0.375);
            }
        }
        acc += gcShadeGlassCupRay(ro, normalize(rd + rayDx * o.x + rayDy * o.y));
    }
    return acc / float(samples);
}

// ---------------------------------------------------------------------------
// BVH-accelerated ray-traced gallery (MATERIAL_PBR_BVH_SCENE, ABI v7)
//
// A full-screen camera-facing quad ray-traces a complex interior gallery with
// many primitives, several emitters and glossy/refractive surfaces. The scene
// geometry, materials and lights are generated on the CPU in
// projects/bvh_scene/src/App.cpp, where a SAH BVH is built and packed into a
// 256x256 RGBA8 data texture uploaded through EngineApi::createDynamicTexture2D:
//   * header floats at texel 0..3: nodeCount, primCount, matCount, lightCount
//   * BVH nodes from texel 8 (4 texels = 16 bytes each): 16-bit UNORM AABB
//     min/max in [-8,8] + 16-bit child0 + 16-bit child1 (leaf flag 0x8000 with
//     primitive count in low bits, otherwise right child index)
//   * primitive records from texel 2056 (5 texels = 10 u16 each): header
//     (flags << 9 | material << 2 | type), then 9 geometry values (16-bit
//     quantized [-8,8]: sphere center+radius / AABB min+max / Y cylinder /
//     triangle vertices); bit 9 = transparent (glass), bit 10 = emissive
//   * material records from texel 3336 (6 texels = 12 u16 each): albedo rgb,
//     roughness, metallic, transmission, emission rgb (x16), ior-1, pattern/4,
//     pulse flag — all 16-bit normalized
//   * light records from texel 3576 (7 texels = 13 u16 each): type, center xyz,
//     A xyz (radius for sphere lights), B xyz, emission rgb (x16)
//   * comparison accelerator region from texel 4096: selected mode data
//     (DDA cell lists / octree / sparse VDB-style hierarchy / SDF atlas)
// The tracer uses next-event estimation with fixed area-light tap grids and
// BVH shadow rays plus an iterative weighted ray stack for glossy/metal
// reflections and Fresnel reflection/refraction of glass.
// Field mapping (MeshDraw):
//   textureId -> uTexture = packed BVH scene data (dynamic RGBA8 2D texture)
//   specular  = render mode: 0 full ray tracing, 1 direct lighting + shadows
//               only, 2 full ray tracing with brute-force traversal (no BVH)
//   baseColor.a = supersampling count (1..4)
//   roughness = shadow quality: 0 performance (1 tap / no orb shadows),
//               1 balanced (2 taps / no orb shadows), 2 quality (4 taps + orb shadows)
//   metallic = accelerator: 0 SAH BVH, 1 DDA grid, 2 octree, 3 sparse VDB, 4 SDF sphere tracing
//   baseColor.rgb = unused (1,1,1); skyParams.x = animation time
// ---------------------------------------------------------------------------
const int BVH_TEX_W = 256;
const int BVH_NODE_TEX = 8;
const int BVH_MAX_NODES = 512;
const int BVH_PRIM_TEX = 2056;
const int BVH_MAX_PRIMS = 256;
const int BVH_MAT_TEX = 3336;
const int BVH_MAX_MATS = 40;
const int BVH_LIGHT_TEX = 3576;
const int BVH_MAX_LIGHTS = 8;
const float BVH_QSTEP = 16.0 / 65535.0;
const float BVH_EPS = 0.0016;
const int BVH_MAX_DEPTH = 3;
const int BVH_RAY_STACK = 4;
const int BVH_NODE_STACK = 16;
const int BVH_PRIM_TRANSPARENT = 1 << 9;
const int BVH_PRIM_EMISSIVE = 1 << 10;

// Comparison accelerators (layout mirrored in App.cpp).
const int BVH_ACCEL_TEX = 4096;
const vec3 BVH_WORLD_MIN = vec3(-6.8, -0.25, -6.8);
const vec3 BVH_WORLD_MAX = vec3(6.8, 5.45, 6.8);
const ivec3 BVH_DDA_DIM = ivec3(24, 12, 24);
const int BVH_DDA_CELL_TEX = 16;
const int BVH_OCT_NODE_TEX = 16;
const int BVH_OCT_MAX_NODES = 512;
const int BVH_OCT_PRIM_TEX = 16 + BVH_OCT_MAX_NODES * 4;
const ivec3 BVH_VDB_DIM = ivec3(32, 16, 32);
const ivec3 BVH_VDB_ROOT_DIM = ivec3(8, 4, 8);
const int BVH_VDB_ROOT_TEX = 16;
const int BVH_VDB_LEAF_TEX = 272;
const ivec3 BVH_SDF_DIM = ivec3(32, 16, 32);
const int BVH_SDF_ATLAS_TEX = BVH_ACCEL_TEX + 256;
const int BVH_SDF_MAX_STEPS = 160;
const float BVH_SDF_MAX_DIST = 1.0;

vec4 bvhTexel(int texel) {
    return texelFetch(uTexture, ivec2(texel % BVH_TEX_W, texel / BVH_TEX_W), 0);
}

float bvhByte(float c) {
    return floor(c * 255.0 + 0.5);
}

// Reconstructs a 16-bit UNORM value from two normalized RGBA8 channels.
float bvhN2(float lo, float hi) {
    return (lo + hi * 256.0) * (255.0 / 65535.0);
}

float bvhCoord2(float lo, float hi) {
    return bvhN2(lo, hi) * 16.0 - 8.0;
}

float bvhReadF(int texel) {
    vec4 c = bvhTexel(texel);
    uint r = uint(clamp(c.r * 255.0 + 0.5, 0.0, 255.0));
    uint g = uint(clamp(c.g * 255.0 + 0.5, 0.0, 255.0));
    uint b = uint(clamp(c.b * 255.0 + 0.5, 0.0, 255.0));
    uint a = uint(clamp(c.a * 255.0 + 0.5, 0.0, 255.0));
    return uintBitsToFloat(r | (g << 8) | (b << 16) | (a << 24));
}

float bvhHash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

vec2 bvhRand2(vec2 p, float seed) {
    return vec2(bvhHash12(p + vec2(seed * 13.71 + 0.37, seed * 7.13 + 1.91)),
                bvhHash12(p + vec2(seed * 23.17 + 4.23, seed * 3.53 + 2.77)));
}

float bvhPulseAt(vec3 pos) {
    if (scene.skyParams.x < -1.0e-4) {
        return 1.0;
    }
    return 1.0 + 0.18 * sin(scene.skyParams.x * 1.8 + pos.x * 1.7 + pos.z * 2.3);
}

vec3 bvhUniformSphere(vec2 uv) {
    float z = uv.x * 2.0 - 1.0;
    float a = uv.y * 6.2831853;
    float r = sqrt(max(0.0, 1.0 - z * z));
    return vec3(r * cos(a), z, r * sin(a));
}

vec3 bvhSafeDir(vec3 d) {
    return vec3(
        abs(d.x) < 1.0e-8 ? (d.x < 0.0 ? -1.0e-8 : 1.0e-8) : d.x,
        abs(d.y) < 1.0e-8 ? (d.y < 0.0 ? -1.0e-8 : 1.0e-8) : d.y,
        abs(d.z) < 1.0e-8 ? (d.z < 0.0 ? -1.0e-8 : 1.0e-8) : d.z);
}

void bvhOnb(vec3 n, out vec3 t, out vec3 b) {
    vec3 up = abs(n.y) < 0.95 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    t = normalize(cross(up, n));
    b = cross(n, t);
}

vec3 bvhCosHemi(vec3 n, vec2 uv) {
    float r = sqrt(clamp(uv.x, 0.0, 1.0));
    float phi = 6.2831853 * uv.y;
    vec3 t;
    vec3 b;
    bvhOnb(n, t, b);
    return normalize(t * (r * cos(phi)) + b * (r * sin(phi)) + n * sqrt(max(0.0, 1.0 - uv.x)));
}

bool bvhSphere(vec3 ro, vec3 rd, vec3 cen, float radius, out float tHit, out vec3 nOut) {
    vec3 oc = ro - cen;
    float b = dot(oc, rd);
    float c = dot(oc, oc) - radius * radius;
    float h = b * b - c;
    if (h < 0.0) {
        return false;
    }
    float s = sqrt(h);
    float t = -b - s;
    if (t < BVH_EPS) {
        t = -b + s;
    }
    if (t < BVH_EPS) {
        return false;
    }
    tHit = t;
    nOut = normalize(ro + rd * t - cen);
    return true;
}

bool bvhBox(vec3 ro, vec3 rd, vec3 bmin, vec3 bmax, out float tHit, out vec3 nOut) {
    vec3 inv = 1.0 / bvhSafeDir(rd);
    vec3 t0 = (bmin - ro) * inv;
    vec3 t1 = (bmax - ro) * inv;
    vec3 tsm = min(t0, t1);
    vec3 tbg = max(t0, t1);
    float tn = max(max(tsm.x, tsm.y), tsm.z);
    float tf = min(min(tbg.x, tbg.y), tbg.z);
    if (tf < tn || tf < BVH_EPS) {
        return false;
    }
    bool entering = tn > BVH_EPS;
    tHit = entering ? tn : tf;
    if (entering) {
        if (tn == tsm.x) {
            nOut = vec3(rd.x > 0.0 ? -1.0 : 1.0, 0.0, 0.0);
        } else if (tn == tsm.y) {
            nOut = vec3(0.0, rd.y > 0.0 ? -1.0 : 1.0, 0.0);
        } else {
            nOut = vec3(0.0, 0.0, rd.z > 0.0 ? -1.0 : 1.0);
        }
    } else {
        if (tf == tbg.x) {
            nOut = vec3(rd.x > 0.0 ? 1.0 : -1.0, 0.0, 0.0);
        } else if (tf == tbg.y) {
            nOut = vec3(0.0, rd.y > 0.0 ? 1.0 : -1.0, 0.0);
        } else {
            nOut = vec3(0.0, 0.0, rd.z > 0.0 ? 1.0 : -1.0);
        }
    }
    return true;
}

bool bvhCylinder(vec3 ro, vec3 rd, float cx, float cz, float y0, float y1, float radius,
                 out float tHit, out vec3 nOut) {
    float best = 1.0e9;
    vec3 bn = vec3(0.0, 1.0, 0.0);
    vec2 oc = ro.xz - vec2(cx, cz);
    float a = dot(rd.xz, rd.xz);
    if (a > 1.0e-10) {
        float b = dot(oc, rd.xz);
        float c = dot(oc, oc) - radius * radius;
        float h = b * b - a * c;
        if (h >= 0.0) {
            float s = sqrt(h);
            float t = (-b - s) / a;
            float y = ro.y + t * rd.y;
            if (t < BVH_EPS) {
                t = (-b + s) / a;
                y = ro.y + t * rd.y;
            }
            if (t > BVH_EPS && y >= y0 && y <= y1) {
                vec3 q = ro + rd * t;
                best = t;
                bn = normalize(vec3(q.x - cx, 0.0, q.z - cz));
            }
        }
    }
    if (abs(rd.y) > 1.0e-8) {
        for (int i = 0; i < 2; ++i) {
            float yc = (i == 0) ? y0 : y1;
            float t = (yc - ro.y) / rd.y;
            if (t > BVH_EPS && t < best) {
                vec3 q = ro + rd * t;
                float dx = q.x - cx;
                float dz = q.z - cz;
                if (dx * dx + dz * dz <= radius * radius) {
                    best = t;
                    bn = vec3(0.0, i == 0 ? -1.0 : 1.0, 0.0);
                }
            }
        }
    }
    if (best > 1.0e8) {
        return false;
    }
    tHit = best;
    nOut = bn;
    return true;
}

bool bvhTriangle(vec3 ro, vec3 rd, vec3 v0, vec3 v1, vec3 v2, out float tHit, out vec3 nOut) {
    vec3 e1 = v1 - v0;
    vec3 e2 = v2 - v0;
    vec3 p = cross(rd, e2);
    float det = dot(e1, p);
    if (abs(det) < 1.0e-9) {
        return false;
    }
    float inv = 1.0 / det;
    vec3 tv = ro - v0;
    float u = dot(tv, p) * inv;
    if (u < 0.0 || u > 1.0) {
        return false;
    }
    vec3 q = cross(tv, e1);
    float v = dot(rd, q) * inv;
    if (v < 0.0 || u + v > 1.0) {
        return false;
    }
    float t = dot(e2, q) * inv;
    if (t < BVH_EPS) {
        return false;
    }
    tHit = t;
    nOut = normalize(cross(e1, e2));
    return true;
}

bool bvhPrimHit(int idx, vec3 ro, vec3 rd, out float tHit, out vec3 nOut, out int matId,
                out int primFlags) {
    int b = BVH_PRIM_TEX + idx * 5;
    vec4 p0 = bvhTexel(b);
    int hdr = int(bvhByte(p0.r) + bvhByte(p0.g) * 256.0);
    int type = hdr & 3;
    matId = (hdr >> 2) & 0x7F;
    primFlags = hdr & (BVH_PRIM_TRANSPARENT | BVH_PRIM_EMISSIVE);
    float g0 = bvhCoord2(p0.b, p0.a);
    if (type == 0) {
        vec4 p1 = bvhTexel(b + 1);
        vec4 p2 = bvhTexel(b + 2);
        return bvhSphere(ro, rd, vec3(g0, bvhCoord2(p1.r, p1.g), bvhCoord2(p1.b, p1.a)),
                         bvhCoord2(p2.r, p2.g), tHit, nOut);
    }
    if (type == 1) {
        vec4 p1 = bvhTexel(b + 1);
        vec4 p2 = bvhTexel(b + 2);
        vec4 p3 = bvhTexel(b + 3);
        return bvhBox(ro, rd,
                      vec3(g0, bvhCoord2(p1.r, p1.g), bvhCoord2(p1.b, p1.a)),
                      vec3(bvhCoord2(p2.r, p2.g), bvhCoord2(p2.b, p2.a), bvhCoord2(p3.r, p3.g)),
                      tHit, nOut);
    }
    if (type == 2) {
        vec4 p1 = bvhTexel(b + 1);
        vec4 p2 = bvhTexel(b + 2);
        return bvhCylinder(ro, rd, g0, bvhCoord2(p1.r, p1.g), bvhCoord2(p1.b, p1.a),
                           bvhCoord2(p2.r, p2.g), bvhCoord2(p2.b, p2.a), tHit, nOut);
    }
    vec4 p1 = bvhTexel(b + 1);
    vec4 p2 = bvhTexel(b + 2);
    vec4 p3 = bvhTexel(b + 3);
    vec4 p4 = bvhTexel(b + 4);
    return bvhTriangle(ro, rd,
                       vec3(g0, bvhCoord2(p1.r, p1.g), bvhCoord2(p1.b, p1.a)),
                       vec3(bvhCoord2(p2.r, p2.g), bvhCoord2(p2.b, p2.a), bvhCoord2(p3.r, p3.g)),
                       vec3(bvhCoord2(p3.b, p3.a), bvhCoord2(p4.r, p4.g), bvhCoord2(p4.b, p4.a)),
                       tHit, nOut);
}

bool bvhPrimShadowHit(int idx, vec3 ro, vec3 rd, float tMax) {
    int b = BVH_PRIM_TEX + idx * 5;
    vec4 p0 = bvhTexel(b);
    int hdr = int(bvhByte(p0.r) + bvhByte(p0.g) * 256.0);
    if ((hdr & BVH_PRIM_TRANSPARENT) != 0) {
        return false;
    }
    int type = hdr & 3;
    float g0 = bvhCoord2(p0.b, p0.a);
    if (type == 0) {
        vec4 p1 = bvhTexel(b + 1);
        vec4 p2 = bvhTexel(b + 2);
        vec3 cen = vec3(g0, bvhCoord2(p1.r, p1.g), bvhCoord2(p1.b, p1.a));
        float rad = bvhCoord2(p2.r, p2.g);
        vec3 oc = ro - cen;
        float bq = dot(oc, rd);
        float cq = dot(oc, oc) - rad * rad;
        float h = bq * bq - cq;
        if (h < 0.0) {
            return false;
        }
        float s = sqrt(h);
        float t = -bq - s;
        if (t < BVH_EPS) {
            t = -bq + s;
        }
        return t > BVH_EPS && t < tMax;
    }
    if (type == 1) {
        vec4 p1 = bvhTexel(b + 1);
        vec4 p2 = bvhTexel(b + 2);
        vec4 p3 = bvhTexel(b + 3);
        vec3 bmin = vec3(g0, bvhCoord2(p1.r, p1.g), bvhCoord2(p1.b, p1.a));
        vec3 bmax = vec3(bvhCoord2(p2.r, p2.g), bvhCoord2(p2.b, p2.a), bvhCoord2(p3.r, p3.g));
        vec3 inv = 1.0 / bvhSafeDir(rd);
        vec3 t0 = (bmin - ro) * inv;
        vec3 t1 = (bmax - ro) * inv;
        vec3 tsm = min(t0, t1);
        vec3 tbg = max(t0, t1);
        float tn = max(max(tsm.x, tsm.y), tsm.z);
        float tf = min(min(tbg.x, tbg.y), tbg.z);
        if (tf < tn || tf < BVH_EPS) {
            return false;
        }
        return (tn > BVH_EPS ? tn : tf) < tMax;
    }
    if (type == 2) {
        vec4 p1 = bvhTexel(b + 1);
        vec4 p2 = bvhTexel(b + 2);
        float cx = g0;
        float cz = bvhCoord2(p1.r, p1.g);
        float y0 = bvhCoord2(p1.b, p1.a);
        float y1 = bvhCoord2(p2.r, p2.g);
        float radius = bvhCoord2(p2.b, p2.a);
        vec2 oc = ro.xz - vec2(cx, cz);
        float a = dot(rd.xz, rd.xz);
        if (a > 1.0e-10) {
            float bq = dot(oc, rd.xz);
            float cq = dot(oc, oc) - radius * radius;
            float h = bq * bq - a * cq;
            if (h >= 0.0) {
                float s = sqrt(h);
                float t = (-bq - s) / a;
                float y = ro.y + t * rd.y;
                if (t < BVH_EPS) {
                    t = (-bq + s) / a;
                    y = ro.y + t * rd.y;
                }
                if (t > BVH_EPS && t < tMax && y >= y0 && y <= y1) {
                    return true;
                }
            }
        }
        if (abs(rd.y) > 1.0e-8) {
            for (int i = 0; i < 2; ++i) {
                float yc = (i == 0) ? y0 : y1;
                float t = (yc - ro.y) / rd.y;
                if (t > BVH_EPS && t < tMax) {
                    vec3 q = ro + rd * t;
                    float dx = q.x - cx;
                    float dz = q.z - cz;
                    if (dx * dx + dz * dz <= radius * radius) {
                        return true;
                    }
                }
            }
        }
        return false;
    }
    vec4 p1 = bvhTexel(b + 1);
    vec4 p2 = bvhTexel(b + 2);
    vec4 p3 = bvhTexel(b + 3);
    vec4 p4 = bvhTexel(b + 4);
    vec3 v0 = vec3(g0, bvhCoord2(p1.r, p1.g), bvhCoord2(p1.b, p1.a));
    vec3 v1 = vec3(bvhCoord2(p2.r, p2.g), bvhCoord2(p2.b, p2.a), bvhCoord2(p3.r, p3.g));
    vec3 v2 = vec3(bvhCoord2(p3.b, p3.a), bvhCoord2(p4.r, p4.g), bvhCoord2(p4.b, p4.a));
    vec3 e1 = v1 - v0;
    vec3 e2 = v2 - v0;
    vec3 pv = cross(rd, e2);
    float det = dot(e1, pv);
    if (abs(det) < 1.0e-9) {
        return false;
    }
    float inv = 1.0 / det;
    vec3 tv = ro - v0;
    float u = dot(tv, pv) * inv;
    if (u < 0.0 || u > 1.0) {
        return false;
    }
    vec3 qv = cross(tv, e1);
    float v = dot(rd, qv) * inv;
    if (v < 0.0 || u + v > 1.0) {
        return false;
    }
    float t = dot(e2, qv) * inv;
    return t > BVH_EPS && t < tMax;
}

void bvhDecodeNode(int idx, out vec3 bmin, out vec3 bmax, out int c0, out int raw1) {
    int t = BVH_NODE_TEX + idx * 4;
    vec4 t0 = bvhTexel(t);
    vec4 t1 = bvhTexel(t + 1);
    vec4 t2 = bvhTexel(t + 2);
    vec4 t3 = bvhTexel(t + 3);
    bmin = vec3(bvhCoord2(t0.r, t0.g), bvhCoord2(t0.b, t0.a), bvhCoord2(t1.r, t1.g));
    bmax = vec3(bvhCoord2(t1.b, t1.a), bvhCoord2(t2.r, t2.g), bvhCoord2(t2.b, t2.a));
    c0 = int(bvhByte(t3.r) + bvhByte(t3.g) * 256.0);
    raw1 = int(bvhByte(t3.b) + bvhByte(t3.a) * 256.0);
}

bool bvhNodeHit(int idx, vec3 ro, vec3 inv, float tMax, out float tEntry, out int c0, out int raw1) {
    vec3 bmin;
    vec3 bmax;
    bvhDecodeNode(idx, bmin, bmax, c0, raw1);
    vec3 t0 = (bmin - ro) * inv;
    vec3 t1 = (bmax - ro) * inv;
    vec3 tsm = min(t0, t1);
    vec3 tbg = max(t0, t1);
    float tn = max(max(tsm.x, tsm.y), max(tsm.z, 0.0));
    float tf = min(min(tbg.x, tbg.y), min(tbg.z, tMax));
    tEntry = tn;
    return tf >= tn;
}

bool bvhTrace(vec3 ro, vec3 rd, float tMax, int mode, int primCount, out float tHit, out vec3 nOut,
              out int matId, out int primFlags) {
    float bestT = tMax;
    vec3 bestN = vec3(0.0, 1.0, 0.0);
    int bestMat = -1;
    int bestFlags = 0;
    if (mode == 2) {
        for (int i = 0; i < primCount; ++i) {
            float t;
            vec3 n;
            int pm;
            int pf;
            if (bvhPrimHit(i, ro, rd, t, n, pm, pf) && t < bestT) {
                bestT = t;
                bestN = n;
                bestMat = pm;
                bestFlags = pf;
            }
        }
    } else {
        vec3 inv = 1.0 / bvhSafeDir(rd);
        int stC0[BVH_NODE_STACK];
        int stRaw[BVH_NODE_STACK];
        float stT[BVH_NODE_STACK];
        float rootT;
        int rootC0;
        int rootRaw;
        if (bvhNodeHit(0, ro, inv, bestT, rootT, rootC0, rootRaw)) {
            int sp = 0;
            stC0[sp] = rootC0;
            stRaw[sp] = rootRaw;
            stT[sp] = rootT;
            ++sp;
            while (sp > 0) {
                --sp;
                if (stT[sp] >= bestT) {
                    continue;
                }
                int c0 = stC0[sp];
                int raw = stRaw[sp];
                int val = raw & 0x7FFF;
                if ((raw & 0x8000) != 0) {
                    for (int i = 0; i < val; ++i) {
                        int idx = c0 + i;
                        float t;
                        vec3 n;
                        int pm;
                        int pf;
                        if (bvhPrimHit(idx, ro, rd, t, n, pm, pf) && t < bestT) {
                            bestT = t;
                            bestN = n;
                            bestMat = pm;
                            bestFlags = pf;
                        }
                    }
                } else if (sp + 2 <= BVH_NODE_STACK) {
                    float tL;
                    float tR;
                    int c0L;
                    int rawL;
                    int c0R;
                    int rawR;
                    bool hitL = bvhNodeHit(c0, ro, inv, bestT, tL, c0L, rawL);
                    bool hitR = bvhNodeHit(val, ro, inv, bestT, tR, c0R, rawR);
                    if (hitL && hitR) {
                        if (tL <= tR) {
                            stC0[sp] = c0R;
                            stRaw[sp] = rawR;
                            stT[sp] = tR;
                            ++sp;
                            stC0[sp] = c0L;
                            stRaw[sp] = rawL;
                            stT[sp] = tL;
                            ++sp;
                        } else {
                            stC0[sp] = c0L;
                            stRaw[sp] = rawL;
                            stT[sp] = tL;
                            ++sp;
                            stC0[sp] = c0R;
                            stRaw[sp] = rawR;
                            stT[sp] = tR;
                            ++sp;
                        }
                    } else if (hitL) {
                        stC0[sp] = c0L;
                        stRaw[sp] = rawL;
                        stT[sp] = tL;
                        ++sp;
                    } else if (hitR) {
                        stC0[sp] = c0R;
                        stRaw[sp] = rawR;
                        stT[sp] = tR;
                        ++sp;
                    }
                }
            }
        }
    }
    if (bestMat < 0) {
        return false;
    }
    tHit = bestT;
    nOut = bestN;
    matId = bestMat;
    primFlags = bestFlags;
    return true;
}

bool bvhShadow(vec3 ro, vec3 rd, float tMax, int mode, int primCount) {
    if (mode == 2) {
        for (int i = 0; i < primCount; ++i) {
            if (bvhPrimShadowHit(i, ro, rd, tMax)) {
                return true;
            }
        }
        return false;
    }
    vec3 inv = 1.0 / bvhSafeDir(rd);
    int stack[BVH_NODE_STACK];
    int sp = 0;
    stack[sp++] = 0;
    while (sp > 0) {
        int ni = stack[--sp];
        vec3 bmin;
        vec3 bmax;
        int c0;
        int raw1;
        bvhDecodeNode(ni, bmin, bmax, c0, raw1);
        vec3 t0 = (bmin - ro) * inv;
        vec3 t1 = (bmax - ro) * inv;
        vec3 tsm = min(t0, t1);
        vec3 tbg = max(t0, t1);
        float tn = max(max(tsm.x, tsm.y), max(tsm.z, 0.0));
        float tf = min(min(tbg.x, tbg.y), min(tbg.z, tMax));
        if (tf < tn) {
            continue;
        }
        if ((raw1 & 0x8000) != 0) {
            int count = raw1 & 0x7FFF;
            for (int i = 0; i < count; ++i) {
                if (bvhPrimShadowHit(c0 + i, ro, rd, tMax)) {
                    return true;
                }
            }
        } else if (sp < BVH_NODE_STACK - 1) {
            stack[sp++] = raw1;
            stack[sp++] = c0;
        }
    }
    return false;
}

#if BVH_ACCEL_VARIANT >= 1 && BVH_ACCEL_VARIANT <= 3
// --- Comparison accelerators: DDA uniform grid / sparse VDB-style grid ---

int bvhAccelPrimAt(int relTexel) {
    vec4 c = bvhTexel(BVH_ACCEL_TEX + relTexel);
    return int(bvhByte(c.r));
}

void bvhAccelHeader(int relTexel, out int start, out int count) {
    vec4 c = bvhTexel(BVH_ACCEL_TEX + relTexel);
    start = int(bvhByte(c.r) + bvhByte(c.g) * 256.0);
    count = int(bvhByte(c.b));
}

void bvhGridCell(int gridKind, ivec3 cell, out int start, out int count) {
    if (gridKind == 1) {
        int idx = (cell.z * BVH_DDA_DIM.y + cell.y) * BVH_DDA_DIM.x + cell.x;
        bvhAccelHeader(BVH_DDA_CELL_TEX + idx, start, count);
        return;
    }
    ivec3 rootCell = ivec3(cell.x >> 2, cell.y >> 2, cell.z >> 2);
    int rootIdx = (rootCell.z * BVH_VDB_ROOT_DIM.y + rootCell.y) * BVH_VDB_ROOT_DIM.x + rootCell.x;
    vec4 root = bvhTexel(BVH_ACCEL_TEX + BVH_VDB_ROOT_TEX + rootIdx);
    int leafBase = int(bvhByte(root.r) + bvhByte(root.g) * 256.0);
    if (leafBase == 65535) {
        start = 0;
        count = 0;
        return;
    }
    int lx = cell.x & 3;
    int ly = cell.y & 3;
    int lz = cell.z & 3;
    int leafIdx = (lz << 4) | (ly << 2) | lx;
    bvhAccelHeader(leafBase + leafIdx, start, count);
}

bool bvhGridTrace(vec3 ro, vec3 rd, float tMax, int gridKind, out float tHit, out vec3 nOut,
                  out int matId, out int primFlags) {
    ivec3 dims = (gridKind == 1) ? BVH_DDA_DIM : BVH_VDB_DIM;
    vec3 cellSize = (BVH_WORLD_MAX - BVH_WORLD_MIN) / vec3(dims);
    vec3 inv = 1.0 / bvhSafeDir(rd);
    vec3 t0 = (BVH_WORLD_MIN - ro) * inv;
    vec3 t1 = (BVH_WORLD_MAX - ro) * inv;
    vec3 tsm = min(t0, t1);
    vec3 tbg = max(t0, t1);
    float tEnter = max(max(max(tsm.x, tsm.y), tsm.z), 0.0);
    float tExit = min(min(min(tbg.x, tbg.y), tbg.z), tMax);
    if (tExit < tEnter) {
        return false;
    }
    float tCur = tEnter + 1.0e-4;
    vec3 p = ro + rd * tCur;
    ivec3 maxCell = dims - ivec3(1);
    ivec3 cell = ivec3(clamp(floor((p - BVH_WORLD_MIN) / cellSize), vec3(0.0), vec3(maxCell)));
    ivec3 stepDir = ivec3(rd.x >= 0.0 ? 1 : -1, rd.y >= 0.0 ? 1 : -1, rd.z >= 0.0 ? 1 : -1);
    vec3 tAxis = vec3(1.0e30);
    vec3 tDelta = vec3(1.0e30);
    if (abs(rd.x) > 1.0e-8) {
        float nx = BVH_WORLD_MIN.x + float(cell.x + (stepDir.x > 0 ? 1 : 0)) * cellSize.x;
        tAxis.x = (nx - ro.x) / rd.x;
        tDelta.x = abs(cellSize.x / rd.x);
    }
    if (abs(rd.y) > 1.0e-8) {
        float ny = BVH_WORLD_MIN.y + float(cell.y + (stepDir.y > 0 ? 1 : 0)) * cellSize.y;
        tAxis.y = (ny - ro.y) / rd.y;
        tDelta.y = abs(cellSize.y / rd.y);
    }
    if (abs(rd.z) > 1.0e-8) {
        float nz = BVH_WORLD_MIN.z + float(cell.z + (stepDir.z > 0 ? 1 : 0)) * cellSize.z;
        tAxis.z = (nz - ro.z) / rd.z;
        tDelta.z = abs(cellSize.z / rd.z);
    }
    float bestT = tMax;
    vec3 bestN = vec3(0.0, 1.0, 0.0);
    int bestMat = -1;
    int bestFlags = 0;
    int maxSteps = dims.x + dims.y + dims.z + 8;
    for (int iter = 0; iter < maxSteps; ++iter) {
        if (tCur > bestT || tCur > tExit) {
            break;
        }
        int start;
        int count;
        bvhGridCell(gridKind, cell, start, count);
        for (int i = 0; i < count; ++i) {
            int prim = bvhAccelPrimAt(start + i);
            float t;
            vec3 n;
            int pm;
            int pf;
            if (bvhPrimHit(prim, ro, rd, t, n, pm, pf) && t > tCur - 0.05 && t < bestT) {
                bestT = t;
                bestN = n;
                bestMat = pm;
                bestFlags = pf;
            }
        }
        float tNext = min(tAxis.x, min(tAxis.y, tAxis.z));
        if (tNext > bestT || tNext > tExit) {
            break;
        }
        if (tAxis.x <= tAxis.y && tAxis.x <= tAxis.z) {
            cell.x += stepDir.x;
            tAxis.x += tDelta.x;
            if (cell.x < 0 || cell.x >= dims.x) {
                break;
            }
        } else if (tAxis.y <= tAxis.z) {
            cell.y += stepDir.y;
            tAxis.y += tDelta.y;
            if (cell.y < 0 || cell.y >= dims.y) {
                break;
            }
        } else {
            cell.z += stepDir.z;
            tAxis.z += tDelta.z;
            if (cell.z < 0 || cell.z >= dims.z) {
                break;
            }
        }
        tCur = tNext;
    }
    if (bestMat < 0) {
        return false;
    }
    tHit = bestT;
    nOut = bestN;
    matId = bestMat;
    primFlags = bestFlags;
    return true;
}

bool bvhGridShadow(vec3 ro, vec3 rd, float tMax, int gridKind) {
    ivec3 dims = (gridKind == 1) ? BVH_DDA_DIM : BVH_VDB_DIM;
    vec3 cellSize = (BVH_WORLD_MAX - BVH_WORLD_MIN) / vec3(dims);
    vec3 inv = 1.0 / bvhSafeDir(rd);
    vec3 t0 = (BVH_WORLD_MIN - ro) * inv;
    vec3 t1 = (BVH_WORLD_MAX - ro) * inv;
    vec3 tsm = min(t0, t1);
    vec3 tbg = max(t0, t1);
    float tEnter = max(max(max(tsm.x, tsm.y), tsm.z), 0.0);
    float tExit = min(min(min(tbg.x, tbg.y), tbg.z), tMax);
    if (tExit < tEnter) {
        return false;
    }
    float tCur = tEnter + 1.0e-4;
    vec3 p = ro + rd * tCur;
    ivec3 maxCell = dims - ivec3(1);
    ivec3 cell = ivec3(clamp(floor((p - BVH_WORLD_MIN) / cellSize), vec3(0.0), vec3(maxCell)));
    ivec3 stepDir = ivec3(rd.x >= 0.0 ? 1 : -1, rd.y >= 0.0 ? 1 : -1, rd.z >= 0.0 ? 1 : -1);
    vec3 tAxis = vec3(1.0e30);
    vec3 tDelta = vec3(1.0e30);
    if (abs(rd.x) > 1.0e-8) {
        float nx = BVH_WORLD_MIN.x + float(cell.x + (stepDir.x > 0 ? 1 : 0)) * cellSize.x;
        tAxis.x = (nx - ro.x) / rd.x;
        tDelta.x = abs(cellSize.x / rd.x);
    }
    if (abs(rd.y) > 1.0e-8) {
        float ny = BVH_WORLD_MIN.y + float(cell.y + (stepDir.y > 0 ? 1 : 0)) * cellSize.y;
        tAxis.y = (ny - ro.y) / rd.y;
        tDelta.y = abs(cellSize.y / rd.y);
    }
    if (abs(rd.z) > 1.0e-8) {
        float nz = BVH_WORLD_MIN.z + float(cell.z + (stepDir.z > 0 ? 1 : 0)) * cellSize.z;
        tAxis.z = (nz - ro.z) / rd.z;
        tDelta.z = abs(cellSize.z / rd.z);
    }
    int maxSteps = dims.x + dims.y + dims.z + 8;
    for (int iter = 0; iter < maxSteps; ++iter) {
        if (tCur > tExit) {
            break;
        }
        int start;
        int count;
        bvhGridCell(gridKind, cell, start, count);
        for (int i = 0; i < count; ++i) {
            int prim = bvhAccelPrimAt(start + i);
            if (bvhPrimShadowHit(prim, ro, rd, tMax)) {
                return true;
            }
        }
        float tNext = min(tAxis.x, min(tAxis.y, tAxis.z));
        if (tNext > tExit) {
            break;
        }
        if (tAxis.x <= tAxis.y && tAxis.x <= tAxis.z) {
            cell.x += stepDir.x;
            tAxis.x += tDelta.x;
            if (cell.x < 0 || cell.x >= dims.x) {
                break;
            }
        } else if (tAxis.y <= tAxis.z) {
            cell.y += stepDir.y;
            tAxis.y += tDelta.y;
            if (cell.y < 0 || cell.y >= dims.y) {
                break;
            }
        } else {
            cell.z += stepDir.z;
            tAxis.z += tDelta.z;
            if (cell.z < 0 || cell.z >= dims.z) {
                break;
            }
        }
        tCur = tNext;
    }
    return false;
}

#endif

#if BVH_ACCEL_VARIANT == 2
// --- Comparison accelerator: octree ---
void bvhOctReadNode(int idx, out vec3 bmin, out vec3 bmax, out int field0, out int maskOrCount,
                    out bool leaf) {
    int t = BVH_ACCEL_TEX + BVH_OCT_NODE_TEX + idx * 4;
    vec4 t0 = bvhTexel(t);
    vec4 t1 = bvhTexel(t + 1);
    vec4 t2 = bvhTexel(t + 2);
    vec4 t3 = bvhTexel(t + 3);
    bmin = vec3(bvhCoord2(t0.r, t0.g), bvhCoord2(t0.b, t0.a), bvhCoord2(t1.r, t1.g));
    bmax = vec3(bvhCoord2(t1.b, t1.a), bvhCoord2(t2.r, t2.g), bvhCoord2(t2.b, t2.a));
    field0 = int(bvhByte(t3.r) + bvhByte(t3.g) * 256.0);
    maskOrCount = int(bvhByte(t3.b));
    leaf = bvhByte(t3.a) > 127.0;
}

bool bvhOctTrace(vec3 ro, vec3 rd, float tMax, out float tHit, out vec3 nOut, out int matId,
                 out int primFlags) {
    vec3 inv = 1.0 / bvhSafeDir(rd);
    int stack[32];
    int sp = 0;
    stack[sp++] = 0;
    float bestT = tMax;
    vec3 bestN = vec3(0.0, 1.0, 0.0);
    int bestMat = -1;
    int bestFlags = 0;
    while (sp > 0) {
        int ni = stack[--sp];
        vec3 bmin;
        vec3 bmax;
        int field0;
        int maskOrCount;
        bool leaf;
        bvhOctReadNode(ni, bmin, bmax, field0, maskOrCount, leaf);
        vec3 t0 = (bmin - ro) * inv;
        vec3 t1 = (bmax - ro) * inv;
        vec3 tsm = min(t0, t1);
        vec3 tbg = max(t0, t1);
        float tn = max(max(tsm.x, tsm.y), max(tsm.z, 0.0));
        float tf = min(min(tbg.x, tbg.y), min(tbg.z, bestT));
        if (tf < tn) {
            continue;
        }
        if (leaf) {
            for (int i = 0; i < maskOrCount; ++i) {
                int prim = bvhAccelPrimAt(field0 + i);
                float t;
                vec3 n;
                int pm;
                int pf;
                if (bvhPrimHit(prim, ro, rd, t, n, pm, pf) && t < bestT) {
                    bestT = t;
                    bestN = n;
                    bestMat = pm;
                    bestFlags = pf;
                }
            }
        } else {
            int child = field0;
            for (int b = 0; b < 8; ++b) {
                if ((maskOrCount & (1 << b)) != 0) {
                    if (sp < 32) {
                        stack[sp++] = child;
                    }
                    ++child;
                }
            }
        }
    }
    if (bestMat < 0) {
        return false;
    }
    tHit = bestT;
    nOut = bestN;
    matId = bestMat;
    primFlags = bestFlags;
    return true;
}

bool bvhOctShadow(vec3 ro, vec3 rd, float tMax) {
    vec3 inv = 1.0 / bvhSafeDir(rd);
    int stack[32];
    int sp = 0;
    stack[sp++] = 0;
    while (sp > 0) {
        int ni = stack[--sp];
        vec3 bmin;
        vec3 bmax;
        int field0;
        int maskOrCount;
        bool leaf;
        bvhOctReadNode(ni, bmin, bmax, field0, maskOrCount, leaf);
        vec3 t0 = (bmin - ro) * inv;
        vec3 t1 = (bmax - ro) * inv;
        vec3 tsm = min(t0, t1);
        vec3 tbg = max(t0, t1);
        float tn = max(max(tsm.x, tsm.y), max(tsm.z, 0.0));
        float tf = min(min(tbg.x, tbg.y), min(tbg.z, tMax));
        if (tf < tn) {
            continue;
        }
        if (leaf) {
            for (int i = 0; i < maskOrCount; ++i) {
                int prim = bvhAccelPrimAt(field0 + i);
                if (bvhPrimShadowHit(prim, ro, rd, tMax)) {
                    return true;
                }
            }
        } else {
            int child = field0;
            for (int b = 0; b < 8; ++b) {
                if ((maskOrCount & (1 << b)) != 0) {
                    if (sp < 32) {
                        stack[sp++] = child;
                    }
                    ++child;
                }
            }
        }
    }
    return false;
}

#endif

#if BVH_ACCEL_VARIANT == 4
// --- Comparison accelerator: sphere tracing over an opaque signed SDF volume + exact glass list ---
float bvhSdfSampleSigned(vec3 p) {
    vec3 g = (p - BVH_WORLD_MIN) / (BVH_WORLD_MAX - BVH_WORLD_MIN) * vec3(BVH_SDF_DIM);
    float fx = clamp(g.x - 0.5, 0.0, float(BVH_SDF_DIM.x - 1));
    float fy = clamp(g.y - 0.5, 0.0, float(BVH_SDF_DIM.y - 1));
    float fz = clamp(g.z - 0.5, 0.0, float(BVH_SDF_DIM.z - 1));
    int z0 = int(floor(fz));
    int z1 = min(z0 + 1, BVH_SDF_DIM.z - 1);
    float wz = clamp(fz - float(z0), 0.0, 1.0);
    int col0 = z0 & 7;
    int row0 = z0 >> 3;
    int col1 = z1 & 7;
    int row1 = z1 >> 3;
    vec2 uv0 = vec2((float(col0 * BVH_SDF_DIM.x) + fx + 0.5) / 256.0,
                    (17.0 + float(row0 * BVH_SDF_DIM.y) + fy + 0.5) / 256.0);
    vec2 uv1 = vec2((float(col1 * BVH_SDF_DIM.x) + fx + 0.5) / 256.0,
                    (17.0 + float(row1 * BVH_SDF_DIM.y) + fy + 0.5) / 256.0);
    float s0 = textureLod(uTexture, uv0, 0.0).r;
    float s1 = textureLod(uTexture, uv1, 0.0).r;
    float q = mix(s0, s1, wz);
    return (q * 2.0 - 1.0) * BVH_SDF_MAX_DIST;
}

int bvhSdfVoxelId(ivec3 c) {
    c = clamp(c, ivec3(0), BVH_SDF_DIM - ivec3(1));
    int relTexel = (((c.z >> 3) * BVH_SDF_DIM.y + c.y) * 256) + ((c.z & 7) * BVH_SDF_DIM.x + c.x);
    vec4 v = bvhTexel(BVH_ACCEL_TEX + 256 + relTexel);
    return int(bvhByte(v.b));
}

bool bvhSdfRefineOpaque(vec3 ro, vec3 rd, vec3 p, float nearT, float tMax, out float tHit,
                        out vec3 nOut, out int matId, out int primFlags) {
    vec3 g = (p - BVH_WORLD_MIN) / (BVH_WORLD_MAX - BVH_WORLD_MIN) * vec3(BVH_SDF_DIM);
    ivec3 center = ivec3(floor(g));
    float best = tMax;
    vec3 bn = vec3(0.0, 1.0, 0.0);
    int bm = -1;
    int bf = 0;
    int ids[12];
    int idc = 0;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                int id = bvhSdfVoxelId(center + ivec3(dx, dy, dz));
                if (id < 0 || id >= 255) {
                    continue;
                }
                bool dup = false;
                for (int k = 0; k < idc; ++k) {
                    if (ids[k] == id) {
                        dup = true;
                        break;
                    }
                }
                if (dup) {
                    continue;
                }
                if (idc < 12) {
                    ids[idc++] = id;
                }
                float t;
                vec3 n;
                int pm;
                int pf;
                if (bvhPrimHit(id, ro, rd, t, n, pm, pf) && t > BVH_EPS && t < best &&
                    abs(t - nearT) < 0.9) {
                    best = t;
                    bn = n;
                    bm = pm;
                    bf = pf;
                }
            }
        }
    }
    if (bm < 0) {
        return false;
    }
    tHit = best;
    nOut = bn;
    matId = bm;
    primFlags = bf;
    return true;
}

bool bvhSdfTraceOpaque(vec3 ro, vec3 rd, float tMax, out float tHit, out vec3 nOut, out int matId,
                        out int primFlags) {
    float t = BVH_EPS;
    for (int i = 0; i < BVH_SDF_MAX_STEPS; ++i) {
        if (t >= tMax) {
            return false;
        }
        vec3 p = ro + rd * t;
        float d = bvhSdfSampleSigned(p);
        if (d < 0.08) {
            if (bvhSdfRefineOpaque(ro, rd, p, t, tMax, tHit, nOut, matId, primFlags)) {
                return true;
            }
            t += 0.035;
        } else {
            t += min(max(d * 0.7, 0.004), 0.5);
        }
    }
    return false;
}

bool bvhSdfTrace(vec3 ro, vec3 rd, float tMax, out float tHit, out vec3 nOut, out int matId,
                 out int primFlags) {
    int count = int(bvhByte(bvhTexel(BVH_ACCEL_TEX).r));
    float transT = tMax;
    vec3 transN = vec3(0.0, 1.0, 0.0);
    int transMat = -1;
    int transFlags = 0;
    for (int i = 0; i < count && i < 255; ++i) {
        int id = int(bvhByte(bvhTexel(BVH_ACCEL_TEX + 1 + i).r));
        if (id >= 255) {
            continue;
        }
        float t;
        vec3 n;
        int pm;
        int pf;
        if (bvhPrimHit(id, ro, rd, t, n, pm, pf) && t > BVH_EPS && t < transT) {
            transT = t;
            transN = n;
            transMat = pm;
            transFlags = pf;
        }
    }
    const bool hasTransparent = transMat >= 0;
    const float limit = hasTransparent ? transT : tMax;
    float ot;
    vec3 on;
    int om;
    int of;
    if (bvhSdfTraceOpaque(ro, rd, limit, ot, on, om, of)) {
        tHit = ot;
        nOut = on;
        matId = om;
        primFlags = of;
        return true;
    }
    if (hasTransparent) {
        tHit = transT;
        nOut = transN;
        matId = transMat;
        primFlags = transFlags;
        return true;
    }
    return false;
}

bool bvhSdfRefineShadow(vec3 ro, vec3 rd, vec3 p, float tMax) {
    vec3 g = (p - BVH_WORLD_MIN) / (BVH_WORLD_MAX - BVH_WORLD_MIN) * vec3(BVH_SDF_DIM);
    ivec3 center = ivec3(floor(g));
    int ids[12];
    int idc = 0;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                int id = bvhSdfVoxelId(center + ivec3(dx, dy, dz));
                if (id < 0 || id >= 255) {
                    continue;
                }
                bool dup = false;
                for (int k = 0; k < idc; ++k) {
                    if (ids[k] == id) {
                        dup = true;
                        break;
                    }
                }
                if (dup) {
                    continue;
                }
                if (idc < 12) {
                    ids[idc++] = id;
                }
                if (bvhPrimShadowHit(id, ro, rd, tMax)) {
                    return true;
                }
            }
        }
    }
    return false;
}

bool bvhSdfShadow(vec3 ro, vec3 rd, float tMax) {
    float t = 0.02;
    for (int i = 0; i < BVH_SDF_MAX_STEPS; ++i) {
        if (t >= tMax) {
            return false;
        }
        vec3 p = ro + rd * t;
        float d = bvhSdfSampleSigned(p);
        if (d < 0.08) {
            if (bvhSdfRefineShadow(ro, rd, p, tMax)) {
                return true;
            }
            t += 0.035;
        } else {
            t += min(max(d * 0.7, 0.005), 0.5);
        }
    }
    return false;
}

#endif

bool bvhTraceDispatch(vec3 ro, vec3 rd, float tMax, int mode, int primCount, int accel,
                      out float tHit, out vec3 nOut, out int matId, out int primFlags) {
    if (mode == 2) {
        return bvhTrace(ro, rd, tMax, mode, primCount, tHit, nOut, matId, primFlags);
    }
#if BVH_ACCEL_VARIANT == 1
    return bvhGridTrace(ro, rd, tMax, 1, tHit, nOut, matId, primFlags);
#elif BVH_ACCEL_VARIANT == 2
    return bvhOctTrace(ro, rd, tMax, tHit, nOut, matId, primFlags);
#elif BVH_ACCEL_VARIANT == 3
    return bvhGridTrace(ro, rd, tMax, 3, tHit, nOut, matId, primFlags);
#elif BVH_ACCEL_VARIANT == 4
    return bvhSdfTrace(ro, rd, tMax, tHit, nOut, matId, primFlags);
#else
    return bvhTrace(ro, rd, tMax, mode, primCount, tHit, nOut, matId, primFlags);
#endif
}

bool bvhShadowDispatch(vec3 ro, vec3 rd, float tMax, int mode, int primCount, int accel) {
    if (mode == 2) {
        return bvhShadow(ro, rd, tMax, mode, primCount);
    }
#if BVH_ACCEL_VARIANT == 1
    return bvhGridShadow(ro, rd, tMax, 1);
#elif BVH_ACCEL_VARIANT == 2
    return bvhOctShadow(ro, rd, tMax);
#elif BVH_ACCEL_VARIANT == 3
    return bvhGridShadow(ro, rd, tMax, 3);
#elif BVH_ACCEL_VARIANT == 4
    return bvhSdfShadow(ro, rd, tMax);
#else
    return bvhShadow(ro, rd, tMax, mode, primCount);
#endif
}

vec3 bvhDirectLighting(vec3 p, vec3 n, vec3 V, vec3 albedo, float rough, float metal, int depth,
                       int numLights, int quality, int mode, int primCount, int accel) {
    vec3 sum = vec3(0.0);
    float nDotV = max(dot(n, V), 0.0);
    vec3 F0 = mix(vec3(0.04), albedo, metal);
    vec3 diff = albedo * (1.0 - metal) / PI;
    float roughC = max(rough, 0.035);
    for (int li = 0; li < numLights; ++li) {
        int b = BVH_LIGHT_TEX + li * 7;
        vec4 l0 = bvhTexel(b);
        vec4 l1 = bvhTexel(b + 1);
        float ltype = bvhN2(l0.r, l0.g) > 0.5 ? 1.0 : 0.0;
        vec3 center = vec3(bvhCoord2(l0.b, l0.a), bvhCoord2(l1.r, l1.g), bvhCoord2(l1.b, l1.a));
        vec3 toC = center - p;
        if (ltype < 0.5) {
            // Small glowing orb: analytic spherical light (projected area pi r^2).
            float d2 = max(dot(toC, toC), 0.04);
            vec3 L = toC * inversesqrt(d2);
            float cosS = max(dot(n, L), 0.0);
            if (cosS <= 0.0001) {
                continue;
            }
            vec4 l2 = bvhTexel(b + 2);
            vec4 l5 = bvhTexel(b + 5);
            vec4 l6 = bvhTexel(b + 6);
            float rad = bvhCoord2(l2.r, l2.g);
            vec3 lc = vec3(bvhN2(l5.r, l5.g), bvhN2(l5.b, l5.a), bvhN2(l6.r, l6.g)) * 16.0;
            if (li >= 3) {
                lc *= bvhPulseAt(center);
            }
            float dist = sqrt(d2);
            if (depth == 0 && quality > 1 &&
                bvhShadowDispatch(p + n * BVH_EPS, L, max(dist - rad - 0.01, 0.0), mode, primCount, accel)) {
                continue;
            }
            vec3 radiance = lc * (PI * rad * rad) / d2;
            vec3 H = normalize(V + L);
            float nDotH = max(dot(n, H), 0.0);
            float vDotH = max(dot(V, H), 0.0);
            float D = distributionGGX(nDotH, roughC);
            float G = geometrySmith(nDotV, cosS, roughC);
            vec3 F = fresnelSchlick(vDotH, F0);
            vec3 spec = (D * G * F) / max(4.0 * nDotV * cosS, 1.0e-3);
            sum += (diff + spec) * radiance * cosS;
            continue;
        }
        // Rectangular area light: quality-dependent tap grid for diffuse
        // soft shadows, representative center direction for the glossy lobe.
        float dc2 = max(dot(toC, toC), 0.05);
        vec3 Lc = toC * inversesqrt(dc2);
        float cosSc = max(dot(n, Lc), 0.0);
        if (cosSc <= 0.0001) {
            continue;
        }
        vec4 l2 = bvhTexel(b + 2);
        vec4 l3 = bvhTexel(b + 3);
        vec4 l4 = bvhTexel(b + 4);
        vec4 l5 = bvhTexel(b + 5);
        vec4 l6 = bvhTexel(b + 6);
        vec3 la = vec3(bvhCoord2(l2.r, l2.g), bvhCoord2(l2.b, l2.a), bvhCoord2(l3.r, l3.g));
        vec3 lb = vec3(bvhCoord2(l3.b, l3.a), bvhCoord2(l4.r, l4.g), bvhCoord2(l4.b, l4.a));
        vec3 lc = vec3(bvhN2(l5.r, l5.g), bvhN2(l5.b, l5.a), bvhN2(l6.r, l6.g)) * 16.0;
        if (li >= 3) {
            lc *= bvhPulseAt(center);
        }
        vec3 cr = cross(la, lb);
        float crLen = length(cr);
        vec3 ln = cr / max(crLen, 1.0e-5);
        float area = 4.0 * crLen;
        float visFrac = 0.0;
        bool hasDiffuse = max(diff.r, max(diff.g, diff.b)) > 0.002;
        float cosLc = max(dot(-Lc, ln), 0.0);
        if (depth > 0) {
            // Secondary (reflected/refracted) vertices use unshadowed analytic
            // direct lighting to keep reflection bounces cheap.
            if (cosLc > 0.0) {
                sum += diff * lc * area * (cosLc * cosSc / dc2);
                visFrac = 1.0;
            }
        } else if (hasDiffuse) {
            int taps = (quality >= 2) ? 4 : (quality == 1 ? 2 : 1);
            float invTaps = 1.0 / float(taps);
            float visSum = 0.0;
            vec3 diffAcc = vec3(0.0);
            for (int s = 0; s < taps; ++s) {
                vec2 uv;
                if (taps == 1) {
                    uv = vec2(0.5, 0.5);
                } else if (taps == 2) {
                    uv = (s == 0) ? vec2(0.25, 0.25) : vec2(0.75, 0.75);
                } else {
                    uv = vec2(((s & 1) == 0) ? 0.25 : 0.75, ((s & 2) == 0) ? 0.25 : 0.75);
                }
                vec3 q = center + (2.0 * uv.x - 1.0) * la + (2.0 * uv.y - 1.0) * lb;
                vec3 toL = q - p;
                float d2 = max(dot(toL, toL), 0.05);
                float dist = sqrt(d2);
                vec3 L = toL / dist;
                float cosL = max(dot(-L, ln), 0.0);
                float cosS = max(dot(n, L), 0.0);
                if (cosL <= 0.0001 || cosS <= 0.0001) {
                    continue;
                }
                if (bvhShadowDispatch(p + n * BVH_EPS, L, dist - 0.006, mode, primCount, accel)) {
                    continue;
                }
                visSum += 1.0;
                diffAcc += diff * lc * area * (cosL * cosS / d2);
            }
            sum += diffAcc * invTaps;
            visFrac = visSum * invTaps;
        } else {
            visFrac = bvhShadowDispatch(p + n * BVH_EPS, Lc, sqrt(dc2) - 0.01, mode, primCount, accel) ? 0.0 : 1.0;
        }
        if (visFrac > 0.001 && cosLc > 0.0001) {
            vec3 H = normalize(V + Lc);
            float nDotH = max(dot(n, H), 0.0);
            float vDotH = max(dot(V, H), 0.0);
            float D = distributionGGX(nDotH, roughC);
            float G = geometrySmith(nDotV, cosSc, roughC);
            vec3 F = fresnelSchlick(vDotH, F0);
            vec3 spec = (D * G * F) / max(4.0 * nDotV * cosSc, 1.0e-3);
            sum += spec * lc * area * (cosLc * cosSc / dc2) * visFrac;
        }
    }
    return sum;
}

vec3 bvhTraceScene(vec3 ro, vec3 rd, int mode, int numLights, int primCount, int quality,
                    int accel) {
    vec3 pO[BVH_RAY_STACK];
    vec3 pD[BVH_RAY_STACK];
    vec3 pW[BVH_RAY_STACK];
    int pDepth[BVH_RAY_STACK];
    int sp = 0;
    pO[sp] = ro;
    pD[sp] = normalize(rd);
    pW[sp] = vec3(1.0);
    pDepth[sp] = 0;
    sp = 1;

    vec3 accum = vec3(0.0);
    for (int iter = 0; iter < 16 && sp > 0; ++iter) {
        --sp;
        vec3 o = pO[sp];
        vec3 d = pD[sp];
        vec3 w = pW[sp];
        int depth = pDepth[sp];
        if (max(w.r, max(w.g, w.b)) < 0.006) {
            continue;
        }

        float tHit;
        vec3 nOut;
        int matId;
        int primFlags;
        if (!bvhTraceDispatch(o, d, 80.0, mode, primCount, accel, tHit, nOut, matId, primFlags)) {
            accum += w * vec3(0.012, 0.015, 0.024);
            continue;
        }
        vec3 p = o + d * tHit;
        bool entering = dot(d, nOut) < 0.0;
        vec3 n = entering ? nOut : -nOut;

        if ((primFlags & BVH_PRIM_EMISSIVE) != 0) {
            int mb = BVH_MAT_TEX + matId * 6;
            vec4 m3 = bvhTexel(mb + 3);
            vec4 m4 = bvhTexel(mb + 4);
            vec4 m5 = bvhTexel(mb + 5);
            vec3 emissive = vec3(bvhN2(m3.r, m3.g), bvhN2(m3.b, m3.a), bvhN2(m4.r, m4.g)) * 16.0;
            if (bvhN2(m5.b, m5.a) > 0.5) {
                emissive *= bvhPulseAt(p);
            }
            accum += w * emissive;
            continue;
        }

        bool isGlass = (primFlags & BVH_PRIM_TRANSPARENT) != 0;
        if (isGlass && mode != 1) {
            if (depth >= BVH_MAX_DEPTH) {
                continue;
            }
            int mb = BVH_MAT_TEX + matId * 6;
            vec4 m0 = bvhTexel(mb);
            vec4 m1 = bvhTexel(mb + 1);
            vec4 m2 = bvhTexel(mb + 2);
            vec4 m4 = bvhTexel(mb + 4);
            vec3 albedo = vec3(bvhN2(m0.r, m0.g), bvhN2(m0.b, m0.a), bvhN2(m1.r, m1.g));
            float matIor = 1.0 + bvhN2(m4.b, m4.a);
            float cosI = clamp(-dot(d, n), 0.0, 1.0);
            float n1 = entering ? 1.0 : matIor;
            float n2 = entering ? matIor : 1.0;
            float eta = n1 / n2;
            float sinT2 = eta * eta * max(1.0 - cosI * cosI, 0.0);
            bool tir = sinT2 >= 1.0;
            float F = 1.0;
            if (!tir) {
                float cosT = sqrt(max(1.0 - sinT2, 0.0));
                float rs = (n1 * cosI - n2 * cosT) / max(n1 * cosI + n2 * cosT, 1.0e-5);
                float rp = (n2 * cosI - n1 * cosT) / max(n2 * cosI + n1 * cosT, 1.0e-5);
                F = clamp(0.5 * (rs * rs + rp * rp), 0.0, 1.0);
            }
            if (!tir && sp < BVH_RAY_STACK - 1) {
                vec3 T = refract(d, n, eta);
                if (dot(T, T) > 1.0e-6) {
                    vec3 tint = entering ? albedo : vec3(1.0);
                    pO[sp] = p - n * BVH_EPS;
                    pD[sp] = normalize(T);
                    pW[sp] = w * (1.0 - F) * tint;
                    pDepth[sp] = depth + 1;
                    ++sp;
                }
            }
            if ((depth == 0 || tir) && F > 0.015 && sp < BVH_RAY_STACK) {
                pO[sp] = p + n * BVH_EPS;
                pD[sp] = normalize(reflect(d, n));
                pW[sp] = w * F;
                pDepth[sp] = depth + 1;
                ++sp;
            }
            continue;
        }

        int mb = BVH_MAT_TEX + matId * 6;
        vec4 m0 = bvhTexel(mb);
        vec4 m1 = bvhTexel(mb + 1);
        vec4 m2 = bvhTexel(mb + 2);
        vec4 m5 = bvhTexel(mb + 5);
        vec3 albedo = vec3(bvhN2(m0.r, m0.g), bvhN2(m0.b, m0.a), bvhN2(m1.r, m1.g));
        float rough = isGlass ? 0.16 : bvhN2(m1.b, m1.a);
        float metal = bvhN2(m2.r, m2.g);
        float pattern = bvhN2(m5.r, m5.g) * 4.0;

        // Wall panel seams / checkerboard floor / ceiling tile grid.
        if (pattern > 1.5 && pattern < 2.5) {
            float u = abs(nOut.x) > 0.5 ? p.z : p.x;
            float g = abs(fract(u / 1.1 + 0.5) - 0.5) * 1.1;
            float seam = smoothstep(0.0, 0.028, g);
            albedo *= mix(0.55, 1.0, seam);
            float nz = valueNoise3(p * 0.65);
            albedo *= 0.88 + 0.24 * nz;
        } else if (pattern > 0.5 && pattern < 1.5) {
            vec2 f = p.xz / 0.85;
            vec2 cell = floor(f);
            float parity = mod(cell.x + cell.y, 2.0);
            float fx = fract(f.x);
            float fz = fract(f.y);
            float edge = min(min(fx, 1.0 - fx), min(fz, 1.0 - fz));
            float seam = smoothstep(0.0, 0.05, edge);
            float vein = valueNoise3(vec3(p.x * 2.3, 0.37, p.z * 2.3));
            vec3 lightTile = albedo * (0.88 + 0.18 * vein);
            vec3 darkTile = vec3(0.026, 0.030, 0.040) * (0.72 + 0.55 * vein);
            albedo = mix(lightTile, darkTile, parity);
            albedo = mix(vec3(0.045, 0.050, 0.060), albedo, seam);
            rough = mix(0.72, mix(rough, rough + 0.02, parity), seam);
        } else if (pattern > 2.5) {
            float gx = abs(fract(p.x / 1.2 + 0.5) - 0.5) * 1.2;
            float gz = abs(fract(p.z / 1.2 + 0.5) - 0.5) * 1.2;
            float seam = smoothstep(0.0, 0.035, min(gx, gz));
            albedo *= mix(0.70, 1.0, seam);
        }

        vec3 V = -d;
        vec3 direct = bvhDirectLighting(p, n, V, albedo, rough, metal, depth, numLights, quality,
                                        mode, primCount, accel);
        vec3 amb = mix(scene.pbrGroundAmbient.rgb, scene.pbrSkyAmbient.rgb, 0.5 + 0.5 * n.y);
        vec3 ambientCol = albedo * (1.0 - metal) * amb;
        accum += w * (direct + ambientCol);

        if (mode != 1 && depth == 0 && sp < BVH_RAY_STACK) {
            float nDotV = max(dot(n, V), 0.0);
            vec3 F0 = mix(vec3(0.04), albedo, metal);
            vec3 Fv = fresnelSchlick(nDotV, F0);
            bool isFloor = pattern > 0.5 && pattern < 1.5;
            float smoothness = 1.0 - clamp(rough, 0.0, 1.0);
            float reflW = (metal > 0.5) ? 1.0 : mix(0.35, 1.0, smoothness);
            if (isFloor) {
                reflW *= 1.8;
            }
            vec3 rw = w * Fv * reflW;
            bool wantRefl = (metal > 0.35) || isFloor || rough < 0.20;
            if (wantRefl && max(rw.r, max(rw.g, rw.b)) > 0.004) {
                pO[sp] = p + n * BVH_EPS;
                pD[sp] = reflect(d, n);
                pW[sp] = rw;
                pDepth[sp] = depth + 1;
                ++sp;
            }
        }
    }
    return accum;
}

vec3 bvhShadeScene(vec3 ro, vec3 rd, vec3 rayDx, vec3 rayDy) {
    int mode = int(pc.specular + 0.5);
    int quality = int(clamp(pc.roughness + 0.5, 0.0, 2.0));
    int accel = int(clamp(pc.metallic + 0.5, 0.0, 4.0));
    int numLights = int(bvhReadF(3) + 0.5);
    int primCount = int(bvhReadF(1) + 0.5);
    int ns = int(clamp(pc.baseColor.a + 0.5, 1.0, 4.0));
    vec3 acc = vec3(0.0);
    for (int s = 0; s < ns; ++s) {
        vec2 o = vec2(0.0);
        if (ns == 2) {
            o = (s == 0) ? vec2(-0.25, -0.25) : vec2(0.25, 0.25);
        } else if (ns >= 3) {
            if (s == 0) {
                o = vec2(-0.375, -0.125);
            } else if (s == 1) {
                o = vec2(0.125, -0.375);
            } else if (s == 2) {
                o = vec2(0.375, 0.125);
            } else {
                o = vec2(-0.125, 0.375);
            }
        }
        vec3 r = normalize(rd + rayDx * o.x + rayDy * o.y);
        acc += bvhTraceScene(ro, r, mode, numLights, primCount, quality, accel);
    }
    return acc / float(ns);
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

#include "sampling_scene.glsl"
#include "raydiff_scene.glsl"
#include "texmapping_scene.glsl"
#include "image_texture_scene.glsl"
#include "bump_floor_scene.glsl"
#include "dragon_fog_scene.glsl"

void main() {
    vec4 texel = texture(uTexture, vUV);
    bool isPbr = (pc.materialFlags & MATERIAL_PBR) != 0;
    vec3 albedo = texel.rgb * pc.baseColor.rgb * vColor;
    float alpha = isPbr ? 1.0 : texel.a * pc.baseColor.a;

    vec3 color;
    if ((pc.materialFlags & MATERIAL_PBR_DRAGONFOG_FOG) != 0) {
        color = dragonfogShadeFog();
    } else if ((pc.materialFlags & MATERIAL_PBR_DRAGONFOG_SCENE) != 0) {
        color = dragonfogShadeScene();
    } else if ((pc.materialFlags & MATERIAL_PBR_BUMPFLOOR_SCENE) != 0) {
        color = bumpfloorShadeScene();
    } else if ((pc.materialFlags & MATERIAL_PBR_IMAGETEX_SCENE) != 0) {
        color = imagetexShadeScene();
    } else if ((pc.materialFlags & MATERIAL_PBR_TEXMAPPING_SCENE) != 0) {
        color = texmappingShadeScene();
    } else if ((pc.materialFlags & MATERIAL_PBR_RAYDIFF_SCENE) != 0) {
        color = raydiffShadeScene();
    } else if ((pc.materialFlags & MATERIAL_PBR_SAMPLING_SCENE) != 0) {
        color = samplingShadeScene();
    } else if ((pc.materialFlags & MATERIAL_UNLIT) != 0) {
        color = albedo * max(pc.emissive, 0.0);
    } else if (isPbr) {
        vec3 normal = normalize(vNormal);
        vec3 toLight = scene.lightPosition.xyz - vWorldPosition;
        vec3 lightDir = normalize(toLight);
        vec3 viewDir = normalize(scene.cameraPosition.xyz - vWorldPosition);
        if ((pc.materialFlags & MATERIAL_PBR_BVH_SCENE) != 0) {
            vec3 rayDir = normalize(vWorldPosition - scene.cameraPosition.xyz);
            vec3 rayDx = dFdx(rayDir);
            vec3 rayDy = dFdy(rayDir);
            color = bvhShadeScene(scene.cameraPosition.xyz, rayDir, rayDx, rayDy);
        } else if ((pc.materialFlags & MATERIAL_PBR_GLASS_DSDF) != 0) {
            vec3 rayDir = normalize(vWorldPosition - scene.cameraPosition.xyz);
            vec3 rayDx = dFdx(rayDir);
            vec3 rayDy = dFdy(rayDir);
            color = gcShadeGlassCupScene(scene.cameraPosition.xyz, rayDir, rayDx, rayDy);
        } else if ((pc.materialFlags & MATERIAL_PBR_WATER_POOL) != 0) {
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
