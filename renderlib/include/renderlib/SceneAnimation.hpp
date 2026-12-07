#pragma once

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include "renderlib/SceneAssets.hpp"

namespace renderlib {

/// Decomposed transform in OpenGL Y-up space for smooth TRS interpolation across frames.
struct RigPoseTRS {
    glm::vec3 pos{0.0f, 0.0f, 0.0f};
    glm::quat rot{1.0f, 0.0f, 0.0f, 0.0f}; // w, x, y, z
    glm::vec3 scale{1.0f, 1.0f, 1.0f};

    glm::mat4 toMat4() const {
        const glm::mat4 t = glm::translate(glm::mat4(1.0f), pos);
        const glm::mat4 r = glm::mat4_cast(glm::normalize(rot));
        const glm::mat4 s = glm::scale(glm::mat4(1.0f), scale);
        return t * r * s;
    }
};

struct RigBoneDef {
    std::string name;
    std::string armature;
    glm::mat4 restWorld{1.0f};
    glm::mat4 invRestWorld{1.0f};
};

struct BoneClipTrack {
    int boneIndex = -1;
    std::vector<RigPoseTRS> samples;
};

struct RigClip {
    std::string name;
    float fps = 24.0f;
    float durationSec = 0.0f;
    std::vector<BoneClipTrack> tracks;
};

namespace detail {

inline bool tryGetJsonQuatXYZW(const nlohmann::json& obj, const char* key, glm::quat& out) {
    if (!obj.is_object() || !obj.contains(key)) {
        return false;
    }
    const auto& arr = obj[key];
    if (!arr.is_array() || arr.size() < 4) {
        return false;
    }
    for (size_t i = 0; i < 4; ++i) {
        if (!arr[i].is_number()) {
            return false;
        }
    }
    const glm::quat parsed(arr[3].get<float>(), arr[0].get<float>(), arr[1].get<float>(), arr[2].get<float>());
    const float lenSq = glm::dot(parsed, parsed);
    if (!std::isfinite(lenSq) || lenSq <= 1e-8f) {
        return false;
    }
    out = glm::normalize(parsed);
    return true;
}

inline bool tryGetJsonVec3Local(const nlohmann::json& obj, const char* key, glm::vec3& out) {
    if (!obj.is_object() || !obj.contains(key)) {
        return false;
    }
    const auto& arr = obj[key];
    if (!arr.is_array() || arr.size() < 3) {
        return false;
    }
    for (size_t i = 0; i < 3; ++i) {
        if (!arr[i].is_number()) {
            return false;
        }
    }
    const glm::vec3 parsed(arr[0].get<float>(), arr[1].get<float>(), arr[2].get<float>());
    if (!std::isfinite(parsed.x) || !std::isfinite(parsed.y) || !std::isfinite(parsed.z)) {
        return false;
    }
    out = parsed;
    return true;
}

inline RigPoseTRS parsePoseTRS(const nlohmann::json& obj) {
    RigPoseTRS trs{};
    if (!obj.is_object()) {
        return trs;
    }
    tryGetJsonVec3Local(obj, "pos", trs.pos);
    tryGetJsonQuatXYZW(obj, "rot_xyzw", trs.rot);
    tryGetJsonVec3Local(obj, "scale", trs.scale);
    return trs;
}

inline RigPoseTRS interpolateTRS(const RigPoseTRS& a, const RigPoseTRS& b, float t) {
    RigPoseTRS out;
    out.pos = glm::mix(a.pos, b.pos, t);
    out.rot = glm::slerp(a.rot, b.rot, t);
    out.scale = glm::mix(a.scale, b.scale, t);
    return out;
}

} // namespace detail

/// Rigid skeletal hierarchy evaluator mapping Blender Armature actions to per-SubMesh uModel matrices.
class SceneAnimator {
public:
    SceneAnimator() = default;

