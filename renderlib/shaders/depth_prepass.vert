#version 410 core

layout(location = 0) in vec3 in_Position;
layout(location = 1) in vec3 in_Normal;
layout(location = 2) in vec2 in_UV;

layout(std140) uniform FrameUBO {
    mat4 uView;
    mat4 uProj;
    vec4 uEyePosWorld;
    vec4 uViewport;
    float uTime;
    vec3 _pad0;
};

uniform mat4 uModel;
uniform vec2 uAlbedoUVScale;

invariant gl_Position;

out vec2 vUV;

void main() {
    vUV = in_UV * uAlbedoUVScale;
    vec4 worldPos = uModel * vec4(in_Position, 1.0);
    gl_Position = uProj * uView * worldPos;
}
