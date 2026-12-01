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
uniform vec4 uAtlasRect;

out vec4 vClipPos;

void main() {
    vec2 localUV = clamp(in_UV, 0.0, 1.0);
    vec2 atlasUV = uAtlasRect.xy + localUV * uAtlasRect.zw;
    vClipPos = uProj * uView * uModel * vec4(in_Position, 1.0);
    gl_Position = vec4(atlasUV * 2.0 - 1.0, 0.0, 1.0);
}
