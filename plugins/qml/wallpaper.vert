#version 440

layout(location = 0) in vec4 position;
layout(location = 1) in vec2 texCoord;
layout(location = 0) out vec2 uv;

layout(std140, binding = 0) uniform Params {
    mat4 qt_Matrix;
    vec4 red;
    vec4 green;
    vec4 blue;
    float qt_Opacity;
};

void main() {
    gl_Position = qt_Matrix * position;
    uv = texCoord;
}
