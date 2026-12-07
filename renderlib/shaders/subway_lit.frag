#version 410 core

layout(location = 0) out vec4 out_Color;

layout(std140) uniform FrameUBO {
    mat4 uView;
    mat4 uProj;
    vec4 uEyePosWorld;
    vec4 uViewport;
    float uTime;
    vec3 _pad0;
};

struct SceneLight {
    vec4 posRange;    // xyz = world pos, w = cutoff distance
    vec4 dirType;     // xyz = normalized forward direction, w = type (0=Point, 1=Spot, 2=Directional)
    vec4 colorEnergy; // rgb = linear color, w = energy
    vec4 spotParams;  // x = cos(outer), y = cos(inner), z = softRadius, w = reserved
};

layout(std140) uniform LightUBO {
    vec4 uAmbientColor;   // rgb = world ambient color, w = ambient strength
    vec4 uLightingConfig; // x = spotScale, y = pointScale, z = sunScale, w = minInkAmbient
    int uLightCount;
    int _padL0;
    int _padL1;
    int _padL2;
    SceneLight uLights[32];
};

uniform sampler2D uAlbedoTex;
uniform sampler2D uPaintAtlas;

uniform vec2 uAlbedoUVScale;
uniform vec4 uAtlasRect;
uniform vec3 uBaseDiffuse;
uniform vec3 uSpecularColor;
uniform float uShininess;
uniform float uMaterialAlpha;
uniform float uInvertSweep;
uniform int uPaintable;
uniform int uOpaquePass;

in vec3 vWorldPos;
in vec3 vWorldNormal;
in vec2 vUV;

vec3 acesFilmicToneMap(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

void main() {
    vec4 texAlbedo = texture(uAlbedoTex, vUV * uAlbedoUVScale);
    float finalAlpha = texAlbedo.a * uMaterialAlpha;

    if (uOpaquePass == 1 && finalAlpha < 0.5) {
        discard;
    }
    if (uOpaquePass == 0 && finalAlpha < 0.01) {
        discard;
    }

    vec3 baseColor = texAlbedo.rgb * uBaseDiffuse;
    bool isPaintedInk = false;

    if (uPaintable == 1) {
        vec2 paintUV = uAtlasRect.xy + clamp(vUV, 0.0, 1.0) * uAtlasRect.zw;
        vec4 paint = texture(uPaintAtlas, paintUV);
        if (paint.a > 0.1) {
            vec3 inkRgb = paint.rgb;
            if (uInvertSweep > 0.0) {
                float topFrac = (uViewport.y - gl_FragCoord.y) / max(1.0, uViewport.y);
                if (topFrac <= uInvertSweep) {
                    inkRgb = (paint.a > 0.75) ? vec3(0.03, 0.03, 0.04) : vec3(1.0);
                }
            }
            baseColor = pow(inkRgb, vec3(2.2));
            isPaintedInk = true;
        }
    }

    vec3 n = normalize(vWorldNormal);
    if (!gl_FrontFacing) {
        n = -n;
    }
    vec3 v = normalize(uEyePosWorld.xyz - vWorldPos);

    vec3 lit = (uAmbientColor.rgb * uAmbientColor.w) * baseColor;
    int lightCount = clamp(uLightCount, 0, 32);
    float specExp = max(4.0, uShininess * 0.25);
    float specWeight = (isPaintedInk || uShininess <= 2.0)
        ? 0.0
        : (0.04 * smoothstep(2.0, 220.0, uShininess));
    const float kInvFourPi = 0.07957747;
    const float kInvPi = 0.31830989;

    for (int i = 0; i < lightCount; ++i) {
        int lightType = int(uLights[i].dirType.w + 0.5);
        vec3 l;
        float atten = 0.0;

        if (lightType == 2) {
            // Directional Sun light: irradiance in linear units, no distance decay.
            l = normalize(-uLights[i].dirType.xyz);
            atten = uLights[i].colorEnergy.w * uLightingConfig.z;
        } else {
            // Physical Blender point/spot inverse-square falloff with smooth range cutoff.
            vec3 toLight = uLights[i].posRange.xyz - vWorldPos;
            float dist = length(toLight);
            l = (dist > 0.0001) ? (toLight / dist) : vec3(0.0, 1.0, 0.0);

            float radius = max(0.10, uLights[i].spotParams.z);
            float range = max(1.0, uLights[i].posRange.w);
            float distRatio = clamp(dist / range, 0.0, 1.0);
            float rangeFade = clamp(1.0 - pow(distRatio, 4.0), 0.0, 1.0);
            float typeScale = (lightType == 1) ? uLightingConfig.x : uLightingConfig.y;
            atten = (uLights[i].colorEnergy.w * kInvFourPi / (dist * dist + radius * radius))
                  * (rangeFade * rangeFade) * typeScale;

            if (lightType == 1) {
                vec3 spotDir = normalize(uLights[i].dirType.xyz);
                float cosTheta = dot(-l, spotDir);
                float cosOuter = uLights[i].spotParams.x;
                float cosInner = uLights[i].spotParams.y;
                atten *= smoothstep(cosOuter, cosInner, cosTheta);
            }
        }

        if (atten <= 0.0001) {
            continue;
        }

        float nDotL = max(dot(n, l), 0.0);
        if (nDotL <= 0.0) {
            continue;
        }

        vec3 h = normalize(l + v);
        float spec = (specWeight > 0.0) ? pow(max(dot(n, h), 0.0), specExp) * specWeight : 0.0;
        vec3 radiance = uLights[i].colorEnergy.rgb * atten;
        lit += ((baseColor * kInvPi) * nDotL + uSpecularColor * spec) * radiance;
    }

    if (isPaintedInk) {
        // Keep team ink legible even inside unlit subway alcoves.
        lit = max(lit, baseColor * max(0.05, uLightingConfig.w));
    }

    float luma = dot(lit, vec3(0.2126, 0.7152, 0.0722));
    float peak = max(lit.r, max(lit.g, lit.b));
    lit = mix(lit, vec3(luma), smoothstep(0.50, 2.4, peak) * 0.60);
    vec3 mapped = acesFilmicToneMap(lit);
    vec3 srgb = pow(mapped, vec3(1.0 / 2.2));

    out_Color = vec4(srgb, finalAlpha);
}
