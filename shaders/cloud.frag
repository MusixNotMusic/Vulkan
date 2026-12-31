#version 460

// PBR-style volumetric rendering of the WDAS Cloud data set.
//
// Density comes from a 3D R8 texture created from the eighth-resolution OpenVDB
// cloud grid (250 x 170 x 307 voxels). Values are gamma-encoded (sqrt) in the
// texture, so the shader squares them. The model sits in a world-space box:
//   x: -4000 .. 4000 m, y: 700 .. 6140 m, z: -4912 .. 4912 m
// (32 m per voxel, axes: model x = width, y = up, z = depth).
//
// Rendering: ray-marched single scattering with Beer-Lambert extinction,
// dual-lobe Henyey-Greenstein phase function, a short secondary march toward
// the sun for volumetric self-shadowing, and a 4-octave multiple-scattering
// approximation. The backdrop is a procedural azure clear sky.
//
// Variant-0 field reuse (scene uniforms -> AppApi.h CloudSettings):
//   cloudShape.x  in-scattering coefficient multiplier sigma_s scale
//   cloudShape.y  density multiplier
//   cloudShape.z  internal Emission intensity (0..4)
//   cloudShape.w  internal Emission palette (0 amber, 1 cyan, 2 violet)
//   cloudLook.x   out-scattering / extinction multiplier sigma_t scale
//   cloudLook.w   forward silver-lining weight
//   cloudQuality.x/y  primary / sun-shadow steps
// The emission core is a localized volumetric source inside the cloud body;
// its light also scatters through the surrounding cloud (internal lighting).

layout(location = 0) in vec2 vNdc;

layout(set = 1, binding = 0) uniform sampler3D uVolume;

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
} scene;

layout(location = 0) out vec4 outColor;

const float PI = 3.14159265359;
const vec3 VOLUME_MIN = vec3(-4000.0, 700.0, -4912.0);
const vec3 VOLUME_SIZE = vec3(8000.0, 5440.0, 9824.0);

// Tight ellipsoid enclosing every non-empty voxel of the WDAS grid (padded
// 1.2% for trilinear filtering, fitted offline over the density volume). It
// rejects most sky rays before the ray-march and tightens the marching
// interval for the remaining rays.
const vec3 CULL_CENTER = vec3(-21.46, 2688.59, 101.67);
const vec3 CULL_RADII = vec3(4425.2245, 3470.2363, 5344.7614);

const float EXTINCTION = 0.013;   // extinction per meter at density 1.0
const float LIGHT_STEP = 80.0;    // meters
const float SUN_ENERGY = 12.5;

// Internal emission scene: a glowing plasma / molten heart embedded inside the
// front face of the WDAS cloud body (~600 m below the outer billows).
const vec3 EMIT_CENTER = vec3(-40.0, 2890.0, 280.0);
const float EMIT_RADIUS = 900.0;
const float EMIT_LIGHT_RANGE = 3500.0;
const float EMIT_LIGHT_LUM = 5.5e7;        // internal light luminosity scale
const float EMIT_SELF_RADIANCE = 0.18;     // volumetric emission per meter
const float EMIT_SOFTEN = 520000.0;        // light softening radius^2 (m^2)

