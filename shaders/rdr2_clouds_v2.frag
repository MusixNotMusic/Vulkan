#version 460

// RDR2-style procedural volumetric clouds v2 (SIGGRAPH 2019, "Creating the
// Atmospheric World of Red Dead Redemption 2: A Complete and Integrated
// Solution", F. Bauer / Rockstar Games) coupled with the physically-based sky
// and atmosphere model of "A Scalable and Production Ready Sky and Atmosphere
// Rendering Technique" (S. Hillaire, EGSR 2020).
//
// v2 changes vs rdr2_clouds.frag:
//   * Frame-indexed jitter (frame index comes from the scene UBO) so the
//     half-resolution raw target can be accumulated over time by
//     rdr2_clouds_v2_temporal.frag.
//   * Outputs linear scene-referred HDR radiance; exposure and ACES tone
//     mapping move to the temporal/composite passes after accumulation.
//   * Same atmospheric model, density model, weather simulation, lighting and
//     composite distance-key encoding as v1 so v1 remains the reference path.
//
//   * Earth atmosphere: Rayleigh + Mie scattering/absorption + ozone
//     absorption in a spherical 6360/6460 km atmosphere.
//   * Transmittance LUT 256x64 and multiple-scattering LUT 32x32 (Psi_ms,
//     isotropic infinite-order geometric series) generated offline into the
//     static RGBA16F atlas `atmosphere_lut.h2d` (scene-set binding 3).
//   * Dynamic Sky-View LUT 192x108 (rendered by sky_view_lut.frag every frame
//     from the current camera altitude and sun direction, scene-set binding 2):
//     rgb = in-scattered sky radiance (including the Mie halo and multiple
//     scattering), a = transmittance to the ground / top of atmosphere.
//   * Sun disk composited per pixel with the transmittance LUT; clouds sample
//     sun transmittance at their own altitude so sunset light reddens and
//     high clouds stay lit while the ground darkens.
//   * Physical sky and lighting (Rayleigh + Mie + ozone, transmittance and
//     multiple-scattering LUTs, dynamic Sky-View LUT) drive sky radiance, sun
//     transmittance and hemispheric ambient light.
//   * Physical LUT aerial perspective: ground radiance is composited through
//     the Sky-View LUT in-scatter / transmittance (Hillaire 2020), and clouds
//     are attenuated by the view transmittance LUT (analytic extinction
//     fallback when a downward ray is planet-occluded in the LUT) plus a
//     Sky-View prefix in-scatter where clouds occlude the background.
//
// Cloud pipeline (full-screen pass; half-resolution RGBA16F target when
// CloudSettings::halfRes == 1 + ground-aware Catmull-Rom bicubic composite):
//   * Runtime two-layer CPU weather simulation (WeatherSimulation) writes a
//     dynamic 128x128 RGBA8 weather map (scene-set binding 4, linear-repeat,
//     mipmapped): R = sparse local coverage, G = cloud type (stratus ->
//     cumulus -> congestus -> cumulonimbus), B = wetness/precipitation,
//     A = wind shear / upper-layer convection. Pressure-gradient winds,
//     convergence, condensation and pressure feedback advect the two layers
//     and generate localized cloud clusters separated by clear-sky gaps.
//   * Cloud-type dependent height gradients + height perturbation + wave/
//     wind-shear tilt + Perlin-Worley shape (128^3) and Worley detail erosion
//     (64^3) volumes inside the per-preset curved altitude shell.
//   * IGN-jittered distance-adaptive stepping (in-cloud 34-200 m, clear air
//     geometric stride capped at 4x / 900 m), backtrack on cloud entry,
//     transmittance early-out < 0.01.
//   * Sun-shadow march reusing the weather sample with coarse shape-only
//     density, geometric step growth, tau > 12 early-out; dual-lobe HG cloud
//     phase + silver lobe, 4-octave multi-scattering, powder term, physically
//     coloured sky/ground hemispheric ambient and physical sun transmittance.
//   * Sea-level curved planet ground with analytic box-filtered anti-aliased
//     checkerboard, weather-map cloud shadows, physical sun direct + sky
//     ambient lighting, aerial-perspective haze via the Sky-View LUT.
//
// Output: rgb = tone-mapped colour, a = signed distance key for the composite:
//   < 0 : opaque ground (-clamp(dist/80km))
//   > 0 : cloud hit distance (clamp(first cloud hit/80km)) or 1.0 for open sky.

#include "atmosphere_common.glsl"

layout(location = 0) in vec2 vNdc;

layout(set = 1, binding = 0) uniform sampler3D uShape;    // RGBA shape noise: R Perlin-Worley, GBA Worley FBM
layout(set = 0, binding = 1) uniform sampler3D uDetail;   // RGBA detail noise: RGB Worley FBM erosion
layout(set = 0, binding = 2) uniform sampler2D uSkyViewLut;  // dynamic physical sky-view LUT
layout(set = 0, binding = 3) uniform sampler2D uAtmoLut;     // static transmittance + multiscatter LUT atlas
layout(set = 0, binding = 4) uniform sampler2D uWeather;     // dynamic simulated weather map: local coverage, type, wetness, shear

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
    vec4 cloudShape;    // coverageScale, densityScale, baseAltitude, topAltitude
    vec4 cloudLook;     // windSpeed, weatherScale, erosionScale, silver
    vec4 cloudQuality;  // primary steps, light steps
    vec4 pbrSkyAmbient;
    vec4 pbrGroundAmbient;
    vec4 pbrFog;
    vec4 skyTint;
    mat4 prevViewProj;
    vec4 prevCameraPosition;
    vec4 cloudV2;       // x temporal blend, y history valid, z frame index, w debug view
} scene;

layout(location = 0) out vec4 outColor;

const float PLANET_RADIUS = ATMO_RG;
const float EXTINCTION = 0.016;          // per metre at density 1.0
const float BASE_TILE = 2900.0;          // world metres per tile of the 128^3 shape noise
// Absolute upper bound for the dynamic horizon-aware march range. The actual
// range is computed in main() from camera altitude and the planet horizon.
const float MAX_MARCH_DISTANCE = 1000000.0;
// Distance key compression: covers the full horizon (hundreds of km) so far
// clouds remain distinguishable from open sky in the temporal/composite passes.
const float CLOUD_DISTANCE_KEY = 400000.0;
// World-space high-altitude cirrus/cirrostratus layer (metres above sea level).
// Placed above the maximum camera altitude (11.5 km) so flying at the highest
// presets never puts the camera inside an opaque ice-cloud whiteout; the layer
// stays overhead from every preset and is still visible across the horizon.
const float HIGH_BASE_ALT = 12000.0;
const float HIGH_TOP_ALT = 16000.0;
const float HIGH_EXTINCTION = 2.4e-4;    // per metre at density 1.0 (thin ice cloud)
const float CHECKER_CELL = 24.0;         // metres
const float LIGHT_START_STEP = 30.0;     // first sun-shadow step (metres)
const float LIGHT_STEP_GROWTH = 1.16;    // geometric growth of the sun-shadow march
const int MATERIAL_MAX_LIGHT_STEPS = 24;

