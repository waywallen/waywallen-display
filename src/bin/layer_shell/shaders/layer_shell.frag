#version 450

layout(set = 0, binding = 0) uniform sampler2D frame_texture;

layout(push_constant) uniform PushConstants {
    layout(offset = 48) vec4 red;
    vec4 green;
    vec4 blue;
    float enabled;
} colors;

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;

void main() {
    color = texture(frame_texture, uv);
    if (colors.enabled != 0.0) {
        vec3 rgb = vec3(dot(colors.red, color), dot(colors.green, color), dot(colors.blue, color));
        color.rgb = clamp(rgb, 0.0, color.a);
    }
}
