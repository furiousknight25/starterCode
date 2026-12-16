#version 410 core

// Pass 2 (UV-Space Splat) Vertex Shader:
// Key Trick: gl_Position maps the mesh's UV coordinates (inside its PaintAtlas tile)
// directly into [-1, 1] FBO clip space, so triangles rasterize into the 2D texture!
// Meanwhile vClipPos keeps the 3D camera clip coordinate so the fragment shader knows
// where each texel appeared on screen.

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
uniform vec4 uAtlasRect; // (offsetX, offsetY, scaleX, scaleY) inside PaintAtlas

out vec4 vClipPos;

void main() {
    vec2 atlasUV = uAtlasRect.xy + clamp(in_UV, 0.0, 1.0) * uAtlasRect.zw;
    vClipPos = uProj * uView * uModel * vec4(in_Position, 1.0);
    gl_Position = vec4(atlasUV * 2.0 - 1.0, 0.0, 1.0);
}
