#version 410 core

layout(location = 0) out vec4 out_PaintColor;

layout(std140) uniform FrameUBO {
    mat4 uView;
    mat4 uProj;
    vec4 uEyePosWorld;
    vec4 uViewport;
    float uTime;
    vec3 _pad0;
};

layout(std140) uniform SplatBatchUBO {
    int uSplatCount;
    int _padA;
    int _padB;
    int _padC;
    vec4 uSplats[64]; // xy = screenPx (top-left), z = radiusPx, w = owner (>0 White, <0 Black)
};

uniform sampler2D uSceneDepthTex;
uniform sampler2D uSeedTex;
uniform int uUseSeedTex;

in vec4 vClipPos;

void main() {
    if (vClipPos.w <= 0.0001) {
        discard;
    }
    vec3 ndc = vClipPos.xyz / vClipPos.w;
    if (abs(ndc.x) > 1.0 || abs(ndc.y) > 1.0 || ndc.z < -1.0 || ndc.z > 1.0) {
        discard;
    }

    vec2 screenUV = ndc.xy * 0.5 + 0.5;
    float sceneDepth = texture(uSceneDepthTex, screenUV).r;
    float fragDepth = ndc.z * 0.5 + 0.5;
    if (fragDepth > sceneDepth + 0.003) {
        discard;
    }

    const vec4 kP1Paint = vec4(0.9333333, 0.6, 0.0, 1.0); // #EE9900, owner alpha = 1.0
    const vec4 kP2Paint = vec4(0.0, 0.5764706, 0.5176471, 128.0 / 255.0); // #009384, owner alpha ~0.5

    if (uUseSeedTex == 1) {
        vec4 seed = texture(uSeedTex, vec2(screenUV.x, 1.0 - screenUV.y));
        if (seed.a < 0.5) {
            discard;
        }
        bool isP1White = (seed.r > 0.85 && seed.g > 0.85 && seed.b > 0.85);
        bool isP1Orange = (seed.r > 0.7 && seed.g > 0.35 && seed.b < 0.25);
        if (isP1White || isP1Orange) {
            out_PaintColor = kP1Paint;
            return;
        }
        bool isP2Black = (seed.r < 0.15 && seed.g < 0.15 && seed.b < 0.15);
        bool isP2Teal = (seed.r < 0.25 && seed.g > 0.4 && seed.b > 0.35);
        if (isP2Black || isP2Teal) {
            out_PaintColor = kP2Paint;
            return;
        }
        discard;
    }

    vec2 screenPx = vec2(screenUV.x * uViewport.x, (1.0 - screenUV.y) * uViewport.y);
    bool hit = false;
    bool hitP1 = true;

    int count = clamp(uSplatCount, 0, 64);
    for (int i = 0; i < count; ++i) {
        vec4 s = uSplats[i];
        float d = distance(screenPx, s.xy);
        if (d <= s.z) {
            hit = true;
            hitP1 = (s.w > 0.0);
        }
    }

    if (!hit) {
        discard;
    }

    out_PaintColor = hitP1 ? kP1Paint : kP2Paint;
}
