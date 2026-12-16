#version 410 core

// Pass 3 (Basic Blinn-Phong + PaintAtlas) Vertex Shader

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
uniform mat4 uNormalMat;

// Matches depth_prepass.vert so GL_LEQUAL passes cleanly with zero Z-fighting.
invariant gl_Position;

out vec3 vWorldPos;
out vec3 vWorldNormal;
out vec2 vUV;

void main() {
    vec4 worldPos = uModel * vec4(in_Position, 1.0);
    vWorldPos = worldPos.xyz;
    vWorldNormal = mat3(uNormalMat) * in_Normal;
    vUV = in_UV;
    gl_Position = uProj * uView * worldPos;
}
