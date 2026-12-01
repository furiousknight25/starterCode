#version 410 core

layout(location = 0) in vec2 in_Pos;
layout(location = 1) in vec2 in_UV;

out vec2 vUV;

void main() {
    vUV = in_UV;
    gl_Position = vec4(in_Pos, 0.0, 1.0);
}