struct CloudEnv {
    float time;
    float frameIndex;
    float baseAlt;
    float topAlt;
    float layerThickness;
    float coverageScale;
    float densityScale;
    float windSpeed;
    float weatherScale;
    float erosionScale;
    float silver;
    vec3 windDir;
};

CloudEnv makeCloudEnv() {
    CloudEnv env;
    env.time = scene.skyParams.x;
    env.frameIndex = scene.cloudV2.z;
    env.baseAlt = scene.cloudShape.z;
    env.topAlt = scene.cloudShape.w;
    env.layerThickness = max(env.topAlt - env.baseAlt, 1.0);
    env.coverageScale = max(scene.cloudShape.x, 0.0);
    env.densityScale = max(scene.cloudShape.y, 0.0);
    env.windSpeed = scene.cloudLook.x;
    env.weatherScale = scene.cloudLook.y;
    env.erosionScale = clamp(scene.cloudLook.z, 0.0, 2.5);
    env.silver = scene.cloudLook.w;
    env.windDir = normalize(vec3(0.85, 0.0, 0.35));
    return env;
}

// ---------------------------------------------------------------------------
// Tone mapping / noise / cloud phase helpers
// ---------------------------------------------------------------------------
float acesToneMap(float x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

vec3 acesToneMap(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

// Interleaved gradient noise: low-cost screen-space dither for march offsets.
float ignNoise(vec2 pixelPos) {
    return fract(52.9829189 * fract(dot(pixelPos, vec2(0.06711056, 0.00583715))));
}

float remapClamp(float v, float inMin, float inMax, float outMin, float outMax) {
    return outMin + clamp((v - inMin) / max(inMax - inMin, 1.0e-5), 0.0, 1.0) * (outMax - outMin);
}

float henyeyGreenstein(float cosTheta, float g) {
    float g2 = g * g;
    float denominator = max(1.0 + g2 - 2.0 * g * cosTheta, 1.0e-4);
    return (1.0 - g2) / (4.0 * PI * pow(denominator, 1.5));
}

float cloudPhase(float cosTheta, float silver) {
    float base = 0.58 * henyeyGreenstein(cosTheta, 0.62) + 0.30 * henyeyGreenstein(cosTheta, -0.22) + 0.07;
    // Strong forward lobe -> bright silver lining when looking toward the sun.
    return base + 0.32 * silver * henyeyGreenstein(cosTheta, 0.93);
}

// ---------------------------------------------------------------------------
// Physical sky helpers (Sky-View LUT + static atmosphere LUT atlas)
// ---------------------------------------------------------------------------
vec4 sampleSkyViewLut(vec3 rd) {
    return textureLod(uSkyViewLut, skyViewLutUv(rd), 0.0);
}

// Estimate the sky dome's average radiance by sampling the Sky-View LUT at
// zenith and four 30-degree-elevation azimuths (for cloud / ground ambient).
vec3 skyHemisphereRadiance() {
    const float v30 = 0.78867513;  // 0.5 + 0.5 * sqrt(1/3), elevation 30 degrees
    vec3 sum = textureLod(uSkyViewLut, vec2(0.5, 0.995), 0.0).rgb * 0.32;
    sum += textureLod(uSkyViewLut, vec2(0.5, v30), 0.0).rgb * 0.17;
    sum += textureLod(uSkyViewLut, vec2(0.75, v30), 0.0).rgb * 0.17;
    sum += textureLod(uSkyViewLut, vec2(0.25, v30), 0.0).rgb * 0.17;
    sum += textureLod(uSkyViewLut, vec2(0.0, v30), 0.0).rgb * 0.17;
    return sum * ATMO_SUN_ILLUMINANCE;
}

// ---------------------------------------------------------------------------
// RDR2 cloud density model: weather map + height gradient + 3D noise erosion
// ---------------------------------------------------------------------------
float heightGradient(float h, float cloudType) {
    // Stratus: thin low sheet; Cumulus: flat condensation base + gradual top
    // fade; Congestus: deeper column; Cumulonimbus: towering core through the
    // whole shell (the deep shell height comes from the cloud-type preset).
    // Top fades stay linear so the silhouette is driven by the 3D shape noise
    // and erosion rather than collapsing to a flat plateau.
    float stratus = smoothstep(0.0, 0.075, h) * clamp(remapClamp(h, 0.12, 0.48, 1.0, 0.0), 0.0, 1.0);
    float cumulus = smoothstep(0.0, 0.055, h) * clamp(remapClamp(h, 0.30, 1.02, 1.0, 0.0), 0.0, 1.0);
    float congestus = smoothstep(0.0, 0.050, h) * clamp(remapClamp(h, 0.58, 1.05, 1.0, 0.0), 0.0, 1.0);
    float cumulonimbus = smoothstep(0.0, 0.045, h) * clamp(remapClamp(h, 0.80, 1.08, 1.0, 0.0), 0.0, 1.0);
    float t = clamp(cloudType, 0.0, 1.0);
    float g;
    if (t < 0.32) {
        g = mix(stratus, cumulus, t / 0.32);
    } else if (t < 0.60) {
        g = mix(cumulus, congestus, (t - 0.32) / 0.28);
    } else if (t < 0.82) {
        g = mix(congestus, cumulonimbus, (t - 0.60) / 0.22);
    } else {
        g = cumulonimbus;
    }
    return g;
}

// 2D weather lookup for a world position. The CPU simulation advects its two
// layers itself, so the map is sampled directly in world space (no extra
// global drift). Far distances cap the weather mip near mip 1.5 instead of
// averaging the whole 128^2 grid: high mips dilute local coverage peaks toward
// the global mean, which used to push the coverage remap below 1 and erase
// distant clouds entirely. A slow world-space warp breaks the 85 km tile grid
// at altitude without making clouds follow the camera.
vec4 sampleWeatherMap(vec3 worldPos, float dist, float lodBias, CloudEnv env) {
    float safeDist = max(dist, 1.0);
    float lodWeather = clamp(log2(safeDist / 90000.0), 0.0, 1.5) + lodBias;
    vec2 uv = worldPos.xz * env.weatherScale;
    vec2 warp = vec2(sin(worldPos.z * 0.000031 + env.time * 0.004),
                     cos(worldPos.x * 0.000027 - env.time * 0.003)) *
                (0.024 + 0.010 * sin(worldPos.x * 0.000013));
    return textureLod(uWeather, uv + warp, lodWeather);
}

// Density evaluation given a pre-fetched weather sample. `dist` is the march
// distance from the camera; each noise layer is sampled at a distance-derived
// mip level so primary and secondary marches stay stable and distant clouds do
// not alias into speckle. `lodBias` adds extra prefiltering for the coarse
// sun-shadow march (which skips the detail-erosion fetch entirely).
float cloudDensityFromWeather(vec3 worldPos, float h, vec4 weather, float coverage, float dist, float lodBias,
                              CloudEnv env) {
    if (h < 0.0 || h > 1.0 || coverage <= 0.001) {
        return 0.0;
    }
    float safeDist = max(dist, 1.0);
    float farFade = smoothstep(60000.0, 220000.0, safeDist);
    // Keep macro silhouettes alive at range: cap the base-shape mip at 2.5
    // (instead of letting it blur to a constant) and compensate the coverage
    // threshold slightly with distance so filtered noise peaks still exceed
    // the remap threshold. Detail erosion fades separately below.
    float lodShape = clamp(log2(safeDist / 16000.0), 0.0, 2.5) + lodBias;
    float effectiveCoverage = clamp(coverage * mix(1.0, 1.18, farFade), 0.0, 1.0);
    float cloudType = weather.g;
    float shear = weather.a;

    // Upper-tropospheric wind shear tilts towers and spreads storm tops
    // downwind; strong shear on deep convection also stretches the anvil.
    float tilt = h * h * 520.0 * (0.22 + 0.78 * shear);
    float anvil = smoothstep(0.62, 0.96, h) * smoothstep(0.55, 0.95, cloudType) * shear;
    vec3 sheared = worldPos + env.windDir * (tilt + anvil * 900.0);

    // Cheap world-space analytic domain warp: twists the lattice-aligned noise
    // into more organic billows/curls without an extra texture fetch and stays
    // completely anchored to world coordinates (independent of camera height).
    vec3 warpField = vec3(
        sin(worldPos.y * 0.00110 + worldPos.x * 0.00037),
        sin(worldPos.z * 0.00093 + worldPos.y * 0.00051),
        cos(worldPos.x * 0.00081 - worldPos.z * 0.00043));
    vec3 shaped = sheared + warpField * (85.0 + 115.0 * shear);

    // Low-frequency base shape: tileable Perlin-Worley dilated by Worley FBM.
    vec4 low = textureLod(uShape, shaped / BASE_TILE, lodShape);
    float lowFbm = dot(low.gba, vec3(0.625, 0.25, 0.125));

    // Low-frequency height perturbation undulates the condensation base so
    // cloud bottoms do not sit on a perfectly flat altitude plane.
    float hPerturbed = clamp(h + (low.g - 0.5) * 0.045, 0.0, 1.0);
    float heightGrad = heightGradient(hPerturbed, cloudType);
    if (heightGrad <= 0.001) {
        return 0.0;
    }

    float baseShape = remapClamp(low.r, lowFbm - 1.0, 1.0, 0.0, 1.0);
    baseShape *= heightGrad;
    // Local coverage remap trims the field into distinct cloud islands and
    // keeps large clear-sky gaps between simulated clusters.
    float baseCloud = clamp(remapClamp(baseShape, 1.0 - effectiveCoverage, 1.0, 0.0, 1.0), 0.0, 1.0);
    if (baseCloud <= 0.001) {
        return 0.0;
    }

    float shellFade = smoothstep(0.0, 0.010, hPerturbed) * (1.0 - smoothstep(0.990, 1.0, hPerturbed));

    // Coarse mode (sun-shadow march, lodBias > 0.4): skip the high-frequency
    // erosion fetch. The base shape already carries the macro density, so the
    // secondary march gets smoother shadows at roughly half the fetch cost.
    if (lodBias > 0.4) {
        float coarse = baseCloud * mix(1.0, 1.32, weather.b);
        return coarse * shellFade;
    }

    // High-frequency Worley erosion sampled at 4x tiling; domain-warped by the
    // low-frequency shape channels and advected in world space. The detail mip
    // is capped at 4.5 so far clouds keep the same erosion offset instead of
    // collapsing or aliasing into speckle.
    float lodDetail = clamp(log2(safeDist / 6500.0), 0.0, 4.5) + lodBias;
    vec3 detailUv = shaped * (4.0 / BASE_TILE) +
                    (low.gba - 0.5) * 0.09 +
                    vec3(-0.0035, 0.0048, 0.0022) * (env.windSpeed * env.time);
    vec3 high = textureLod(uDetail, detailUv, lodDetail).rgb;
    float highFbm = dot(high, vec3(0.625, 0.25, 0.125));
    float detailMod = mix(highFbm, 1.0 - highFbm, clamp(hPerturbed * 5.0, 0.0, 1.0));
    float stratusEase = mix(0.72, 1.0, smoothstep(0.18, 0.48, cloudType));
    float erosionStrength = mix(0.16, 0.30, smoothstep(0.0, 0.6, hPerturbed)) * env.erosionScale * stratusEase;
    float density = remapClamp(baseCloud, detailMod * erosionStrength, 1.0, 0.0, 1.0);

    // Wetness thickens storm cores; soft fade at the shell boundaries.
    density = clamp(density, 0.0, 1.0);
    density *= mix(1.0, 1.38, weather.b);
    density *= shellFade;
    return density;
}

float cloudDensity(vec3 worldPos, float h, float dist, float lodBias, CloudEnv env) {
    vec4 weather = sampleWeatherMap(worldPos, dist, lodBias, env);
    float coverage = clamp(weather.r * env.coverageScale, 0.0, 1.0);
    return cloudDensityFromWeather(worldPos, h, weather, coverage, dist, lodBias, env);
}

// ---------------------------------------------------------------------------
// High-altitude cirrus / cirrostratus layer (world-anchored, 8.4 - 12.6 km).
// Thin ice-cloud streaks driven by the upper-tropospheric shear channel of
// the weather simulation, so the sky stays rich even when the camera is above
// the low convective deck. Uses the same tileable noise volumes at a larger,
// wind-stretched scale and a much lower extinction than liquid clouds.
// ---------------------------------------------------------------------------
float highCloudCoverage(vec4 weather, CloudEnv env) {
    float coverageBoost = mix(0.85, 1.20, clamp(env.coverageScale * 0.6, 0.0, 1.0));
    float baseCoverage = 0.15 + 0.28 * weather.a + 0.16 * weather.b;
    return clamp(baseCoverage * coverageBoost, 0.0, 0.78);
}

float highCloudDensity(vec3 worldPos, float altitude, float dist, float lodBias, CloudEnv env) {
    if (altitude <= HIGH_BASE_ALT || altitude >= HIGH_TOP_ALT) {
        return 0.0;
    }
    vec4 weather = sampleWeatherMap(worldPos, dist, lodBias, env);
    float coverage = highCloudCoverage(weather, env);
    if (coverage <= 0.01) {
        return 0.0;
    }
    float h = clamp((altitude - HIGH_BASE_ALT) / (HIGH_TOP_ALT - HIGH_BASE_ALT), 0.0, 1.0);

    // Stretch the horizontal noise along the wind direction to form long
    // fibrous cirrus streaks while keeping the field fully world-anchored.
    vec2 wind2 = env.windDir.xz / max(length(env.windDir.xz), 1.0e-4);
    float along = dot(worldPos.xz, wind2) + env.time * env.windSpeed * 7.0;
    vec2 across = worldPos.xz - wind2 * dot(worldPos.xz, wind2);
    vec2 streak = wind2 * (along * 0.16) + across;
    streak += vec2(sin(worldPos.z * 0.00033 + worldPos.y * 0.00021),
                   sin(worldPos.x * 0.00041 - worldPos.y * 0.00017)) * 360.0;

    float shapeLod = clamp(log2(max(dist, 1.0) / 70000.0), 0.0, 2.0) + lodBias;
    vec3 shapeCoord = vec3(streak.x, worldPos.y * 0.28, streak.y) / 14000.0 + vec3(0.37, 0.11, 0.73);
    vec4 low = textureLod(uShape, shapeCoord, shapeLod);
    float lowFbm = dot(low.gba, vec3(0.625, 0.25, 0.125));
    float baseShape = remapClamp(low.r, lowFbm - 1.0, 1.0, 0.0, 1.0);
    float cloud = clamp(remapClamp(baseShape, 1.0 - coverage, 1.0, 0.0, 1.0), 0.0, 1.0);
    if (cloud <= 0.001) {
        return 0.0;
    }

    // Wispy vertical profile: thin veil with soft base/top entrainment.
    float vertical = smoothstep(0.0, 0.12, h) * (1.0 - smoothstep(0.55, 1.0, h));
    if (vertical <= 0.001) {
        return 0.0;
    }

    float detailLod = clamp(log2(max(dist, 1.0) / 22000.0), 0.0, 3.0) + lodBias;
    vec3 detailCoord = vec3(streak.x, worldPos.y * 0.18, streak.y) / (14000.0 * 0.22) +
                       vec3(0.41, 0.07, 0.73) +
                       vec3(0.0013, 0.0007, 0.0004) * (env.time * env.windSpeed);
    float filament = textureLod(uDetail, detailCoord, detailLod).r;
    float wisp = mix(0.22, 1.0, smoothstep(0.30, 0.80, filament));
    float density = cloud * vertical * wisp * 0.72;
    return clamp(density, 0.0, 1.0);
}

// ---------------------------------------------------------------------------
// Physical LUT aerial perspective helpers
// ---------------------------------------------------------------------------
// View transmittance from the camera to a point at `dist` along `rd`.
// Upward rays use the exact transmittance-LUT ratio T(cam->TOA)/T(point->TOA);
// rays whose continuation at the sample is planet-occluded (where the LUT
// stores zero) fall back to a midpoint quadrature of the same atmosphere
// extinction profile used to build the LUT.
vec3 viewTransmittanceToDistance(vec3 rd, float camAlt, float dist) {
    if (dist <= 1.0) {
        return vec3(1.0);
    }
    float r0 = ATMO_RG + camAlt;
    float rSq = r0 * r0 + 2.0 * r0 * rd.y * dist + dist * dist;
    float rS = sqrt(max(rSq, 1.0));
    if (rS < ATMO_RT - 1.0) {
        vec3 rel = rd * dist;
        vec3 p = vec3(rel.x, ATMO_RG + camAlt + rel.y, rel.z);
        vec3 up = p / max(length(p), 1.0);
        float muS = dot(up, rd);
        if (muS > 0.02) {
            vec3 tCam = sampleTransmittanceLut(uAtmoLut, r0, clamp(rd.y, -1.0, 1.0));
            vec3 tPoint = sampleTransmittanceLut(uAtmoLut, rS, clamp(muS, -1.0, 1.0));
            float minPoint = min(tPoint.r, min(tPoint.g, tPoint.b));
            float minCam = min(tCam.r, min(tCam.g, tCam.b));
            if (minPoint > 0.02 && minCam > 0.001) {
                return clamp(tCam / tPoint, vec3(0.0), vec3(1.0));
            }
        }
    }
    const int AP_STEPS = 8;
    float dt = dist / float(AP_STEPS);
    vec3 tau = vec3(0.0);
    for (int i = 0; i < AP_STEPS; ++i) {
        float tm = (float(i) + 0.5) * dt;
        float r2 = r0 * r0 + 2.0 * r0 * rd.y * tm + tm * tm;
        float alt = max(sqrt(max(r2, 1.0)) - ATMO_RG, 0.0);
        tau += atmosphereExtinction(alt) * dt;
    }
    return exp(-tau);
}

// ---------------------------------------------------------------------------
// Ground: curved sea-level planet sphere with checkerboard + cloud shadows.
// Lighting is physically based (transmittance LUT + Sky-View LUT ambient).
// Atmospheric in-scatter / transmittance is applied in main() from skySample.
// ---------------------------------------------------------------------------
bool intersectGround(vec3 rd, float camAlt, out float tHit) {
    float a = max(1.0 - rd.y * rd.y, 0.0) / (2.0 * PLANET_RADIUS);
    float b = rd.y;
    float c = camAlt;
    float disc = b * b - 4.0 * a * c;
    tHit = 0.0;
    if (disc < 0.0 || b >= 0.0) {
        return false;
    }
    float s = sqrt(disc);
    float q = -0.5 * (b - s);
    float ra = q / max(a, 1.0e-12);
    float rb = (abs(q) > 1.0e-18) ? c / q : 1.0e9;
    tHit = min(ra, rb);
    return tHit > 0.0;
}

// Antiderivative of the square wave sign(sin(pi * x)): a triangle wave in
// [-0.5, 0.5]. Integrating it across a pixel footprint gives the exact 1D
// box-filtered square wave, so a checkerboard averaged over the footprint is
// simply 0.5 - 0.5 * filteredX * filteredY.
float squareWaveIntegral(float x) {
    return 0.5 - abs(mod(x, 2.0) - 1.0);
}

float filteredSquareWave(float x, float width) {
    float invWidth = 1.0 / max(width, 1.0e-5);
    return clamp((squareWaveIntegral(x + 0.5 * width) - squareWaveIntegral(x - 0.5 * width)) * invWidth,
                 -1.0, 1.0);
}

vec3 shadeGround(vec3 rd, vec3 ro, vec3 sunDir, float camAlt, CloudEnv env, vec3 skyAvgRadiance, float tHit,
                 vec3 rdDx, vec3 rdDy) {
    vec3 rel = rd * tHit;
    vec3 worldPos = ro + rel;
    vec2 hitXz = worldPos.xz;

    // Analytic box-filtered checkerboard: neighbor-pixel rays give the ground
    // footprint in cell units, automatically correct for half-resolution
    // rendering, FOV and window size. Each axis is integrated over the pixel
    // footprint, so tile edges are anti-aliased instead of stair-stepped and
    // sub-pixel tiles smoothly converge to the average tile colour (no moire,
    // no distance fog cover-up).
    vec2 cellF = hitXz / CHECKER_CELL;
    float tX = 0.0;
    float tY = 0.0;
    vec2 footprint = vec2(2.0);
    const vec3 rdX = normalize(rd + rdDx);
    const vec3 rdY = normalize(rd + rdDy);
    if (intersectGround(rdX, camAlt, tX) && intersectGround(rdY, camAlt, tY)) {
        const vec2 cellX = (ro.xz + rdX.xz * tX) / CHECKER_CELL;
        const vec2 cellY = (ro.xz + rdY.xz * tY) / CHECKER_CELL;
        footprint = clamp(abs(cellX - cellF) + abs(cellY - cellF), vec2(1.0e-4), vec2(2.0));
    }
    const float checker = clamp(0.5 - 0.5 * filteredSquareWave(cellF.x, footprint.x) *
                                          filteredSquareWave(cellF.y, footprint.y),
                                0.0, 1.0);
    vec3 lightTile = vec3(0.30, 0.31, 0.29);
    vec3 darkTile = vec3(0.022, 0.025, 0.033);
    vec3 albedo = mix(lightTile, darkTile, checker);

    // Cloud shadows drifting over the checkerboard: project the simulated
    // weather map coverage along the sun direction onto the ground. The CPU
    // simulation already advects the weather field, so no extra drift is added.
    vec2 sunShift = (sunDir.xz / max(sunDir.y, 0.10)) * (env.baseAlt + env.layerThickness * 0.45);
    vec2 shadowUv = (hitXz + sunShift) * env.weatherScale;
    float shadowWeather = textureLod(uWeather, shadowUv, 0.0).r * env.coverageScale;
    float cloudShadow = smoothstep(0.12, 0.72, shadowWeather) * smoothstep(0.03, 0.35, sunDir.y);

    // Local ground normal and physically transmitted direct sunlight.
    vec3 p = vec3(rel.x, ATMO_RG + camAlt + rel.y, rel.z);
    vec3 normal = p / max(length(p), 1.0);
    vec3 sunTrans = sunTransmittanceAtRel(uAtmoLut, rel, camAlt, sunDir);
    float nDotL = max(dot(normal, sunDir), 0.0);
    vec3 direct = albedo * (sunTrans * ATMO_SUN_ILLUMINANCE * nDotL / PI) * (1.0 - 0.62 * cloudShadow);

    // Sky ambient: skyAvgRadiance is the hemispheric average sky radiance.
    vec3 ambient = albedo * skyAvgRadiance * (0.78 + 0.22 * (1.0 - cloudShadow));
    return direct + ambient;
}

// ---------------------------------------------------------------------------
// Cloud lighting & integration (cloud transmittance only; physical LUT aerial
// perspective is applied to the composed cloud / background in main()).
//
// Stepping:
//   * Clear-air steps grow geometrically and do not consume the primary
//     sample budget, so a ray can traverse the whole shell out to the horizon.
//     (The old fixed 40-60 iteration loop also counted empty steps, limiting
//     rays to the first few kilometres and making distant clouds vanish.)
//   * In-cloud samples consume the primary budget (steps + steps / 2) with
//     distance-adaptive fine steps; one backtrack refines cloud entry after a
//     long clear-air stride.
// ---------------------------------------------------------------------------
void integrateSegment(vec3 ro, vec3 rd, vec3 sunDir, float camAlt, float tStart, float tEnd, int steps, int lightSteps,
                      CloudEnv env, vec3 ambientSkyCol, vec3 ambientGroundCol,
                      inout vec3 accum, inout vec3 transmittance, inout float cloudHitT) {
    float camAltBase = ro.y;
    float ign = fract(ignNoise(gl_FragCoord.xy) + env.frameIndex * 0.61803398875);
    float intervalLength = max(tEnd - tStart, 1.0);
    float t = tStart + min(150.0, intervalLength * 0.02) * ign;
    float emptyStep = max(140.0, max(tStart * 0.04, intervalLength * 0.0006));
    float lastEmptyT = tStart;
    float sigmaPerDensity = EXTINCTION * env.densityScale;
    bool wasInCloud = false;
    bool didBacktrack = false;
    int sampleBudget = steps + steps / 2;
    int usedCloudSamples = 0;

    for (int i = 0; i < 256; ++i) {
        if (t >= tEnd || usedCloudSamples >= sampleBudget ||
            dot(transmittance, vec3(1.0 / 3.0)) < 10.0e-3) {
            break;
        }
        vec3 rel = rd * t;
        vec3 worldPos = ro + rel;
        float altitude = camAltBase + rel.y + dot(rel.xz, rel.xz) / (2.0 * PLANET_RADIUS);
        float h = (altitude - env.baseAlt) / env.layerThickness;

        vec4 weather = sampleWeatherMap(worldPos, t, 0.0, env);
        float coverage = clamp(weather.r * env.coverageScale, 0.0, 1.0);
        float density = 0.0;
        if (coverage > 0.001 && h > 0.0 && h < 1.0) {
            density = cloudDensityFromWeather(worldPos, h, weather, coverage, t, 0.0, env);
        }
        bool inCloud = density > 0.002;

        // Backtrack once per segment: when the first cloudy sample follows a
        // long clear-air stride, rewind to the previous clear sample and refine
        // the cloud entry with fine steps so thin edges and low-elevation rays
        // are not skipped over.
        if (inCloud && !wasInCloud && !didBacktrack && i > 0) {
            t = lastEmptyT;
            emptyStep = 60.0;
            didBacktrack = true;
            wasInCloud = false;
            continue;
        }

        float dtCloud = clamp(t * 0.0030, 36.0, 220.0);
        float dt = inCloud ? dtCloud : emptyStep;
        if (t + dt > tEnd) {
            dt = tEnd - t;
        }
        if (dt <= 0.0) {
            break;
        }

        if (inCloud) {
            if (cloudHitT < 0.0) {
                cloudHitT = t;
            }

            // Sun-shadow march: reused weather sample, prefiltered shape-only
            // density (coarse mode), geometric steps, low-discrepancy offsets
            // per interval and tau early exit after leaving the cloud.
            float opticalDepth = 0.0;
            float s = 0.0;
            float ds = LIGHT_START_STEP;
            for (int j = 0; j < MATERIAL_MAX_LIGHT_STEPS; ++j) {
                if (j >= lightSteps) {
                    break;
                }
                float sampleDist = s + ds * fract(ign + float(j) * 0.61803398875);
                float altLight = altitude + sunDir.y * sampleDist;
                float hLight = (altLight - env.baseAlt) / env.layerThickness;
                if (hLight < 0.0 || hLight > 1.0) {
                    break;
                }
                vec3 lightPos = worldPos + sunDir * sampleDist;
                float lightDensity =
                    cloudDensityFromWeather(lightPos, hLight, weather, coverage, t + sampleDist, 2.0, env);
                if (lightDensity > 0.0) {
                    opticalDepth += lightDensity * ds;
                    if (opticalDepth * sigmaPerDensity > 12.0) {
                        break;  // deep shadow: further samples barely change lightT
                    }
                }
                s += ds;
                ds *= LIGHT_STEP_GROWTH;
            }
            float tau = opticalDepth * sigmaPerDensity;

            // Physically attenuated sun colour at this cloud altitude: reddens
            // toward sunset and darkens when the atmosphere is thick.
            vec3 sunTrans = sunTransmittanceAtRel(uAtmoLut, rel, camAlt, sunDir);
            vec3 sunRadiance = sunTrans * ATMO_SUN_ILLUMINANCE;

            // Dual-lobe Henyey-Greenstein phase + silver forward lobe; the sun
            // shadow is relaxed by multi-scattering octaves (each octave sees
            // a shallower extinction depth) so thick cores stay luminous.
            float cosTheta = dot(rd, sunDir);
            float phase = cloudPhase(cosTheta, env.silver);
            float lightTransmittance = 0.56 * exp(-tau) + 0.26 * exp(-tau * 0.42) + 0.13 * exp(-tau * 0.18) +
                                       0.05 * exp(-tau * 0.055);
            float powder = 1.0 - exp(-density * 5.0);
            float directWeight = mix(1.0, powder, 0.35);
            vec3 direct = sunRadiance * phase * lightTransmittance * directWeight;

            // Hemispheric ambient: physically coloured cool sky light from
            // above + ground bounce from below, with a raised base floor so
            // cloud undersides stay airy instead of collapsing to black.
            float hc = clamp(h, 0.0, 1.0);
            float ambientOcc = mix(0.56, 1.0, smoothstep(0.0, 0.55, hc));
            float hemiMix = smoothstep(0.0, 0.70, hc) * 0.88 + 0.12;
            vec3 ambient = mix(ambientGroundCol, ambientSkyCol, hemiMix) * ambientOcc;
            vec3 radiance = 0.98 * (direct + ambient);

            float sigma = density * sigmaPerDensity;
            float stepT = exp(-sigma * dt);
            float scattered = 1.0 - stepT;
            accum += transmittance * scattered * radiance;
            transmittance *= stepT;
            ++usedCloudSamples;
            wasInCloud = true;
            emptyStep = max(70.0, t * 0.002);
        } else {
            // Clear sky between clouds: jump with a geometrically growing stride.
            lastEmptyT = t;
            wasInCloud = false;
            emptyStep = min(emptyStep * 1.5, 12000.0);
        }
        t += dt;
    }
}

// High-altitude cirrus integration: same empty-space skipping model but a
// smaller sample budget and a much lower extinction. No shadow march is needed
// for optically thin ice clouds; sun/ambient/phase lighting still uses the
// physical transmittance LUT at the cirrus altitude.
void integrateHighSegment(vec3 ro, vec3 rd, vec3 sunDir, float camAlt, float tStart, float tEnd, int steps,
                          CloudEnv env, vec3 ambientSkyCol, vec3 ambientGroundCol,
                          inout vec3 accum, inout vec3 transmittance, inout float cloudHitT) {
    float camAltBase = ro.y;
    float ign = fract(ignNoise(gl_FragCoord.xy) + env.frameIndex * 0.61803398875 + 0.37);
    float intervalLength = max(tEnd - tStart, 1.0);
    float t = tStart + min(180.0, intervalLength * 0.02) * ign;
    float emptyStep = max(160.0, max(tStart * 0.04, intervalLength * 0.001));
    float lastEmptyT = tStart;
    float sigmaPerDensity = HIGH_EXTINCTION * env.densityScale;
    bool wasInCloud = false;
    bool didBacktrack = false;
    int sampleBudget = clamp(steps + steps / 2, 16, 80);
    int usedCloudSamples = 0;
    float cosTheta = dot(rd, sunDir);

    for (int i = 0; i < 192; ++i) {
        if (t >= tEnd || usedCloudSamples >= sampleBudget ||
            dot(transmittance, vec3(1.0 / 3.0)) < 10.0e-3) {
            break;
        }
        vec3 rel = rd * t;
        vec3 worldPos = ro + rel;
        float altitude = camAltBase + rel.y + dot(rel.xz, rel.xz) / (2.0 * PLANET_RADIUS);
        float density = highCloudDensity(worldPos, altitude, t, 0.0, env);
        bool inCloud = density > 0.0015;

        if (inCloud && !wasInCloud && !didBacktrack && i > 0) {
            t = lastEmptyT;
            emptyStep = 90.0;
            didBacktrack = true;
            wasInCloud = false;
            continue;
        }

        float dtCloud = clamp(t * 0.006, 140.0, 1400.0);
        float dt = inCloud ? dtCloud : emptyStep;
        if (t + dt > tEnd) {
            dt = tEnd - t;
        }
        if (dt <= 0.0) {
            break;
        }

        if (inCloud) {
            if (cloudHitT < 0.0) {
                cloudHitT = t;
            }
            vec3 sunTrans = sunTransmittanceAtRel(uAtmoLut, rel, camAlt, sunDir);
            vec3 sunRadiance = sunTrans * ATMO_SUN_ILLUMINANCE;
            float phase = cloudPhase(cosTheta, env.silver * 0.70) +
                          0.10 * env.silver * henyeyGreenstein(cosTheta, 0.96);
            float selfShadow = mix(0.72, 1.0, exp(-density * sigmaPerDensity * 900.0));
            vec3 ambient = mix(ambientGroundCol, ambientSkyCol, 0.72) * 0.55;
            vec3 radiance = 0.92 * (sunRadiance * phase * selfShadow + ambient);

            float sigma = density * sigmaPerDensity;
            float stepT = exp(-sigma * dt);
            accum += transmittance * (1.0 - stepT) * radiance;
            transmittance *= stepT;
            ++usedCloudSamples;
            wasInCloud = true;
            emptyStep = max(90.0, t * 0.002);
        } else {
            lastEmptyT = t;
            wasInCloud = false;
            emptyStep = min(emptyStep * 1.5, 12000.0);
        }
        t += dt;
    }
}

// Generic curved-planet altitude-shell intersection. Returns up to two
// [start, end] ray intervals between baseAlt and topAlt, clipped to the planet
// surface and to maxDist. Used for both the convective deck and the high
// cirrus layer so both share identical world-space/curvature handling.
int computeShellIntervals(float camAlt, float rdY, float baseAlt, float topAlt, float maxDist,
                          out vec2 intervals[2]) {
    intervals[0] = vec2(0.0, -1.0);
    intervals[1] = vec2(0.0, -1.0);
    float a = max(max(1.0 - rdY * rdY, 0.0) / (2.0 * PLANET_RADIUS), 1.0e-9);
    float b = rdY;

    float cTop = camAlt - topAlt;
    float discTop = b * b - 4.0 * a * cTop;
    if (discTop < 0.0) {
        return 0;
    }
    float sTop = sqrt(discTop);
    float qTop = -0.5 * (b + (b >= 0.0 ? sTop : -sTop));
    float raT = qTop / a;
    float rbT = (abs(qTop) > 1.0e-18) ? cTop / qTop : 1.0e9;
    float tTopStart = max(min(raT, rbT), 0.0);
    float tTopEnd = min(max(raT, rbT), maxDist);
    if (!(tTopEnd > tTopStart)) {
        return 0;
    }

    float segA0 = 0.0;
    float segA1 = -1.0;
    float segB0 = 0.0;
    float segB1 = -1.0;
    float cBase = camAlt - baseAlt;
    float discBase = b * b - 4.0 * a * cBase;
    if (discBase < 0.0) {
        if (cBase > 0.0) {
            segA0 = 0.0;
            segA1 = maxDist;
        }
    } else {
        float sBase = sqrt(discBase);
        float qBase = -0.5 * (b + (b >= 0.0 ? sBase : -sBase));
        float raB = qBase / a;
        float rbB = (abs(qBase) > 1.0e-18) ? cBase / qBase : 1.0e9;
        float q0 = min(raB, rbB);
        float q1 = max(raB, rbB);
        if (cBase > 0.0) {
            segA0 = 0.0;
            segA1 = q0;
            segB0 = q1;
            segB1 = maxDist;
        } else {
            segA0 = q1;
            segA1 = maxDist;
        }
    }

    float tGround = maxDist;
    float discG = b * b - 4.0 * a * camAlt;
    if (b < 0.0 && discG >= 0.0) {
        float sG = sqrt(discG);
        float qG = -0.5 * (b - sG);
        float ra = qG / a;
        float rb = (abs(qG) > 1.0e-18) ? camAlt / qG : 1.0e9;
        tGround = min(ra, rb);
    }

    float clipEnd = min(tTopEnd, tGround);
    segA0 = max(segA0, tTopStart);
    segA1 = min(segA1, clipEnd);
    segB0 = max(segB0, tTopStart);
    segB1 = min(segB1, clipEnd);
    int count = 0;
    if (segA1 > segA0 + 0.5) {
        intervals[count++] = vec2(segA0, segA1);
    }
    if (segB1 > segB0 + 0.5 && count < 2) {
        intervals[count++] = vec2(segB0, segB1);
    }
    return count;
}

void main() {
    CloudEnv env = makeCloudEnv();
    vec3 ro = scene.cameraPosition.xyz;
    float camAlt = max(ro.y, 0.0);
    vec4 world = scene.inverseViewProj * vec4(vNdc, 1.0, 1.0);
    vec3 rd = normalize(world.xyz / world.w - ro);
    vec3 sunDir = normalize(scene.lightPosition.xyz - ro);
    // Ray derivatives for the analytic ground checkerboard footprint.
    vec3 rdDx = dFdx(rd);
    vec3 rdDy = dFdy(rd);

    // ---- Physical sky lighting from the dynamic Sky-View LUT --------------
    vec4 skySample = sampleSkyViewLut(rd);
    vec3 skyRadiance = skySample.rgb * ATMO_SUN_ILLUMINANCE;
    vec3 skyAvgRadiance = skyHemisphereRadiance();

    // Per-pixel sun disk with physical transmittance (no disk in the LUT).
    vec3 sunTransCam = sunTransmittanceAtRel(uAtmoLut, vec3(0.0), camAlt, sunDir);
    float sunCos = dot(rd, sunDir);
    const float SUN_ANGULAR_RADIUS = 0.00465;
    float sunEdge = smoothstep(cos(SUN_ANGULAR_RADIUS * 1.12), cos(SUN_ANGULAR_RADIUS * 0.86), sunCos);
    // Disk radiance scaled for ACES headroom so the sunset disk stays tinted.
    vec3 sunDisk = sunTransCam * (48.0 * sunEdge);

    // Ambient colours derived from the physical sky dome and ground albedo.
    vec3 ambientSkyCol = skyAvgRadiance * 0.36;
    vec3 sunTransGround = sunTransmittanceAtRel(uAtmoLut, vec3(0.0, -camAlt, 0.0), camAlt, sunDir);
    vec3 groundAlbedoAvg = vec3(0.15);
    vec3 ambientGroundCol = groundAlbedoAvg *
        (sunTransGround * ATMO_SUN_ILLUMINANCE * max(sunDir.y, 0.0) / PI + skyAvgRadiance * 0.55) * 0.42;

    // ---- Background: physical sky or checkerboard planet ground -----------
    float groundHitT = 0.0;
    bool hitsGround = intersectGround(rd, camAlt, groundHitT);
    vec3 background = skyRadiance;
    float depthKey = 1.0;
    if (hitsGround) {
        // Physical LUT aerial perspective: the Sky-View LUT supplies the
        // in-scattered atmosphere along the ground ray and its transmittance
        // attenuates the locally shaded checkerboard surface.
        vec3 localGround = shadeGround(rd, ro, sunDir, camAlt, env, skyAvgRadiance, groundHitT, rdDx, rdDy);
        background = skyRadiance + skySample.a * localGround;
        // Negative alpha marks opaque ground for the composite pass.
        depthKey = -clamp(groundHitT / CLOUD_DISTANCE_KEY, 0.001, 0.995);
    }

    // ---- Cloud shell intervals (low convective deck + high cirrus) ---------
    int primarySteps = clamp(int(scene.cloudQuality.x + 0.5), 8, 192);
    int lightSteps = clamp(int(scene.cloudQuality.y + 0.5), 1, MATERIAL_MAX_LIGHT_STEPS);

    // Dynamic horizon-aware march range. A fixed 420 km cap cut off horizon
    // rays; 1.5x the horizon distance plus a margin keeps the full curved deck
    // and cirrus layer inside the ray intervals from any altitude.
    float horizonAltitude = max(camAlt, max(env.topAlt, HIGH_TOP_ALT));
    float horizonDistance = sqrt(2.0 * PLANET_RADIUS * horizonAltitude) * 1.5 + 80000.0;
    float maxMarch = clamp(horizonDistance, 520000.0, MAX_MARCH_DISTANCE);

    vec2 lowIntervals[2];
    vec2 highIntervals[2];
    int lowCount = computeShellIntervals(camAlt, rd.y, env.baseAlt, env.topAlt, maxMarch, lowIntervals);
    int highCount = computeShellIntervals(camAlt, rd.y, HIGH_BASE_ALT, HIGH_TOP_ALT, maxMarch, highIntervals);

    float intervalStart[4];
    float intervalEnd[4];
    int intervalLayer[4];
    int intervalCount = 0;
    for (int i = 0; i < lowCount; ++i) {
        intervalStart[intervalCount] = lowIntervals[i].x;
        intervalEnd[intervalCount] = lowIntervals[i].y;
        intervalLayer[intervalCount] = 0;
        ++intervalCount;
    }
    for (int i = 0; i < highCount; ++i) {
        intervalStart[intervalCount] = highIntervals[i].x;
        intervalEnd[intervalCount] = highIntervals[i].y;
        intervalLayer[intervalCount] = 1;
        ++intervalCount;
    }
    // Sort intervals by entry distance so high cirrus and the low convective
    // deck composite in physical front-to-back order from any camera altitude.
    for (int i = 1; i < intervalCount; ++i) {
        float keyStart = intervalStart[i];
        float keyEnd = intervalEnd[i];
        int keyLayer = intervalLayer[i];
        int j = i - 1;
        while (j >= 0 && intervalStart[j] > keyStart) {
            intervalStart[j + 1] = intervalStart[j];
            intervalEnd[j + 1] = intervalEnd[j];
            intervalLayer[j + 1] = intervalLayer[j];
            --j;
        }
        intervalStart[j + 1] = keyStart;
        intervalEnd[j + 1] = keyEnd;
        intervalLayer[j + 1] = keyLayer;
    }

    vec3 accum = vec3(0.0);
    vec3 transmittance = vec3(1.0);
    float cloudHitT = -1.0;
    if (env.densityScale > 0.0) {
        for (int i = 0; i < intervalCount; ++i) {
            if (dot(transmittance, vec3(1.0 / 3.0)) < 0.01) {
                break;
            }
            if (intervalLayer[i] == 0) {
                integrateSegment(ro, rd, sunDir, camAlt, intervalStart[i], intervalEnd[i], primarySteps, lightSteps,
                                 env, ambientSkyCol, ambientGroundCol, accum, transmittance, cloudHitT);
            } else {
                integrateHighSegment(ro, rd, sunDir, camAlt, intervalStart[i], intervalEnd[i], primarySteps,
                                     env, ambientSkyCol, ambientGroundCol, accum, transmittance, cloudHitT);
            }
        }
    }
    // Compose clouds with physical LUT aerial perspective. Clear pixels use
    // the Sky-View LUT directly (sky) or the LUT-attenuated checkerboard
    // ground. Cloud pixels attenuate the local cloud in-scatter by the view
    // transmittance to the first cloud hit and add the Sky-View prefix
    // in-scatter where the cloud occludes the background; the residual
    // background stays attenuated by cloud transmittance.
    vec3 color;
    if (cloudHitT >= 0.0) {
        vec3 viewT = viewTransmittanceToDistance(rd, camAlt, cloudHitT);
        float viewMeanT = clamp(dot(viewT, vec3(1.0 / 3.0)), 0.0, 1.0);
        float totalMeanT = clamp(skySample.a, 0.0, 1.0);
        float prefixFraction = clamp((1.0 - viewMeanT) / max(1.0 - totalMeanT, 0.06), 0.0, 1.0);
        float cloudOpacity = 1.0 - clamp(dot(transmittance, vec3(1.0 / 3.0)), 0.0, 1.0);
        vec3 foregroundAP = skyRadiance * prefixFraction * cloudOpacity;
        vec3 sceneBehind = hitsGround ? background : (background + sunDisk);
        color = accum * viewT + foregroundAP + transmittance * sceneBehind;
        // Cap below 1.0 so far cloud hits (>400 km) stay distinct from open sky
        // (1.0) in the temporal history and composite depth checks.
        depthKey = clamp(cloudHitT / CLOUD_DISTANCE_KEY, 0.001, 0.995);
    } else if (hitsGround) {
        color = background;
    } else {
        color = background + sunDisk;
    }

    // v2 outputs linear scene-referred HDR radiance + distance key. Exposure
    // and ACES tone mapping are applied after temporal accumulation/composite.
    outColor = vec4(color, depthKey);
}
