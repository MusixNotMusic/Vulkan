#version 460

// RDR2 clouds v2 temporal resolve pass (half resolution).
//
// Inputs:
//   binding 1: current raw half-res cloud target
//              rgb = linear scene-referred HDR radiance
//              a   = signed distance key (same encoding as v1):
//                    < 0 opaque ground (-clamp(dist / 80 km))
//                    > 0 cloud first-hit distance (clamp(dist / 80 km)) or 1.0
//                        for open sky
//   binding 2: accumulated history target from this frame slot's previous
//              submission (two frames earlier; the engine runs two frames in
//              flight with per-slot raw/history/composite resources)
//
// The history image is reprojected using the previous view-projection stored
// in the scene UBO, rejected on ground/sky or depth discontinuities, clamped
// to the current 3x3 neighbourhood (same-surface texels only) and blended
// with the current sample using CloudSettings::temporalBlend as the new-sample
// weight. The output keeps the current frame's distance key in alpha so the
// full-res composite can still reject ground/sky edges.
//
// Debug modes from CloudSettings::debugView:
//   1 -> history accept mask (red = current only, green = history accepted)
//   2 -> signed distance key visualisation
// The composite pass bypasses exposure/ACES for non-zero debug modes.

layout(location = 0) in vec2 vNdc;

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
    mat4 prevViewProj;
    vec4 prevCameraPosition;
    vec4 cloudV2;  // x temporal blend, y history valid, z frame index, w debug view
} scene;

layout(set = 0, binding = 1) uniform sampler2D uCurrentRaw;
layout(set = 0, binding = 2) uniform sampler2D uHistory;

layout(location = 0) out vec4 outColor;

const float DISTANCE_KEY_SCALE = 400000.0;
const float SKY_KEY = 0.9985;

void main() {
    ivec2 size = textureSize(uCurrentRaw, 0);
    ivec2 pixel = clamp(ivec2(gl_FragCoord.xy), ivec2(0), size - ivec2(1));
    vec4 current = texelFetch(uCurrentRaw, pixel, 0);

    float temporalBlend = clamp(scene.cloudV2.x, 0.01, 1.0);
    bool historyEnabled = scene.cloudV2.y > 0.5 && temporalBlend < 0.999;
    int debugView = int(scene.cloudV2.w + 0.5);

    if (debugView == 2) {
        float key = 0.5 + 0.5 * clamp(current.a, -1.0, 1.0);
        outColor = vec4(vec3(key), current.a);
        return;
    }

    vec3 result = current.rgb;
    float acceptedWeight = 0.0;

    if (historyEnabled) {
        // Reconstruct the current pixel's world-space ray and reproject a
        // representative world point from that ray through the previous
        // view-projection. Open sky uses a very distant point so the
        // reprojection behaves like rotation-only parallax.
        vec4 world = scene.inverseViewProj * vec4(vNdc, 1.0, 1.0);
        vec3 ro = scene.cameraPosition.xyz;
        vec3 rd = normalize(world.xyz / max(world.w, 1.0e-6) - ro);

        bool currentOpenSky = current.a > SKY_KEY;
        float distance = current.a < 0.0 ? -current.a * DISTANCE_KEY_SCALE
                                         : current.a * DISTANCE_KEY_SCALE;
        distance = currentOpenSky ? 1.0e7 : max(distance, 1.0);
        vec3 worldPos = ro + rd * distance;

        vec4 previousClip = scene.prevViewProj * vec4(worldPos, 1.0);
        if (previousClip.w > 1.0e-5) {
            vec3 previousNdc = previousClip.xyz / previousClip.w;
            vec2 previousUv = vec2(previousNdc.x * 0.5 + 0.5, 0.5 - previousNdc.y * 0.5);
            if (all(greaterThanEqual(previousUv, vec2(0.0))) &&
                all(lessThanEqual(previousUv, vec2(1.0)))) {
                vec4 history = textureLod(uHistory, previousUv, 0.0);

                bool groundMismatch = (history.a < 0.0) != (current.a < 0.0);
                bool historyOpenSky = history.a > SKY_KEY;
                float depthDiff = abs(history.a - current.a);

                float depthWeight = 0.0;
                if (!groundMismatch) {
                    // Reject cloud <-> open-sky transitions as well as large
                    // depth-key jumps; small changes blend smoothly.
                    if (currentOpenSky == historyOpenSky) {
                        depthWeight = exp(-depthDiff * 40.0);
                    }
                }

                if (depthWeight > 0.002) {
                    // Clamp history to the current neighbourhood's colour range
                    // (same-surface texels only) to suppress disocclusion and
                    // cloud-evolution ghosting while preserving convergence.
                    vec3 minColor = current.rgb;
                    vec3 maxColor = current.rgb;
                    for (int j = -1; j <= 1; ++j) {
                        for (int i = -1; i <= 1; ++i) {
                            if (i == 0 && j == 0) {
                                continue;
                            }
                            ivec2 coord = clamp(pixel + ivec2(i, j), ivec2(0), size - ivec2(1));
                            vec4 tap = texelFetch(uCurrentRaw, coord, 0);
                            bool sameSurface = ((tap.a < 0.0) == (current.a < 0.0)) &&
                                               abs(tap.a - current.a) < 0.02;
                            if (sameSurface) {
                                minColor = min(minColor, tap.rgb);
                                maxColor = max(maxColor, tap.rgb);
                            }
                        }
                    }
                    vec3 historyClamped = clamp(history.rgb, minColor, maxColor);
                    float effectiveBlend = mix(1.0, temporalBlend, clamp(depthWeight, 0.0, 1.0));
                    result = mix(historyClamped, current.rgb, effectiveBlend);
                    acceptedWeight = clamp(depthWeight, 0.0, 1.0);
                }
            }
        }
    }

    if (debugView == 1) {
        outColor = vec4(vec3(1.0 - acceptedWeight, acceptedWeight, 0.0), current.a);
        return;
    }
    outColor = vec4(result, current.a);
}
