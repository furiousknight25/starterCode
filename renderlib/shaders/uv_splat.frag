#version 410 core

// Pass 2 (UV-Space Splat) Fragment Shader:
// Projects each PaintAtlas UV texel back to screen pixels using vClipPos,
// checks Pass 1's depth buffer to block painting through walls,
// and paints circular splats cleanly into the UV tile texture.

layout(location = 0) out vec4 out_PaintColor;

layout(std140) uniform FrameUBO { //basic uniforms
    mat4 uView;
    mat4 uProj;
    vec4 uEyePosWorld;
    vec4 uViewport;
};

layout(std140) uniform SplatBatchUBO {
    int uSplatCount;
    int _padA;
    int _padB;
    int _padC;
    vec4 uSplats[64]; // xy = screenPx (top-left), z = radiusPx, w = team (>0 P1 Amber, <0 P2 Teal)
};

uniform sampler2D uSceneDepthTex;

in vec4 vClipPos;

void main() {
    // Skip texels behind the camera or outside the current camera frustum.
    if (vClipPos.w <= 0.0001) {
        discard;
    }
    vec3 ndc = vClipPos.xyz / vClipPos.w;
    if (abs(ndc.x) > 1.0 || abs(ndc.y) > 1.0 || ndc.z < -1.0 || ndc.z > 1.0) {
        discard; //check the clip space, is this what scissoring is?
    }

    // Occlusion check: if something closer wrote to uSceneDepthTex in Pass 1, don't paint behind it.
    vec2 screenUV = ndc.xy * 0.5 + 0.5;
    float sceneDepth = texture(uSceneDepthTex, screenUV).r;
    float fragDepth = ndc.z * 0.5 + 0.5;
    if (fragDepth > sceneDepth + 0.003) {
        discard;
    }

    // Convert bottom-up GL UV into top-left window pixel coordinates matching mouse input.
    vec2 screenPx = vec2(screenUV.x * uViewport.x, (1.0 - screenUV.y) * uViewport.y);
    bool hit = false;
    bool hitTeamA = true;

    int count = clamp(uSplatCount, 0, 64);
    for (int i = 0; i < count; ++i) {
        vec4 s = uSplats[i];
        float d = distance(screenPx, s.xy);
        if (d <= s.z) {
            hit = true;
            hitTeamA = (s.w > 0.0);
        }
    }

    if (!hit) {
        discard;
    }

    const vec4 kTeamAPaint = vec4(0.9333333, 0.6, 0.0, 1.0);       // #EE9900
    const vec4 kTeamBPaint = vec4(0.0, 0.5764706, 0.5176471, 1.0); // #009384
    out_PaintColor = hitTeamA ? kTeamAPaint : kTeamBPaint;
}
