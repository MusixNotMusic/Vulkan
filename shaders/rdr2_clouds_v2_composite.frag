#version 460

// Full-resolution composite for the RDR2 clouds v2 pipeline.
//
// Samples the temporally resolved half-resolution target with the same 4x4
// ground-aware Catmull-Rom reconstruction as v1 (cloud/sky never depth-rejected
// because clouds are a soft participating medium), then applies the per-frame
// exposure and ACES tone mapping that moved out of the v2 cloud pass so
// temporal accumulation happens in linear HDR. Debug views (distance key /
// history mask) bypass exposure/tone mapping.

layout(location = 0) in vec2 vNdc;

layout(set = 0, binding = 0) uniform Scene {
    mat4 viewProj;
    mat4 inverseViewProj;
    vec4 cameraPosition;
    vec4 lightPosition;
    vec4 lightColor;
    vec4 ambient;  // w = exposure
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
    mat4 prevViewProj;
    vec4 prevCameraPosition;
    vec4 cloudV2;  // x temporal blend, y history valid, z frame index, w debug view
} scene;

layout(set = 0, binding = 1) uniform sampler2D uCloudResolved;

layout(location = 0) out vec4 outColor;

vec3 acesToneMap(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

// Catmull-Rom cubic weights for the four texels [-1, 0, 1, 2] around a
// fractional coordinate t in [0, 1).
vec4 catmullRomWeights(float t) {
    float t2 = t * t;
    float t3 = t2 * t;
    return vec4(
        -0.5 * t3 + t2 - 0.5 * t,
        1.5 * t3 - 2.5 * t2 + 1.0,
        -1.5 * t3 + 2.0 * t2 + 0.5 * t,
        0.5 * t3 - 0.5 * t2);
}

vec4 sampleCloudLighting(sampler2D halfTex, vec2 uv, ivec2 halfSize) {
    vec2 texelPos = uv * vec2(halfSize) - 0.5;
    ivec2 baseIdx = ivec2(floor(texelPos));
    vec2 f = fract(texelPos);

    vec4 wx = catmullRomWeights(f.x);
    vec4 wy = catmullRomWeights(f.y);

    ivec2 maxTexel = halfSize - 1;
    // Reference pixel: nearest half-res texel centre.
    ivec2 refCoord = clamp(ivec2(floor(uv * vec2(halfSize))), ivec2(0), maxTexel);
    vec4 refSample = texelFetch(halfTex, refCoord, 0);
    float refIsGround = (refSample.a < 0.0) ? 1.0 : 0.0;
    float refDepth = abs(refSample.a);

    vec3 colorSum = vec3(0.0);
    float weightSum = 0.0;
    vec3 fallbackColor = refSample.rgb;
    float fallbackBest = -1.0;

    for (int j = 0; j < 4; ++j) {
        for (int i = 0; i < 4; ++i) {
            ivec2 coord = clamp(baseIdx + ivec2(i - 1, j - 1), ivec2(0), maxTexel);
            vec4 s = texelFetch(halfTex, coord, 0);
            float w = wx[i] * wy[j];
            float isGround = (s.a < 0.0) ? 1.0 : 0.0;
            // Only reject weights across the opaque ground <-> sky/cloud edge;
            // cloud <-> sky and cloud interiors stay pure bicubic.
            if (isGround != refIsGround) {
                float dDiff = abs(abs(s.a) - refDepth);
                w *= exp(-24.0 * dDiff);
            }
            colorSum += s.rgb * w;
            weightSum += w;
            // Bilinear fallback weight for degenerate negative-lobe cancellation.
            float bw = ((i == 1 || i == 2) ? 1.0 : 0.0) * ((j == 1 || j == 2) ? 1.0 : 0.0);
            if (bw > fallbackBest && isGround == refIsGround) {
                fallbackBest = bw;
                fallbackColor = s.rgb;
            }
        }
    }

    vec3 finalRgb = (abs(weightSum) > 1.0e-4) ? (colorSum / weightSum) : fallbackColor;
    // Clamp bicubic overshoot against the local 2x2 range to avoid ringing on
    // high-contrast cloud silhouettes.
    vec3 minRgb = vec3(1.0e9);
    vec3 maxRgb = vec3(-1.0e9);
    for (int j = 1; j < 3; ++j) {
        for (int i = 1; i < 3; ++i) {
            vec4 s = texelFetch(halfTex, clamp(baseIdx + ivec2(i, j), ivec2(0), maxTexel), 0);
            float w = wx[i] * wy[j];
            float isGround = (s.a < 0.0) ? 1.0 : 0.0;
            if (isGround == refIsGround || w > 0.0) {
                minRgb = min(minRgb, s.rgb);
                maxRgb = max(maxRgb, s.rgb);
            }
        }
    }
    finalRgb = clamp(finalRgb, minRgb, maxRgb);
    return vec4(finalRgb, 1.0);
}

void main() {
    vec2 uv = vec2(vNdc.x * 0.5 + 0.5, 0.5 - vNdc.y * 0.5);
    ivec2 halfSize = textureSize(uCloudResolved, 0);
    vec4 sampled = sampleCloudLighting(uCloudResolved, uv, halfSize);
    int debugView = int(scene.cloudV2.w + 0.5);
    vec3 color = sampled.rgb;
    if (debugView == 0) {
        color *= scene.ambient.w;  // exposure
        color = acesToneMap(color);
    }
    outColor = vec4(color, 1.0);
}