    [[nodiscard]] bool loadFromJson(const std::string& jsonPath, std::string& outError) {
        clear();

        std::ifstream ifs(jsonPath);
        if (!ifs.is_open()) {
            outError = "Failed to open rig JSON: " + jsonPath;
            return false;
        }

        const nlohmann::json doc = nlohmann::json::parse(ifs, nullptr, false);
        if (doc.is_discarded() || !doc.is_object()) {
            outError = "Invalid rig JSON syntax: " + jsonPath;
            return false;
        }

        std::unordered_map<std::string, int> boneLookup;
        if (doc.contains("bones") && doc["bones"].is_array()) {
            for (const auto& bObj : doc["bones"]) {
                if (!bObj.is_object()) {
                    continue;
                }
                RigBoneDef bone;
                if (bObj.contains("name") && bObj["name"].is_string()) {
                    bone.name = bObj["name"].get<std::string>();
                }
                if (bObj.contains("armature") && bObj["armature"].is_string()) {
                    bone.armature = bObj["armature"].get<std::string>();
                }
                if (bone.name.empty()) {
                    continue;
                }
                if (bObj.contains("rest_world") && bObj["rest_world"].is_object()) {
                    bone.restWorld = detail::parsePoseTRS(bObj["rest_world"]).toMat4();
                    bone.invRestWorld = glm::inverse(bone.restWorld);
                }
                const int idx = static_cast<int>(m_bones.size());
                m_bones.push_back(bone);
                if (!bone.armature.empty()) {
                    boneLookup[bone.armature + "::" + bone.name] = idx;
                }
                boneLookup.emplace(bone.name, idx);
            }
        }

        if (doc.contains("bindings") && doc["bindings"].is_object()) {
            for (auto it = doc["bindings"].begin(); it != doc["bindings"].end(); ++it) {
                const std::string objName = it.key();
                int boneIdx = -1;
                if (it.value().is_string()) {
                    const std::string bName = it.value().get<std::string>();
                    auto found = boneLookup.find(bName);
                    if (found != boneLookup.end()) {
                        boneIdx = found->second;
                    }
                } else if (it.value().is_object()) {
                    const auto& bindObj = it.value();
                    std::string armName;
                    std::string bName;
                    if (bindObj.contains("armature") && bindObj["armature"].is_string()) {
                        armName = bindObj["armature"].get<std::string>();
                    }
                    if (bindObj.contains("bone") && bindObj["bone"].is_string()) {
                        bName = bindObj["bone"].get<std::string>();
                    }
                    if (!armName.empty() && !bName.empty()) {
                        auto found = boneLookup.find(armName + "::" + bName);
                        if (found != boneLookup.end()) {
                            boneIdx = found->second;
                        }
                    }
                    if (boneIdx < 0 && !bName.empty()) {
                        auto found = boneLookup.find(bName);
                        if (found != boneLookup.end()) {
                            boneIdx = found->second;
                        }
                    }
                }
                if (boneIdx >= 0) {
                    m_objectToBone[objName] = boneIdx;
                }
            }
        }

        if (doc.contains("clips") && doc["clips"].is_array()) {
            for (const auto& cObj : doc["clips"]) {
                if (!cObj.is_object()) {
                    continue;
                }
                RigClip clip;
                if (cObj.contains("name") && cObj["name"].is_string()) {
                    clip.name = cObj["name"].get<std::string>();
                }
                if (clip.name.empty()) {
                    continue;
                }
                if (cObj.contains("fps") && cObj["fps"].is_number()) {
                    clip.fps = std::max(1.0f, cObj["fps"].get<float>());
                }
                if (cObj.contains("tracks") && cObj["tracks"].is_array()) {
                    for (const auto& tObj : cObj["tracks"]) {
                        if (!tObj.is_object()) {
                            continue;
                        }
                        std::string armName;
                        std::string bName;
                        if (tObj.contains("armature") && tObj["armature"].is_string()) {
                            armName = tObj["armature"].get<std::string>();
                        }
                        if (tObj.contains("bone") && tObj["bone"].is_string()) {
                            bName = tObj["bone"].get<std::string>();
                        }
                        int bIdx = -1;
                        if (!armName.empty() && !bName.empty()) {
                            auto found = boneLookup.find(armName + "::" + bName);
                            if (found != boneLookup.end()) {
                                bIdx = found->second;
                            }
                        }
                        if (bIdx < 0 && !bName.empty()) {
                            auto found = boneLookup.find(bName);
                            if (found != boneLookup.end()) {
                                bIdx = found->second;
                            }
                        }
                        if (bIdx < 0 || !tObj.contains("samples") || !tObj["samples"].is_array()) {
                            continue;
                        }
                        BoneClipTrack track;
                        track.boneIndex = bIdx;
                        for (const auto& sObj : tObj["samples"]) {
                            track.samples.push_back(detail::parsePoseTRS(sObj));
                        }
                        if (!track.samples.empty()) {
                            clip.tracks.push_back(std::move(track));
                        }
                    }
                }
                size_t maxSamples = 0;
                for (const auto& tr : clip.tracks) {
                    maxSamples = std::max(maxSamples, tr.samples.size());
                }
                if (cObj.contains("duration_sec") && cObj["duration_sec"].is_number()) {
                    clip.durationSec = std::max(0.0f, cObj["duration_sec"].get<float>());
                } else if (maxSamples > 1) {
                    clip.durationSec = static_cast<float>(maxSamples - 1) / clip.fps;
                }
                if (!clip.tracks.empty()) {
                    m_clipIndexByName[clip.name] = static_cast<int>(m_clips.size());
                    m_clips.push_back(std::move(clip));
                }
            }
        }

        m_boneDeltaMatrices.assign(m_bones.size(), glm::mat4(1.0f));
        return true;
    }