float acesToneMap(float x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

vec3 acesToneMap(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

// ---------------------------------------------------------------------------
// Clear-sky backdrop: cobalt zenith fading to a lighter horizon haze, like the
// studio sky in the WDAS Hyperion reference. At low sun the horizon picks up a
// subtle warm glow.
// ---------------------------------------------------------------------------
vec3 clearSkyBackdrop(vec3 dir, vec3 sunDir) {
    vec3 zenith = vec3(0.002, 0.036, 0.116);
    vec3 horizon = vec3(0.058, 0.098, 0.250);
    float t = smoothstep(-0.58, 0.42, dir.y);
    vec3 sky = mix(horizon, zenith, t);
    // Low-sun sunset band near the horizon (only for the dusk preset).
    float lowSun = 1.0 - smoothstep(0.03, 0.28, sunDir.y);
    float band = smoothstep(0.40, -0.12, dir.y);
    sky += vec3(0.22, 0.065, 0.010) * lowSun * band;
    return sky;
}

// ---------------------------------------------------------------------------
// Volume model access.
// ---------------------------------------------------------------------------
float volumeDensityLod(vec3 p, float lod) {
    vec3 uvw = (p - VOLUME_MIN) / VOLUME_SIZE;
    if (any(lessThan(uvw, vec3(0.0))) || any(greaterThan(uvw, vec3(1.0)))) {
        return 0.0;
    }
    float encoded = textureLod(uVolume, uvw, lod).r;
    return encoded * encoded;
}

bool intersectVolume(vec3 ro, vec3 rd, out float t0, out float t1) {
    const vec3 oc = (ro - CULL_CENTER) / CULL_RADII;
    const vec3 d = rd / CULL_RADII;
    const float a = dot(d, d);
    const float b = dot(oc, d);
    const float c = dot(oc, oc) - 1.0;
    const float disc = b * b - a * c;
    if (disc <= 0.0) {
        return false;
    }
    const float sq = sqrt(disc);
    t0 = (-b - sq) / a;
    t1 = (-b + sq) / a;
    return t1 > max(t0, 0.0);
}

// ---------------------------------------------------------------------------
// PBR scattering helpers.
// ---------------------------------------------------------------------------
float henyeyGreenstein(float cosTheta, float g) {
    float g2 = g * g;
    float denominator = max(1.0 + g2 - 2.0 * g * cosTheta, 1.0e-4);
    return (1.0 - g2) / (4.0 * PI * pow(denominator, 1.5));
}

float cloudPhase(float cosTheta, float silver) {
    float base = 0.62 * henyeyGreenstein(cosTheta, 0.55) +
                 0.31 * henyeyGreenstein(cosTheta, -0.20) + 0.07;
    // Narrow forward lobe gives the bright silver lining when looking sunward.
    return base + henyeyGreenstein(cosTheta, 0.92) * 0.30 * silver;
}

// Cheap multiple-scattering approximation: each octave sees a shorter
// extinction depth and a smaller energy share, so crevices and the cloud
// interior keep luminous bluish-gray detail instead of collapsing to black.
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

// ---------------------------------------------------------------------------
// Internal emission source (Emission) + internal lighting of the cloud body.
// ---------------------------------------------------------------------------
vec3 emissionPalette(int mode, float whiteHot) {
    if (mode == 1) {
        // Cyan plasma / blue lightning heart.
        return mix(vec3(0.00, 0.42, 1.00), vec3(0.42, 0.86, 1.00), whiteHot);
    }
    if (mode == 2) {
        // Violet storm / arcane thundercloud.
        return mix(vec3(0.52, 0.06, 1.00), vec3(0.92, 0.42, 1.00), whiteHot);
    }
    // Molten amber / ember heart (default).
    return mix(vec3(1.00, 0.21, 0.02), vec3(1.00, 0.66, 0.20), whiteHot);
}

// Volumetric emission profile: tight white-hot core, softer halo and animated
// plasma/ember tendrils. Returns 0 outside 2.5 core radii (cheap early out).
float emissionShape(vec3 p, float time) {
    vec3 q = (p - EMIT_CENTER) / EMIT_RADIUS;
    float r2 = dot(q, q);
    if (r2 > 6.25) {
        return 0.0;
    }
    float n1 = sin(q.x * 5.3 + time * 1.35 + 1.5 * sin(q.y * 3.7 - time * 0.8));
    float n2 = sin(q.y * 6.1 - time * 1.05 + 1.3 * sin(q.z * 4.4 + time * 0.7));
    float n3 = sin(q.z * 5.7 + time * 1.55 + 1.2 * sin(q.x * 4.1 - time * 0.6));
    float wisps = 0.62 + 0.38 * (0.5 * n1 * n2 + 0.5 * n3);
    float core = exp(-r2 * 6.0);
    float halo = exp(-r2 * 1.25) * 0.38;
    float tendrils = smoothstep(0.18, 0.85, wisps) * exp(-r2 * 1.7) * 0.55;
    return clamp((core + halo + tendrils) * mix(0.65, 1.12, wisps), 0.0, 1.6);
}

// Coarse transmittance from a cloud sample toward the emission core (4 taps at
// mip 2.4); only called inside EMIT_LIGHT_RANGE so the extra cost stays local.
float emissionShadow(vec3 p, vec3 dir, float dist, float densityScale, float outScatter) {
    float tau = 0.0;
    float ds = dist * 0.25;
    for (int k = 0; k < 4; ++k) {
        vec3 q = p + dir * (ds * (float(k) + 0.5));
        tau += volumeDensityLod(q, 2.4) * ds * densityScale * EXTINCTION * outScatter;
    }
    return exp(-tau);
}

void main() {
    vec4 world = scene.inverseViewProj * vec4(vNdc, 1.0, 1.0);
    vec3 rd = normalize(world.xyz / world.w - scene.cameraPosition.xyz);
    vec3 ro = scene.cameraPosition.xyz;
    vec3 sunDir = normalize(scene.lightPosition.xyz - scene.cameraPosition.xyz);

    vec3 background = clearSkyBackdrop(rd, sunDir);
    vec3 color = background;

    float tNear = 0.0;
    float tFar = 0.0;
    if (intersectVolume(ro, rd, tNear, tFar)) {
        tNear = max(tNear, 0.0);

        float densityScale = scene.cloudShape.y;
        // Decoupled radiative coefficients: sigma_s scaled by inScatter,
        // sigma_t (absorption + scattering extinction) scaled by outScatter.
        float inScatter = clamp(scene.cloudShape.x, 0.0, 3.0);
        float outScatter = clamp(scene.cloudLook.x, 0.05, 4.0);

        // Adaptive primary sampling: thin/low-extinction media need fewer
        // samples because optical transmittance decays slowly; high density
        // keeps the full nominal step count (keeps low-density Emission views
        // at interactive frame rates without changing the look).
        float opticalLoad = densityScale * clamp(outScatter, 0.10, 2.0);
        float stepFactor = mix(0.40, 1.0, smoothstep(0.15, 0.85, opticalLoad));
        int steps = int(clamp(floor(scene.cloudQuality.x * stepFactor), 80.0, 512.0));
        int lightSteps = int(clamp(scene.cloudQuality.y, 1.0, 32.0));
        float dt = (tFar - tNear) / float(steps);
        // Start every ray at the center of its first step (stationary screen-
        // space sampling; no per-pixel dither boil while orbiting).
        float t = tNear + dt * 0.5;

        float emissionIntensity = max(scene.cloudShape.z, 0.0);
        int emissionMode = int(clamp(scene.cloudShape.w + 0.5, 0.0, 2.0));
        float albedo = clamp(0.98 * inScatter / outScatter, 0.0, 3.0);
        float silver = scene.cloudLook.w;
        float time = scene.skyParams.x;
        float emissionPulse = 0.86 + 0.14 * sin(time * 2.1 + sin(time * 0.73) * 1.6);
        if (emissionMode == 2) {
            // Occasional violet-storm flicker.
            emissionPulse *= 0.84 + 0.16 * sin(time * 7.3 + sin(time * 2.9) * 1.8);
        }
        float emitI = emissionIntensity * emissionPulse;
        vec3 emitColor = emissionPalette(emissionMode, 0.08);
        vec3 emitHot = emissionPalette(emissionMode, 0.32);

        vec3 sunColor = sunTint(sunDir) * scene.lightColor.rgb * scene.lightPosition.w * SUN_ENERGY;
        // Sky light: soft blue-white ambient, slightly occluded near the cloud
        // base (the lower boundary sees less of the open sky dome).
        vec3 ambientSky = vec3(0.034, 0.054, 0.094);
        float cosTheta = dot(rd, sunDir);
        float phase = cloudPhase(cosTheta, silver);

        vec3 accumulated = vec3(0.0);
        float transmittance = 1.0;

        for (int i = 0; i < 512; ++i) {
            if (i >= steps || transmittance < 0.012) {
                break;
            }

            vec3 p = ro + rd * t;
            // Mip 0 keeps the full eighth-resolution detail on the primary ray.
            float density = volumeDensityLod(p, 0.0);

            // Volumetric Emission: direct radiance from the internal heart,
            // attenuated by the current camera-path transmittance. The heart
            // sits at the density-weighted centre of the cloud, so at high
            // density its light is trapped inside the cloud body; lowering
            // density lets the emission scatter out through the cloud shell.
            if (emitI > 0.001) {
                float es = emissionShape(p, time);
                if (es > 0.001) {
                    accumulated += transmittance * emitHot * (emitI * es * EMIT_SELF_RADIANCE * dt);
                }
            }

            if (density > 0.002) {
                // Secondary march toward the sun for volumetric self-shadowing.
                // Coarser mip levels prefilter the thin high-density shell so
                // shadows integrate smoothly instead of aliasing into speckles.
                float lightOpticalDepth = 0.0;
                for (int j = 0; j < 32; ++j) {
                    if (j >= lightSteps) {
                        break;
                    }
                    vec3 lightPos = p + sunDir * (LIGHT_STEP * (float(j) + 0.35));
                    float lightDensity = volumeDensityLod(lightPos, 1.5);
                    if (lightDensity <= 0.0) {
                        // Left the cloud box; further samples contribute nothing.
                        break;
                    }
                    lightOpticalDepth += lightDensity * LIGHT_STEP * densityScale * EXTINCTION * outScatter;
                }

                float lightTransmittance = multiScatterTransmittance(lightOpticalDepth) *
                                           smoothstep(-0.04, 0.04, sunDir.y);
                float powder = 1.0 - exp(-density * 3.2);
                float directWeight = mix(1.0, powder, 0.25);

                // Ambient sky light fades slightly toward the cloud base.
                float heightFraction = clamp((p.y - VOLUME_MIN.y) / VOLUME_SIZE.y, 0.0, 1.0);
                float ambientOcclusion = mix(0.55, 1.0, smoothstep(0.0, 0.45, heightFraction));
                vec3 ambient = ambientSky * ambientOcclusion;

                vec3 direct = sunColor * phase * lightTransmittance * directWeight;

                // Internal emission lighting the surrounding cloud medium:
                // point-light falloff + HG phase + coarse shadow through cloud.
                vec3 internal = vec3(0.0);
                if (emitI > 0.001) {
                    vec3 toCore = EMIT_CENTER - p;
                    float coreDist2 = dot(toCore, toCore);
                    if (coreDist2 < EMIT_LIGHT_RANGE * EMIT_LIGHT_RANGE) {
                        float coreDist = sqrt(coreDist2);
                        vec3 Lcore = toCore / max(coreDist, 1.0);
                        float coreCos = dot(Lcore, rd);
                        float corePhase = 0.68 * henyeyGreenstein(coreCos, 0.28) +
                                          0.32 * henyeyGreenstein(coreCos, -0.18);
                        float coreVis = emissionShadow(p, Lcore, coreDist, densityScale, outScatter);
                        float corePower = EMIT_LIGHT_LUM * emitI / (coreDist2 + EMIT_SOFTEN);
                        internal = emitColor * (corePower * corePhase * coreVis);
                    }
                }
                vec3 radiance = vec3(albedo) * (direct + ambient + internal);

                float sigma = density * densityScale * EXTINCTION * outScatter;
                float stepTransmittance = exp(-sigma * dt);
                float scattered = 1.0 - stepTransmittance;

                accumulated += transmittance * scattered * radiance;
                transmittance *= stepTransmittance;
            }
            t += dt;
        }

        color = accumulated + transmittance * background;
    }

    color *= scene.ambient.w;  // exposure
    color = acesToneMap(color);
    outColor = vec4(color, 1.0);
}
