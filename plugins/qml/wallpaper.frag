#version 440

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 fragColor;
layout(binding = 1) uniform sampler2D wallpaper;

layout(std140, binding = 0) uniform Params {
    mat4 qt_Matrix;
    vec4 red;
    vec4 green;
    vec4 blue;
    float qt_Opacity;
};

void main() {
    vec4 pixel = texture(wallpaper, uv);
    vec3 rgb = vec3(dot(red, pixel), dot(green, pixel), dot(blue, pixel));
    fragColor = qt_Opacity * vec4(clamp(rgb, 0.0, pixel.a), pixel.a);
}
