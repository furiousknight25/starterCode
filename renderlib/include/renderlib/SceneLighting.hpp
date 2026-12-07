#pragma once

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

#include <GL/glew.h>
#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

namespace renderlib {

inline constexpr int kMaxSceneLights = 32;

enum class SceneLightType : int {
    Point = 0,
    Spot = 1,
    Directional = 2
};

/// std140-aligned GPU light record uploaded in LightUBO (binding = 1).
struct SceneLightGPU {
    glm::vec4 posRange{0.0f, 0.0f, 0.0f, 40.0f};      // xyz = world pos, w = cutoff distance
    glm::vec4 dirType{0.0f, -1.0f, 0.0f, 0.0f};      // xyz = normalized forward dir, w = type (0/1/2)
    glm::vec4 colorEnergy{1.0f, 1.0f, 1.0f, 0.0f};   // rgb = linear color, w = energy
    glm::vec4 spotParams{-1.0f, -1.0f, 0.35f, 0.0f}; // x = cos(outer), y = cos(inner), z = softRadius, w = 0
};

/// std140-aligned UBO payload supporting world ambient + up to 32 point/spot/directional lights.
struct SceneLightUBOData {
    glm::vec4 ambientColor{0.050876f, 0.050876f, 0.050876f, 0.55f}; // rgb = world color, w = strength
    glm::vec4 lightingConfig{0.92f, 0.40f, 0.65f, 0.16f};            // x = spotScale, y = pointScale, z = sunScale, w = minInkAmbient
    int lightCount = 0;
    int _pad[3] = {0, 0, 0};
    SceneLightGPU lights[kMaxSceneLights];
};

/// Optional camera framing metadata exported alongside subway_lights.json.
struct SceneCameraHint {
    bool valid = false;
    bool orthographic = true;
    glm::vec3 position{7.35889f, 5.62831f, 5.24579f};
    glm::vec3 target{-8.50111f, 5.62831f, 5.24579f};
    float orthoHalfHeight = 9.35f;
    float fovDeg = 61.045f;
};

namespace detail {

inline bool tryGetJsonFloat(const nlohmann::json& obj, const char* key, float& out) {
    if (!obj.is_object() || !obj.contains(key)) {
        return false;
    }
    const auto& v = obj[key];
    if (!v.is_number()) {
        return false;
    }
    out = v.get<float>();
    return std::isfinite(out);
}

inline bool tryGetJsonBool(const nlohmann::json& obj, const char* key, bool& out) {
    if (!obj.is_object() || !obj.contains(key)) {
        return false;
    }
    const auto& v = obj[key];
    if (!v.is_boolean()) {
        return false;
    }
    out = v.get<bool>();
    return true;
}

inline bool tryGetJsonString(const nlohmann::json& obj, const char* key, std::string& out) {
    if (!obj.is_object() || !obj.contains(key)) {
        return false;
    }
    const auto& v = obj[key];
    if (!v.is_string()) {
        return false;
    }
    out = v.get<std::string>();
    return true;
}

inline bool tryGetJsonVec3(const nlohmann::json& obj, const char* key, glm::vec3& out) {
    if (!obj.is_object() || !obj.contains(key)) {
        return false;
    }
    const auto& arr = obj[key];
    if (!arr.is_array() || arr.size() < 3) {
        return false;
    }
    if (!arr[0].is_number() || !arr[1].is_number() || !arr[2].is_number()) {
        return false;
    }
    const glm::vec3 parsed(arr[0].get<float>(), arr[1].get<float>(), arr[2].get<float>());
    if (!std::isfinite(parsed.x) || !std::isfinite(parsed.y) || !std::isfinite(parsed.z)) {
        return false;
    }
    out = parsed;
    return true;
}

inline glm::vec3 safeNormalize(const glm::vec3& v, const glm::vec3& fallback) {
    const float lenSq = glm::dot(v, v);
    if (lenSq > 1e-8f) {
        return v / std::sqrt(lenSq);
    }
    return fallback;
}

inline SceneLightGPU makePointLight(const glm::vec3& pos,
                                    const glm::vec3& color,
                                    float energy,
                                    float cutoffDist,
                                    float softRadius = 0.30f) {
    SceneLightGPU l;
    l.posRange = glm::vec4(pos, std::max(1.0f, cutoffDist));
    l.dirType = glm::vec4(0.0f, -1.0f, 0.0f, static_cast<float>(SceneLightType::Point));
    l.colorEnergy = glm::vec4(glm::max(color, glm::vec3(0.0f)), std::max(0.0f, energy));
    l.spotParams = glm::vec4(-1.0f, -1.0f, std::max(0.05f, softRadius), 0.0f);
    return l;
}

inline SceneLightGPU makeSpotLight(const glm::vec3& pos,
                                   const glm::vec3& dir,
                                   const glm::vec3& color,
                                   float energy,
                                   float cutoffDist,
                                   float spotSizeDeg,
                                   float spotBlend,
                                   float softRadius = 0.30f) {
    SceneLightGPU l;
    l.posRange = glm::vec4(pos, std::max(1.0f, cutoffDist));
    l.dirType = glm::vec4(safeNormalize(dir, glm::vec3(0.0f, -1.0f, 0.0f)),
                          static_cast<float>(SceneLightType::Spot));
    l.colorEnergy = glm::vec4(glm::max(color, glm::vec3(0.0f)), std::max(0.0f, energy));

    const float halfRad = glm::radians(std::clamp(spotSizeDeg, 2.0f, 178.0f) * 0.5f);
    const float cosOuter = std::cos(halfRad);
    const float blend = std::clamp(spotBlend, 0.02f, 1.0f);
    const float cosInner = std::min(1.0f, std::max(cosOuter + 1e-3f, glm::mix(cosOuter, 1.0f, blend)));
    l.spotParams = glm::vec4(cosOuter, cosInner, std::max(0.05f, softRadius), 0.0f);
    return l;
}

inline SceneLightGPU makeDirectionalLight(const glm::vec3& dir,
                                          const glm::vec3& color,
                                          float energy) {
    SceneLightGPU l;
    l.posRange = glm::vec4(0.0f, 0.0f, 0.0f, 1000.0f);
    l.dirType = glm::vec4(safeNormalize(dir, glm::vec3(0.0f, -1.0f, 0.0f)),
                          static_cast<float>(SceneLightType::Directional));
    l.colorEnergy = glm::vec4(glm::max(color, glm::vec3(0.0f)), std::max(0.0f, energy));
    l.spotParams = glm::vec4(-1.0f, -1.0f, 0.0f, 0.0f);
    return l;
}

} // namespace detail

/// Populates moody fallback subway lighting matching subway.blend when no JSON is present.
inline void setupFallbackSubwayLighting(SceneLightUBOData& outUbo) {
    outUbo = SceneLightUBOData{};
    outUbo.ambientColor = glm::vec4(0.050876f, 0.050876f, 0.050876f, 0.55f);
    outUbo.lightingConfig = glm::vec4(0.92f, 0.40f, 0.65f, 0.16f);
    outUbo.lightCount = 5;
    outUbo.lights[0] = detail::makeSpotLight(
        glm::vec3(3.857f, 3.72f, 4.795f), glm::vec3(0.0f, -1.0f, 0.0f),
        glm::vec3(1.0f, 0.708f, 0.509f), 342.1f, 40.0f, 62.4f, 0.15f);
    outUbo.lights[1] = detail::makeSpotLight(
        glm::vec3(0.967f, 9.869f, 9.731f), glm::vec3(-0.039f, -0.999f, 0.016f),
        glm::vec3(1.0f, 0.706f, 0.444f), 257.0f, 40.0f, 94.91f, 0.15f);
    outUbo.lights[2] = detail::makeSpotLight(
        glm::vec3(0.967f, 9.911f, 0.259f), glm::vec3(-0.039f, -0.999f, -0.015f),
        glm::vec3(1.0f, 0.706f, 0.444f), 257.0f, 40.0f, 94.91f, 0.15f);
    outUbo.lights[3] = detail::makeSpotLight(
        glm::vec3(-10.496f, 0.123f, 4.795f), glm::vec3(-0.368f, -0.930f, 0.0f),
        glm::vec3(1.0f, 0.708f, 0.509f), 348.3f, 40.0f, 81.1f, 0.15f);
    outUbo.lights[4] = detail::makeDirectionalLight(
        glm::vec3(-0.472f, -0.782f, -0.407f),
        glm::vec3(0.460f, 0.454f, 0.531f), 0.48f);
}

/// Parses exported subway_lights.json without C++ exceptions (-fno-exceptions safe).
inline bool loadSceneLightingFromJson(const std::string& jsonPath,
                                      SceneLightUBOData& outUbo,
                                      SceneCameraHint* outCam,
                                      std::string& outError) {
    std::ifstream ifs(jsonPath);
    if (!ifs.is_open()) {
        outError = "Failed to open lighting JSON: " + jsonPath;
        return false;
    }

    const nlohmann::json doc = nlohmann::json::parse(ifs, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) {
        outError = "Invalid lighting JSON syntax: " + jsonPath;
        return false;
    }

    SceneLightUBOData loaded{};
    loaded.ambientColor = glm::vec4(0.050876f, 0.050876f, 0.050876f, 0.55f);
    loaded.lightingConfig = glm::vec4(0.92f, 0.40f, 0.65f, 0.16f);

    if (doc.contains("world") && doc["world"].is_object()) {
        const auto& w = doc["world"];
        glm::vec3 amb(0.050876f);
        float strength = 1.0f;
        detail::tryGetJsonVec3(w, "ambient_color", amb);
        detail::tryGetJsonFloat(w, "ambient_strength", strength);
        loaded.ambientColor = glm::vec4(glm::max(amb, glm::vec3(0.0f)), std::max(0.0f, strength) * 0.55f);
    }
    if (doc.contains("lighting") && doc["lighting"].is_object()) {
        const auto& cfg = doc["lighting"];
        detail::tryGetJsonFloat(cfg, "spot_scale", loaded.lightingConfig.x);
        detail::tryGetJsonFloat(cfg, "point_scale", loaded.lightingConfig.y);
        detail::tryGetJsonFloat(cfg, "sun_scale", loaded.lightingConfig.z);
        detail::tryGetJsonFloat(cfg, "min_ink_ambient", loaded.lightingConfig.w);
    }

    if (outCam && doc.contains("camera") && doc["camera"].is_object()) {
        const auto& c = doc["camera"];
        SceneCameraHint hint{};
        glm::vec3 pos{};
        glm::vec3 tgt{};
        if (detail::tryGetJsonVec3(c, "position", pos) && detail::tryGetJsonVec3(c, "target", tgt)) {
            hint.valid = true;
            hint.position = pos;
            hint.target = tgt;
            detail::tryGetJsonBool(c, "orthographic", hint.orthographic);
            detail::tryGetJsonFloat(c, "ortho_half_height", hint.orthoHalfHeight);
            detail::tryGetJsonFloat(c, "fov_deg", hint.fovDeg);
            *outCam = hint;
        }
    }

    if (doc.contains("lights") && doc["lights"].is_array()) {
        for (const auto& entry : doc["lights"]) {
            if (!entry.is_object() || loaded.lightCount >= kMaxSceneLights) {
                continue;
            }
            std::string typeStr = "point";
            detail::tryGetJsonString(entry, "type", typeStr);

            glm::vec3 pos(0.0f);
            glm::vec3 dir(0.0f, -1.0f, 0.0f);
            glm::vec3 col(1.0f);
            float energy = 0.0f;
            float cutoff = 40.0f;
            float radius = 0.25f;
            detail::tryGetJsonVec3(entry, "position", pos);
            detail::tryGetJsonVec3(entry, "direction", dir);
            detail::tryGetJsonVec3(entry, "color", col);
            detail::tryGetJsonFloat(entry, "energy", energy);
            detail::tryGetJsonFloat(entry, "cutoff_distance", cutoff);
            detail::tryGetJsonFloat(entry, "radius", radius);

            SceneLightGPU light{};
            if (typeStr == "directional" || typeStr == "sun") {
                light = detail::makeDirectionalLight(dir, col, energy);
            } else if (typeStr == "spot") {
                float spotDeg = 75.0f;
                float spotBlend = 0.15f;
                detail::tryGetJsonFloat(entry, "spot_size_deg", spotDeg);
                detail::tryGetJsonFloat(entry, "spot_blend", spotBlend);
                light = detail::makeSpotLight(pos, dir, col, energy, cutoff, spotDeg, spotBlend, std::max(0.25f, radius));
            } else {
                light = detail::makePointLight(pos, col, energy, cutoff, std::max(0.25f, radius));
            }

            loaded.lights[loaded.lightCount++] = light;
        }
    }

    outUbo = loaded;
    return true;
}

/// Locates `<stem>_lights.json` or `subway_lights.json` in the same directory as objPath.
inline std::string findDefaultLightingJsonForObj(const std::string& objPath) {
    const std::filesystem::path obj(objPath);
    const std::filesystem::path dir = obj.parent_path();
    const std::filesystem::path stemMatch = dir / (obj.stem().string() + "_lights.json");
    if (std::filesystem::exists(stemMatch)) {
        return stemMatch.lexically_normal().string();
    }
    const std::filesystem::path defaultMatch = dir / "subway_lights.json";
    if (std::filesystem::exists(defaultMatch)) {
        return defaultMatch.lexically_normal().string();
    }
    return {};
}

/// Uploads SceneLightUBOData to the given GL_UNIFORM_BUFFER object.
inline void uploadSceneLightingUBO(GLuint uboId, const SceneLightUBOData& uboData) {
    if (uboId == 0) {
        return;
    }
    glBindBuffer(GL_UNIFORM_BUFFER, uboId);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(SceneLightUBOData), &uboData);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
}

} // namespace renderlib
