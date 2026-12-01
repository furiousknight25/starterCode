#version 410 core

layout(location = 0) out vec4 out_Mask;

uniform sampler2D uAlbedoTex;
uniform sampler2D uPaintAtlas;
uniform vec2 uAlbedoUVScale;
uniform vec4 uAtlasRect;
uniform float uMaterialAlpha;
uniform int uPaintable;

in vec2 vUV;

void main() {
    float alpha = texture(uAlbedoTex, vUV * uAlbedoUVScale).a * uMaterialAlpha;
    if (alpha < 0.5) {
        discard;
    }
    if (uPaintable == 0) {
        out_Mask = vec4(0.5, 0.5, 0.5, 1.0);
        return;
    }

    vec2 paintUV = uAtlasRect.xy + clamp(vUV, 0.0, 1.0) * uAtlasRect.zw;
    float owner = texture(uPaintAtlas, paintUV).a;
    if (owner > 0.75) {
        out_Mask = vec4(1.0, 1.0, 1.0, 1.0);
    } else if (owner > 0.25) {
        out_Mask = vec4(0.0, 0.0, 0.0, 1.0);
    } else {
        out_Mask = vec4(0.5, 0.5, 0.5, 1.0);
    }
}
