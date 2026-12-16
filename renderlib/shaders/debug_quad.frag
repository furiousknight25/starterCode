#version 410 core

// Screen-blit shader used to display any 2D texture (Lit scene, PaintAtlas, or Depth buffer).

layout(location = 0) out vec4 out_Color;

uniform sampler2D uSourceTex;
uniform int uIsDepth;

in vec2 vUV;

void main() {
    vec4 c = texture(uSourceTex, vUV);
    if (uIsDepth == 1) {
        // Convert non-linear perspective depth [0..1] back into readable linear distance.
        float nearP = 0.1;
        float farP = 120.0;
        float z = c.r * 2.0 - 1.0;
        float linearD = (2.0 * nearP * farP) / (farP + nearP - z * (farP - nearP));
        float vis = clamp(linearD / 35.0, 0.0, 1.0);
        out_Color = vec4(vec3(vis), 1.0);
        return;
    }
    out_Color = vec4(c.rgb, 1.0);
}
