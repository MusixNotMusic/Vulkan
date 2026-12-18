#version 460

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec4 vColor;

layout(set = 1, binding = 0) uniform sampler2D uAtlas;

layout(location = 0) out vec4 outColor;

void main() {
    float alpha = texture(uAtlas, vUV).a;

    // UI colors are authored in sRGB; the swapchain is sRGB, so linearize.
    vec3 color = pow(vColor.rgb, vec3(2.2));
    outColor = vec4(color, alpha * vColor.a);
}
