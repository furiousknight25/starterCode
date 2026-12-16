#version 410 core

// Pass 1 (Z-Prepass) Fragment Shader:
// No color outputs (glColorMask is FALSE). Only discards transparent alpha cutouts
// so fences/signs don't block depth behind their transparent pixels.

uniform sampler2D uAlbedoTex;
uniform float uMaterialAlpha;

in vec2 vUV;

void main() {
    float alpha = texture(uAlbedoTex, vUV).a * uMaterialAlpha;
    if (alpha < 0.5) {
        discard;
    }
}
