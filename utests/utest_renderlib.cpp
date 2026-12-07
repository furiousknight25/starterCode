#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#undef STB_IMAGE_IMPLEMENTATION

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "model_obj.h"
#include "renderlib/GLContext.hpp"
#include "renderlib/SceneAssets.hpp"
#include "renderlib/SubwayRenderer.hpp"

namespace fs = std::filesystem;

TEST_CASE("ModelOBJ bounds handles all-negative vertex coordinates", "[model_obj]") {
    const fs::path tmpObj = fs::temp_directory_path() / "utest_neg_bounds.obj";
    {
        std::ofstream ofs(tmpObj);
        ofs << "v -10.0 -5.0 -8.0\n"
            << "v -4.0 -2.0 -3.0\n"
            << "v -6.0 -3.0 -5.0\n"
            << "f 1 2 3\n";
    }

    ModelOBJ model;
    REQUIRE(model.import(tmpObj.string().c_str(), true));
    REQUIRE_FALSE(model.getNumberOfTriangles() == 0);

    float cx = 0.0f, cy = 0.0f, cz = 0.0f;
    model.getCenter(cx, cy, cz);
    REQUIRE(cx < 0.0f);
    REQUIRE(cy < 0.0f);
    REQUIRE(cz < 0.0f);
    REQUIRE(model.getWidth() > 5.9f);
    REQUIRE(model.getWidth() < 6.1f);

    fs::remove(tmpObj);
}

TEST_CASE("parseObjWithObjects preserves subway.obj objects and Blender -s UV scales", "[renderlib]") {
    const fs::path subwayPath = fs::path(STARTERCODE_SOURCE_DIR) / "OpenGL" / "subway.obj";
    REQUIRE(fs::exists(subwayPath));

    renderlib::SceneMeshCPU cpu;
    std::string err;
    REQUIRE(renderlib::parseObjWithObjects(subwayPath.string(), cpu, err));
    INFO(err);

    REQUIRE(cpu.vertices.size() > 1000);
    REQUIRE(cpu.indices.size() >= 3000);
    REQUIRE(cpu.subMeshes.size() >= 40);

    bool foundDoor = false;
    bool foundWallTilingScale = false;
    for (const auto& sm : cpu.subMeshes) {
        if (sm.objectName == "doorl") {
            foundDoor = true;
        }
        const auto& mat = cpu.materials[static_cast<size_t>(sm.materialIndex)];
        if (mat.name == "walltiling") {
            REQUIRE(mat.albedoUVScale.x > 40.0f);
            REQUIRE(mat.albedoUVScale.y > 90.0f);
            REQUIRE(mat.hasColorMap);
            REQUIRE(fs::exists(mat.colorMapPath));
            foundWallTilingScale = true;
        }
    }

    REQUIRE(foundDoor);
    REQUIRE(foundWallTilingScale);
}

TEST_CASE("SubwayRenderer offscreen pipeline renders, splats ink, and computes score mask", "[renderlib][gl]") {
    renderlib::GLContext ctx;
    std::string err;
    if (!ctx.init(256, 256, "utest_renderlib", false, err)) {
        SUCCEED("Skipping GL integration test without display: " + err);
        return;
    }

    const fs::path subwayPath = fs::path(STARTERCODE_SOURCE_DIR) / "OpenGL" / "subway.obj";
    const fs::path shaderDir = fs::path(STARTERCODE_SOURCE_DIR) / "renderlib" / "shaders";

    renderlib::SubwayRenderer renderer;
    REQUIRE(renderer.init(256, 256, shaderDir.string(), err));
    REQUIRE(renderer.loadSubwayScene(subwayPath.string(), err));

    REQUIRE(renderer.setObjectVisible("doorl", false));
    REQUIRE(renderer.setObjectVisible("doorl", true));

    renderer.renderFrame(0.0f);
    renderer.splatInk(glm::vec2(96.0f, 128.0f), 32.0f, true);
    renderer.splatInk(glm::vec2(170.0f, 128.0f), 32.0f, false);
    renderer.renderFrame(0.1f);

    int whitePx = 0, blackPx = 0;
    renderer.computeInkCounts(whitePx, blackPx, nullptr);
    REQUIRE(whitePx > 50);
    REQUIRE(blackPx > 50);

    std::vector<uint8_t> frameRgba;
    renderer.readDisplayPixels(frameRgba);
    REQUIRE(frameRgba.size() == 256u * 256u * 4u);

    REQUIRE(renderer.isOrthographic());
    renderer.setOrthoCamera(glm::vec3(5.2f, 0.05f, 0.0f), glm::vec3(-8.5f, 0.05f, 0.0f), 4.29f);
    renderer.renderFrame(0.2f);
    const glm::vec3 wNear = renderer.screen2DToWorldAtZ(glm::vec2(64.0f, 192.0f), 6.0f);
    const glm::vec3 wFar  = renderer.screen2DToWorldAtZ(glm::vec2(64.0f, 192.0f), 18.0f);
    const glm::vec2 sNear = renderer.worldToScreen2D(wNear);
    const glm::vec2 sFar  = renderer.worldToScreen2D(wFar);
    REQUIRE(std::abs(sNear.x - 64.0f) < 0.5f);
    REQUIRE(std::abs(sNear.y - 192.0f) < 0.5f);
    REQUIRE(std::abs(sFar.x - 64.0f) < 0.5f);
    REQUIRE(std::abs(sFar.y - 192.0f) < 0.5f);

    renderer.setInvertSweep(0.0f);
    renderer.renderFrame(0.3f);
    std::vector<uint8_t> normalRgba;
    renderer.readDisplayPixelsSync(normalRgba);

    renderer.setInvertSweep(0.5f);
    renderer.renderFrame(0.35f);
    std::vector<uint8_t> halfInvertRgba;
    renderer.readDisplayPixelsSync(halfInvertRgba);
    REQUIRE(normalRgba.size() == halfInvertRgba.size());

    // Top-half pixel should invert (~255 - normal), bottom-half pixel stays unchanged.
    const size_t topIdx = (32u * 256u + 128u) * 4u;
    const size_t botIdx = (224u * 256u + 128u) * 4u;
    REQUIRE(std::abs(static_cast<int>(normalRgba[topIdx]) + static_cast<int>(halfInvertRgba[topIdx]) - 255) <= 2);
    REQUIRE(normalRgba[botIdx] == halfInvertRgba[botIdx]);

    renderer.setInvertSweep(0.0f);
}