    void clear() {
        m_bones.clear();
        m_objectToBone.clear();
        m_clips.clear();
        m_clipIndexByName.clear();
        m_subMeshBoneIndices.clear();
        m_boneDeltaMatrices.clear();
        m_subMeshModels.clear();
        m_activeClipIndex = -1;
        m_playbackTime = 0.0f;
        m_loop = false;
        m_playing = false;
    }

    void bindSubMeshes(const std::vector<SubMeshDef>& subMeshes) {
        m_subMeshBoneIndices.assign(subMeshes.size(), -1);
        m_subMeshModels.assign(subMeshes.size(), glm::mat4(1.0f));
        for (size_t i = 0; i < subMeshes.size(); ++i) {
            auto it = m_objectToBone.find(subMeshes[i].objectName);
            if (it != m_objectToBone.end()) {
                m_subMeshBoneIndices[i] = it->second;
            }
        }
        rebuildSubMeshModels();
    }

    bool play(const std::string& clipName, bool loop = false) {
        auto it = m_clipIndexByName.find(clipName);
        if (it == m_clipIndexByName.end()) {
            return false;
        }
        m_activeClipIndex = it->second;
        m_playbackTime = 0.0f;
        m_loop = loop;
        m_playing = true;
        evaluateCurrentPose();
        return true;
    }

    void stop() {
        m_playing = false;
    }

    void resetPose() {
        m_activeClipIndex = -1;
        m_playbackTime = 0.0f;
        m_loop = false;
        m_playing = false;
        std::fill(m_boneDeltaMatrices.begin(), m_boneDeltaMatrices.end(), glm::mat4(1.0f));
        std::fill(m_subMeshModels.begin(), m_subMeshModels.end(), glm::mat4(1.0f));
    }

    void update(float deltaSeconds) {
        if (!m_playing || m_activeClipIndex < 0 ||
            m_activeClipIndex >= static_cast<int>(m_clips.size())) {
            return;
        }
        const RigClip& clip = m_clips[static_cast<size_t>(m_activeClipIndex)];
        const float step = std::max(0.0f, deltaSeconds);
        m_playbackTime += step;

        if (clip.durationSec <= 1e-5f) {
            m_playbackTime = 0.0f;
            if (!m_loop) {
                m_playing = false;
            }
        } else if (m_loop) {
            m_playbackTime = std::fmod(m_playbackTime, clip.durationSec);
        } else if (m_playbackTime >= clip.durationSec) {
            m_playbackTime = clip.durationSec;
            m_playing = false;
        }
        evaluateCurrentPose();
    }

    glm::mat4 subMeshModelMatrix(size_t subMeshIndex) const {
        if (subMeshIndex < m_subMeshModels.size()) {
            return m_subMeshModels[subMeshIndex];
        }
        return glm::mat4(1.0f);
    }

