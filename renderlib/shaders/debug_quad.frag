#version 410 core

layout(location = 0) out vec4 out_Color;

uniform sampler2D uSourceTex;
uniform int uIsDepth;
uniform int uIsOrtho;

in vec2 vUV;

void main() {
    vec4 c = texture(uSourceTex, vUV);
    if (uIsDepth == 1) {
        float nearP = 0.05;
        float farP = (uIsOrtho == 1) ? 80.0 : 120.0;
        float linearD = 0.0;
        if (uIsOrtho == 1) {
            linearD = nearP + c.r * (farP - nearP);
        } else {
            float z = c.r * 2.0 - 1.0;
            linearD = (2.0 * nearP * farP) / (farP + nearP - z * (farP - nearP));
        }
        float vis = clamp(linearD / 35.0, 0.0, 1.0);
        out_Color = vec4(vec3(vis), 1.0);
        return;
    }
    out_Color = vec4(c.rgb, 1.0);
}
