#version 460

// Full-resolution composite for the half-resolution RDR2 cloud pass
// (ground-aware Catmull-Rom bicubic upsample, no depth rejection between
// cloud and sky so cloud silhouettes stay smooth instead of 2x2 blocks).
//
// Half-res RGBA16F target layout:
//   rgb = tone-mapped cloud/sky/ground image
//   a   = signed distance key:
//           < 0 : opaque sea-level checkerboard ground (-clamp(dist / 80 km))
//           > 0 : cloud hit distance (clamp(first cloud hit / 80 km)) or 1.0
//                 for open sky.
//
// Upsampling: 4x4 Catmull-Rom bicubic reconstruction, which keeps cloud detail
// crisp without the 2x2 nearest-neighbour blocks a depth-rejecting bilinear
// filter produces. Clouds are a soft participating medium in front of the sky,
// so no depth rejection is applied between cloud and sky - only taps that
// cross the hard opaque-ground <-> sky/cloud boundary are rejected by depth.

layout(location = 0) in vec2 vNdc;

layout(set = 0, binding = 1) uniform sampler2D uCloudHalf;

layout(location = 0) out vec4 outColor;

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
    ivec2 halfSize = textureSize(uCloudHalf, 0);
    outColor = sampleCloudLighting(uCloudHalf, uv, halfSize);
}