    bool isPlaying() const { return m_playing; }
    bool hasRig() const { return !m_bones.empty(); }

    std::string activeClipName() const {
        if (m_activeClipIndex >= 0 && m_activeClipIndex < static_cast<int>(m_clips.size())) {
            return m_clips[static_cast<size_t>(m_activeClipIndex)].name;
        }
        return {};
    }

    float clipDuration(const std::string& clipName) const {
        auto it = m_clipIndexByName.find(clipName);
        if (it == m_clipIndexByName.end()) {
            return 0.0f;
        }
        return m_clips[static_cast<size_t>(it->second)].durationSec;
    }

    std::vector<std::string> clipNames() const {
        std::vector<std::string> out;
        out.reserve(m_clips.size());
        for (const auto& c : m_clips) {
            out.push_back(c.name);
        }
        return out;
    }

    static std::string findDefaultRigJsonForObj(const std::string& objPath) {
        const std::filesystem::path obj(objPath);
        const std::filesystem::path dir = obj.parent_path();
        const std::filesystem::path stemMatch = dir / (obj.stem().string() + "_rig.json");
        if (std::filesystem::exists(stemMatch)) {
            return stemMatch.lexically_normal().string();
        }
        const std::filesystem::path defaultMatch = dir / "subway_rig.json";
        if (std::filesystem::exists(defaultMatch)) {
            return defaultMatch.lexically_normal().string();
        }
        return {};
    }

private:
    void evaluateCurrentPose() {
        std::fill(m_boneDeltaMatrices.begin(), m_boneDeltaMatrices.end(), glm::mat4(1.0f));
        if (m_activeClipIndex >= 0 && m_activeClipIndex < static_cast<int>(m_clips.size())) {
            const RigClip& clip = m_clips[static_cast<size_t>(m_activeClipIndex)];
            const float frameFloat = m_playbackTime * clip.fps;
            for (const auto& track : clip.tracks) {
                if (track.boneIndex < 0 ||
                    track.boneIndex >= static_cast<int>(m_bones.size()) ||
                    track.samples.empty()) {
                    continue;
                }
                const size_t n = track.samples.size();
                RigPoseTRS pose;
                if (n == 1 || frameFloat <= 0.0f) {
                    pose = track.samples[0];
                } else if (frameFloat >= static_cast<float>(n - 1)) {
                    pose = track.samples[n - 1];
                } else {
                    const size_t i0 = static_cast<size_t>(std::floor(frameFloat));
                    const size_t i1 = std::min(i0 + 1, n - 1);
                    const float alpha = frameFloat - static_cast<float>(i0);
                    pose = detail::interpolateTRS(track.samples[i0], track.samples[i1], alpha);
                }
                const size_t bIdx = static_cast<size_t>(track.boneIndex);
                m_boneDeltaMatrices[bIdx] = pose.toMat4() * m_bones[bIdx].invRestWorld;
            }
        }
        rebuildSubMeshModels();
    }

    void rebuildSubMeshModels() {
        for (size_t i = 0; i < m_subMeshBoneIndices.size(); ++i) {
            const int boneIdx = m_subMeshBoneIndices[i];
            if (boneIdx >= 0 && boneIdx < static_cast<int>(m_boneDeltaMatrices.size())) {
                m_subMeshModels[i] = m_boneDeltaMatrices[static_cast<size_t>(boneIdx)];
            } else {
                m_subMeshModels[i] = glm::mat4(1.0f);
            }
        }
    }

    std::vector<RigBoneDef> m_bones;
    std::unordered_map<std::string, int> m_objectToBone;
    std::vector<RigClip> m_clips;
    std::unordered_map<std::string, int> m_clipIndexByName;
    std::vector<int> m_subMeshBoneIndices;
    std::vector<glm::mat4> m_boneDeltaMatrices;
    std::vector<glm::mat4> m_subMeshModels;
    int m_activeClipIndex = -1;
    float m_playbackTime = 0.0f;
    bool m_loop = false;
    bool m_playing = false;
};

} // namespace renderlib
