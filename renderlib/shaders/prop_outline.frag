#version 410 core

layout(location = 0) out vec4 out_Color;

uniform sampler2D uSceneColorTex;
uniform sampler2D uPropMaskTex;

in vec2 vUV;

void main() {
    vec4 base = texture(uSceneColorTex, vUV);
    vec4 m0 = texture(uPropMaskTex, vUV);
    vec2 texel = 1.0 / vec2(max(textureSize(uPropMaskTex, 0), ivec2(1)));

    if (m0.r < 0.5) {
        const vec2 kOuterOffsets[12] = vec2[](
            vec2( 1.0,  0.0), vec2(-1.0,  0.0), vec2( 0.0,  1.0), vec2( 0.0, -1.0),
            vec2( 1.0,  1.0), vec2(-1.0,  1.0), vec2( 1.0, -1.0), vec2(-1.0, -1.0),
            vec2( 2.0,  0.0), vec2(-2.0,  0.0), vec2( 0.0,  2.0), vec2( 0.0, -2.0)
        );
        for (int i = 0; i < 12; ++i) {
            if (texture(uPropMaskTex, vUV + kOuterOffsets[i] * texel).r > 0.5) {
                out_Color = vec4(0.0, 0.0, 0.0, base.a);
                return;
            }
        }
        out_Color = base;
        return;
    }

    // Crisp 1px interior seam between distinct stacked foreground props.
    const vec2 kInnerOffsets[4] = vec2[](
        vec2( 1.0,  0.0), vec2(-1.0,  0.0), vec2( 0.0,  1.0), vec2( 0.0, -1.0)
    );
    for (int i = 0; i < 4; ++i) {
        vec4 mN = texture(uPropMaskTex, vUV + kInnerOffsets[i] * texel);
        if (mN.r > 0.5 && abs(mN.g - m0.g) > 0.002) {
            if (m0.b < mN.b - 0.00001 ||
                (abs(m0.b - mN.b) <= 0.00001 && (kInnerOffsets[i].x + kInnerOffsets[i].y) > 0.0)) {
                out_Color = vec4(0.0, 0.0, 0.0, base.a);
                return;
            }
        }
    }

    out_Color = base;
}
