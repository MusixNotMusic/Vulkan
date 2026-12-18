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

        int steps = int(clamp(scene.cloudQuality.x, 8.0, 512.0));
        int lightSteps = int(clamp(scene.cloudQuality.y, 1.0, 32.0));
        float dt = (tFar - tNear) / float(steps);
        // Start every ray at the center of its first step. A per-pixel dither
        // here makes the grain boil whenever the camera orbits; with 320
        // primary steps the residual banding is negligible and the march is
        // stationary in screen space while rotating.
        float t = tNear + dt * 0.5;

        float densityScale = scene.cloudShape.y;
        float albedo = 0.98;
        float silver = scene.cloudLook.w;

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
                    lightOpticalDepth += lightDensity * LIGHT_STEP * densityScale * EXTINCTION;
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
                vec3 radiance = vec3(albedo) * (direct + ambient);

                float sigma = density * densityScale * EXTINCTION;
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
