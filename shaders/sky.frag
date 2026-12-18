#version 460

layout(location = 0) in vec2 vNdc;

layout(set = 1, binding = 0) uniform sampler2D uSky;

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

layout(location = 0) out vec4 outColor;

const float PI = 3.14159265359;

vec3 acesToneMap(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

void main() {
    vec4 world = scene.inverseViewProj * vec4(vNdc, 1.0, 1.0);
    vec3 direction = normalize(world.xyz / world.w - scene.cameraPosition.xyz);

    float longitude = atan(direction.z, direction.x) / (2.0 * PI) + 0.5;
    float latitude = acos(clamp(direction.y, -1.0, 1.0)) / PI;
    vec3 stars = texture(uSky, vec2(longitude, latitude)).rgb;

    vec3 sunDirection = normalize(scene.lightPosition.xyz - scene.cameraPosition.xyz);
    float sunCos = max(dot(direction, sunDirection), 0.0);
    float innerGlow = pow(sunCos, 900.0) * 1.15;
    float midGlow = pow(sunCos, 64.0) * 0.055;
    float outerGlow = pow(sunCos, 8.0) * 0.012;
    vec3 color = (stars * 1.35 + scene.lightColor.rgb * scene.lightPosition.w *
                                       (innerGlow + midGlow + outerGlow)) *
                 scene.skyTint.rgb;

    color *= scene.ambient.w;
    outColor = vec4(acesToneMap(color), 1.0);
}
