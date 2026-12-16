#version 410 core

// Pass 3 (Basic Lighting + UV PaintAtlas) Fragment Shader:
// 1. Sample material albedo and alpha cutout.
// 2. Override baseColor wherever ink was stamped into uPaintAtlas.
// 3. Shade using a single world-space point light (Ambient + Diffuse + Blinn-Phong Specular).
// 4. Encode linear color to sRGB display gamma.

layout(location = 0) out vec4 out_Color;

layout(std140) uniform FrameUBO {
    mat4 uView;
    mat4 uProj;
    vec4 uEyePosWorld;
    vec4 uViewport;
    float uTime;
    vec3 _pad0;
};

// Single hardcoded point light uniforms (kept minimal for teaching basic Blinn-Phong).
uniform vec3 uLightPos;
uniform vec3 uLightColor;
uniform vec3 uAmbientColor;

uniform sampler2D uAlbedoTex;
uniform sampler2D uPaintAtlas;

uniform vec2 uAlbedoUVScale;
uniform vec4 uAtlasRect;
uniform vec3 uBaseDiffuse;
uniform vec3 uSpecularColor;
uniform float uShininess;
uniform float uMaterialAlpha;
uniform int uPaintable;

in vec3 vWorldPos;
in vec3 vWorldNormal;
in vec2 vUV;

void main() {
    vec4 texAlbedo = texture(uAlbedoTex, vUV * uAlbedoUVScale);
    float finalAlpha = texAlbedo.a * uMaterialAlpha;
    if (finalAlpha < 0.5) {
        discard;
    }

    vec3 baseColor = texAlbedo.rgb * uBaseDiffuse;

    // Sample this mesh's allocated tile inside the PaintAtlas FBO texture.
    if (uPaintable == 1) {
        vec2 paintUV = uAtlasRect.xy + clamp(vUV, 0.0, 1.0) * uAtlasRect.zw;
        vec4 paint = texture(uPaintAtlas, paintUV);
        if (paint.a > 0.1) {
            // PaintAtlas stores sRGB paint values; convert to linear space before lighting.
            baseColor = pow(paint.rgb, vec3(2.2));
        }
    }

    // Standard Blinn-Phong vectors: Normal (N), Light dir (L), View dir (V), Half vector (H).
    vec3 N = normalize(vWorldNormal);
    if (!gl_FrontFacing) {
        N = -N;
    }
    vec3 toLight = uLightPos - vWorldPos;
    float dist = length(toLight);
    vec3 L = (dist > 0.0001) ? (toLight / dist) : vec3(0.0, 1.0, 0.0);
    vec3 V = normalize(uEyePosWorld.xyz - vWorldPos);
    vec3 H = normalize(L + V);

    // Gentle distance falloff so one light keeps the whole subway station legible.
    float atten = 1.0 / (1.0 + 0.002 * dist * dist);

    // 1) Ambient term
    vec3 ambient = uAmbientColor * baseColor;

    // 2) Lambertian diffuse term
    float diff = max(dot(N, L), 0.0);
    vec3 diffuse = diff * baseColor * uLightColor * atten;

    // 3) Blinn-Phong specular highlight term
    float specPow = max(4.0, uShininess);
    float specFactor = (diff > 0.0) ? pow(max(dot(N, H), 0.0), specPow) : 0.0;
    vec3 specular = specFactor * uSpecularColor * uLightColor * atten * 0.35;

    vec3 lit = ambient + diffuse + specular;

    // Linear -> sRGB gamma encoding for monitor output.
    vec3 srgb = pow(clamp(lit, 0.0, 1.0), vec3(1.0 / 2.2));
    out_Color = vec4(srgb, 1.0);
}
