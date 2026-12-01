#version 410 core

uniform sampler2D uAlbedoTex;
uniform float uMaterialAlpha;

in vec2 vUV;

void main() {
    float alpha = texture(uAlbedoTex, vUV).a * uMaterialAlpha;
    if (alpha < 0.5) {
        discard;
    }
}