TEST_CASE("SceneAnimator handles missing/empty rigs and interpolates decomposed bone clips", "[renderlib][anim]") {
    renderlib::SceneAnimator anim;
    std::vector<renderlib::SubMeshDef> subMeshes(2);
    subMeshes[0].objectName = "doorl";
    subMeshes[1].objectName = "static_wall";

    // Empty rig fallback must stay identity without error.
    const fs::path emptyRig = fs::temp_directory_path() / "utest_empty_rig.json";
    {
        std::ofstream ofs(emptyRig);
        ofs << R"({"schema_version":1,"bones":[],"bindings":{},"clips":[]})";
    }
    std::string err;
    REQUIRE(anim.loadFromJson(emptyRig.string(), err));
    anim.bindSubMeshes(subMeshes);
    REQUIRE_FALSE(anim.hasRig());
    REQUIRE_FALSE(anim.play("train_leave", false));
    REQUIRE(std::abs(anim.subMeshModelMatrix(0)[3][2]) < 1e-5f);
    fs::remove(emptyRig);

    // Populated rigid clip with TRS translation along +Z.
    const fs::path testRig = fs::temp_directory_path() / "utest_train_rig.json";
    {
        std::ofstream ofs(testRig);
        ofs << R"({
            "schema_version": 1,
            "bones": [{
                "armature": "TrainRig",
                "name": "train_root",
                "rest_world": { "pos": [0.0, -2.0, 0.0], "rot_xyzw": [0.0, 0.0, 0.0, 1.0], "scale": [1.0, 1.0, 1.0] }
            }],
            "bindings": {
                "doorl": { "armature": "TrainRig", "bone": "train_root" }
            },
            "clips": [{
                "name": "train_leave",
                "fps": 10.0,
                "duration_sec": 0.2,
                "tracks": [{
                    "armature": "TrainRig",
                    "bone": "train_root",
                    "samples": [
                        { "pos": [0.0, -2.0, 0.0],  "rot_xyzw": [0.0, 0.0, 0.0, 1.0], "scale": [1.0, 1.0, 1.0] },
                        { "pos": [0.0, -2.0, 5.0],  "rot_xyzw": [0.0, 0.0, 0.0, 1.0], "scale": [1.0, 1.0, 1.0] },
                        { "pos": [0.0, -2.0, 12.0], "rot_xyzw": [0.0, 0.0, 0.0, 1.0], "scale": [1.0, 1.0, 1.0] }
                    ]
                }]
            }]
        })";
    }

    REQUIRE(anim.loadFromJson(testRig.string(), err));
    anim.bindSubMeshes(subMeshes);
    REQUIRE(anim.hasRig());
    REQUIRE(anim.clipDuration("train_leave") > 0.19f);
    REQUIRE(anim.play("train_leave", false));
    REQUIRE(anim.isPlaying());

    // At t = 0.05s (halfway between frame 0 and 1), delta translation z should be +2.5.
    anim.update(0.05f);
    const glm::mat4 mMid = anim.subMeshModelMatrix(0);
    const glm::mat4 mStatic = anim.subMeshModelMatrix(1);
    REQUIRE(std::abs(mMid[3][2] - 2.5f) < 1e-3f);
    REQUIRE(std::abs(mMid[3][1]) < 1e-4f);
    REQUIRE(std::abs(mStatic[3][2]) < 1e-5f);

    // Past end of one-shot clip: holds final +12.0 offset and stops playing.
    anim.update(0.5f);
    REQUIRE_FALSE(anim.isPlaying());
    REQUIRE(std::abs(anim.subMeshModelMatrix(0)[3][2] - 12.0f) < 1e-3f);

    anim.resetPose();
    REQUIRE(std::abs(anim.subMeshModelMatrix(0)[3][2]) < 1e-5f);
    fs::remove(testRig);
}
