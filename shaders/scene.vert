#version 460

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor;
layout(location = 3) in vec2 inUV;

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
} scene;

layout(location = 0) out vec3 vWorldPosition;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec2 vUV;
layout(location = 3) out vec3 vColor;

void main() {
    vec4 worldPosition = pc.model * vec4(inPosition, 1.0);
    gl_Position = scene.viewProj * worldPosition;
    vWorldPosition = worldPosition.xyz;
    vNormal = mat3(pc.model) * inNormal;
    vUV = inUV;
    vColor = inColor;
}
