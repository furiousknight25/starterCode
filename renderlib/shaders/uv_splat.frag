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

    if (uUseSeedTex == 1) {
        vec4 seed = texture(uSeedTex, vec2(screenUV.x, 1.0 - screenUV.y));
        if (seed.a < 0.5) {
            discard;
        }
        if (seed.r > 0.85 && seed.g > 0.85 && seed.b > 0.85) {
            out_PaintColor = vec4(1.0, 1.0, 1.0, 1.0);
            return;
        }
        if (seed.r < 0.15 && seed.g < 0.15 && seed.b < 0.15) {
            out_PaintColor = vec4(0.03, 0.03, 0.04, 128.0 / 255.0);
            return;
        }
        discard;
    }

    vec2 screenPx = vec2(screenUV.x * uViewport.x, (1.0 - screenUV.y) * uViewport.y);
    bool hit = false;
    bool hitWhite = true;

    int count = clamp(uSplatCount, 0, 64);
    for (int i = 0; i < count; ++i) {
        vec4 s = uSplats[i];
        float d = distance(screenPx, s.xy);
        if (d <= s.z) {
            hit = true;
            hitWhite = (s.w > 0.0);
        }
    }

    if (!hit) {
        discard;
    }

    if (hitWhite) {
        out_PaintColor = vec4(1.0, 1.0, 1.0, 1.0);
    } else {
        out_PaintColor = vec4(0.03, 0.03, 0.04, 128.0 / 255.0);
    }
}
