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

struct PointLight {
    vec4 posRadius;      // xyz = world pos, w = range
    vec4 colorIntensity; // rgb = color, w = intensity
};

layout(std140) uniform LightUBO {
    vec4 uAmbientColor;
    int uLightCount;
    int _padL0;
    int _padL1;
    int _padL2;
    PointLight uLights[8];
};

uniform sampler2D uAlbedoTex;
uniform sampler2D uPaintAtlas;

uniform vec2 uAlbedoUVScale;
uniform vec4 uAtlasRect;
uniform vec3 uBaseDiffuse;
uniform vec3 uSpecularColor;
uniform float uShininess;
uniform float uMaterialAlpha;
uniform float uHurtFlash;
uniform int uPaintable;
uniform int uOpaquePass;

in vec3 vWorldPos;
in vec3 vWorldNormal;
in vec2 vUV;

void main() {
    vec4 texAlbedo = texture(uAlbedoTex, vUV * uAlbedoUVScale);
    float finalAlpha = texAlbedo.a * uMaterialAlpha;

    if (uOpaquePass == 1 && finalAlpha < 0.5) {
        discard;
    }

    vec3 baseColor = texAlbedo.rgb * uBaseDiffuse;
    bool isPaintedInk = false;

    if (uPaintable == 1) {
        vec2 paintUV = uAtlasRect.xy + clamp(vUV, 0.0, 1.0) * uAtlasRect.zw;
        vec4 paint = texture(uPaintAtlas, paintUV);
        if (paint.a > 0.1) {
            baseColor = pow(paint.rgb, vec3(2.2));
            isPaintedInk = true;
        }
    }

    vec3 n = normalize(vWorldNormal);
    if (!gl_FrontFacing) {
        n = -n;
    }
    vec3 v = normalize(uEyePosWorld.xyz - vWorldPos);

    vec3 lit = uAmbientColor.rgb * baseColor;
    int lightCount = clamp(uLightCount, 0, 8);
    float specExp = max(2.0, uShininess);

    for (int i = 0; i < lightCount; ++i) {
        vec3 toLight = uLights[i].posRadius.xyz - vWorldPos;
        float dist = length(toLight);
        vec3 l = (dist > 0.0001) ? (toLight / dist) : vec3(0.0, 1.0, 0.0);
        float radius = max(1.0, uLights[i].posRadius.w);
        float atten = clamp(1.0 - (dist / radius), 0.0, 1.0);
        atten = atten * atten * uLights[i].colorIntensity.w;

        float nDotL = max(0.0, dot(n, l));
        vec3 diffuse = baseColor * uLights[i].colorIntensity.rgb * nDotL;

        vec3 specular = vec3(0.0);
        if (!isPaintedInk && nDotL > 0.0 && any(greaterThan(uSpecularColor, vec3(0.0)))) {
            vec3 h = normalize(l + v);
            float nDotH = max(0.0, dot(n, h));
            specular = uSpecularColor * uLights[i].colorIntensity.rgb * pow(nDotH, specExp) * 0.18;
        }
        lit += (diffuse + specular) * atten;
    }

    // Gentle highlight compression to preserve wall/metal detail, then linear -> sRGB encode.
    lit = lit / (vec3(1.0) + lit * 0.22);
    vec3 srgb = pow(clamp(lit, 0.0, 1.0), vec3(1.0 / 2.2));

    if (uHurtFlash > 0.0) {
        srgb = mix(srgb, vec3(1.0, 0.15, 0.15), clamp(uHurtFlash, 0.0, 1.0));
    }

    out_Color = vec4(srgb, finalAlpha);
}
