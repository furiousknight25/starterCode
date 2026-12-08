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
    bool foundLevelProp = false;
    for (const auto& sm : cpu.subMeshes) {
        if (sm.objectName == "doorl" || sm.objectName == "leftdoor") {
            foundDoor = true;
        }
        if (sm.objectName == "Cube.015") {
            foundLevelProp = true;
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
    REQUIRE(foundLevelProp);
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

    REQUIRE(renderer.setObjectVisible("doorl.002", false));
    REQUIRE(renderer.setObjectVisible("doorl.002", true));

    // Hide level props during base score/invert regression checks so scene coverage stays baseline.
    for (const std::string& objName : renderer.getObjectNames()) {
        if (objName == "Cube.015" || objName == "Plane.012" || objName == "Cylinder.007") {
            renderer.setObjectVisible(objName, false);
        }
    }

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

TEST_CASE("SubwayRenderer foreground props block ink splats and draw black outline borders", "[renderlib][gl]") {
    renderlib::GLContext ctx;
    std::string err;
    if (!ctx.init(256, 256, "utest_props", false, err)) {
        SUCCEED("Skipping GL prop test without display: " + err);
        return;
    }

    const fs::path subwayPath = fs::path(STARTERCODE_SOURCE_DIR) / "OpenGL" / "subway.obj";
    const fs::path shaderDir = fs::path(STARTERCODE_SOURCE_DIR) / "renderlib" / "shaders";

    renderlib::SubwayRenderer renderer;
    REQUIRE(renderer.init(256, 256, shaderDir.string(), err));
    REQUIRE(renderer.loadSubwayScene(subwayPath.string(), err));

    // Isolate one foreground crate (Cube.015) near bottom-left of arena (approx 0..115, 944..1060 in 1080p).
    const std::vector<std::string> kAllLevelProps = {
        "Plane.012", "Cylinder.007", "Cube.015", "Cylinder.010", "Plane.013", "Plane.038", "Cube.016", "Plane.039",
        "Plane.040", "Cylinder.011", "Cube.017", "Cube.019", "Cube.020", "Plane.041", "Cube.023", "Plane.042",
        "Plane.043", "Cylinder.012", "Cube.024", "Cube.025", "Cube.026", "Cube.027", "Cube.056", "Cube.057",
        "Cube.058", "Cube.059", "Cube.060", "Cube.061", "Cube.062", "Cube.063", "Cylinder.013", "Cylinder.014",
        "Plane.044", "Cylinder.015", "Cube.064", "Plane.045", "Cylinder.016", "Cube.065", "Plane.046",
        "Cylinder.017", "Cube.066", "Plane.047"
    };
    for (const std::string& name : kAllLevelProps) {
        renderer.setObjectVisible(name, name == "Cube.015");
    }
    REQUIRE(renderer.setObjectVisible("Cube.015", true));
    REQUIRE(renderer.setObjectPaintable("Cube.015", false));
    REQUIRE(renderer.setObjectForegroundProp("Cube.015", true));

    renderer.renderFrame(0.0f);
    // Splat strictly inside Cube.015's center in 256x256 space (~57/1080*256=13.5, ~1002/1080*256=237.5).
    renderer.splatInk(glm::vec2(14.0f, 237.0f), 6.0f, true);
    renderer.renderFrame(0.05f);

    int whitePx = 0, blackPx = 0;
    renderer.computeInkCounts(whitePx, blackPx, nullptr);
    REQUIRE(whitePx == 0);
    REQUIRE(blackPx == 0);

    std::vector<uint8_t> frameRgba;
    renderer.readDisplayPixelsSync(frameRgba);
    REQUIRE(frameRgba.size() == 256u * 256u * 4u);

    // Expect pure black (0,0,0) outline pixels along the top edge band of Cube.015 (~y=220..226, x=8..24).
    int pureBlackCount = 0;
    for (int y = 218; y <= 228; ++y) {
        for (int x = 8; x <= 24; ++x) {
            const size_t idx = (static_cast<size_t>(y) * 256u + static_cast<size_t>(x)) * 4u;
            if (frameRgba[idx] == 0 && frameRgba[idx + 1] == 0 && frameRgba[idx + 2] == 0) {
                ++pureBlackCount;
            }
        }
    }
    REQUIRE(pureBlackCount > 0);
}

TEST_CASE("SubwayRenderer paints GLASS transparently while keeping behind-glass backdrop non-paintable") {
    renderlib::GLContext ctx;
    std::string err;
    if (!ctx.init(256, 256, "utest_glass", false, err)) {
        SUCCEED("Skipping GL GLASS test without display: " + err);
        return;
    }

    const fs::path subwayPath = fs::path(STARTERCODE_SOURCE_DIR) / "OpenGL" / "subway.obj";
    const fs::path shaderDir = fs::path(STARTERCODE_SOURCE_DIR) / "renderlib" / "shaders";

    renderlib::SubwayRenderer renderer;
    REQUIRE(renderer.init(256, 256, shaderDir.string(), err));
    REQUIRE(renderer.loadSubwayScene(subwayPath.string(), err));

    const std::vector<std::string> kAllLevelProps = {
        "Plane.012", "Cylinder.007", "Cube.015", "Cylinder.010", "Plane.013", "Plane.038", "Cube.016", "Plane.039",
        "Plane.040", "Cylinder.011", "Cube.017", "Cube.019", "Cube.020", "Plane.041", "Cube.023", "Plane.042",
        "Plane.043", "Cylinder.012", "Cube.024", "Cube.025", "Cube.026", "Cube.027", "Cube.056", "Cube.057",
        "Cube.058", "Cube.059", "Cube.060", "Cube.061", "Cube.062", "Cube.063", "Cylinder.013", "Cylinder.014",
        "Plane.044", "Cylinder.015", "Cube.064", "Plane.045", "Cylinder.016", "Cube.065", "Plane.046",
        "Cylinder.017", "Cube.066", "Plane.047"
    };
    for (const std::string& propName : kAllLevelProps) {
        renderer.setObjectVisible(propName, false);
        renderer.setObjectPaintable(propName, false);
    }

    const std::vector<std::string> kBehindGlass = {
        "Cube.007", "Cube.008", "Cube.009", "Cube.014", "Cube.018", "Cube.021",
        "Cube.029", "Cube.030", "Cube.031", "Cube.032", "Cube.033", "Cube.034",
        "Cube.035", "Cube.039", "Cube.040", "Cube.041", "Cube.042", "Cube.054",
        "Cylinder.003", "Cylinder.004", "Cylinder.005", "Paint_Layer_1", "Paint_Layer_6",
        "Plane.003", "Plane.007", "Plane.008", "Plane.009", "Plane.010", "Plane.011",
        "Plane.014", "Plane.018", "eyegraff", "garagedoor"
    };
    for (const std::string& objName : kBehindGlass) {
        renderer.setObjectPaintable(objName, false);
    }

    // Splat across bench/stairs/map/guy area behind GLASS (~x=700, y=730 in 1080p -> x=166, y=173 in 256p).
    renderer.renderFrame(0.0f);
    renderer.splatInk(glm::vec2(166.0f, 173.0f), 8.0f, true);
    renderer.renderFrame(0.05f);

    int whiteWithGlass = 0, blackWithGlass = 0;
    renderer.computeInkCounts(whiteWithGlass, blackWithGlass, nullptr);
    REQUIRE(whiteWithGlass > 0);

    // Hiding GLASS alone should reveal 0 painted pixels behind it on disabled bench/stairs/map/guy.
    REQUIRE(renderer.setObjectVisible("GLASS", false));
    int whiteBehindGlass = 0, blackBehindGlass = 0;
    renderer.computeInkCounts(whiteBehindGlass, blackBehindGlass, nullptr);
    REQUIRE(whiteBehindGlass == 0);
}
