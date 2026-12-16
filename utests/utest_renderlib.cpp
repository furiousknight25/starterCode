#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#undef STB_IMAGE_IMPLEMENTATION

#include <catch2/catch_test_macros.hpp>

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
        if (sm.objectName == "doorl" || sm.objectName == "leftdoor") {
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

TEST_CASE("SubwayRenderer renders Blinn-Phong scene and splats UV paint into PaintAtlas", "[renderlib][gl]") {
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

    renderer.renderFrame(0.0f);
    std::vector<uint8_t> beforeRgba;
    renderer.readColorPixelsTopDown(beforeRgba);
    REQUIRE(beforeRgba.size() == 256u * 256u * 4u);

    // Splat Amber and Teal ink onto visible subway geometry.
    renderer.splatInk(glm::vec2(96.0f, 128.0f), 32.0f, true);
    renderer.splatInk(glm::vec2(165.0f, 128.0f), 32.0f, false);
    renderer.renderFrame(0.1f);

    std::vector<uint8_t> afterRgba;
    renderer.readColorPixelsTopDown(afterRgba);
    REQUIRE(afterRgba.size() == beforeRgba.size());

    size_t changedPixels = 0;
    for (size_t i = 0; i < beforeRgba.size(); i += 4) {
        if (beforeRgba[i] != afterRgba[i] || beforeRgba[i + 1] != afterRgba[i + 1] || beforeRgba[i + 2] != afterRgba[i + 2]) {
            ++changedPixels;
        }
    }
    REQUIRE(changedPixels > 100);

    renderer.resetInk();
    renderer.renderFrame(0.2f);
    std::vector<uint8_t> resetRgba;
    renderer.readColorPixelsTopDown(resetRgba);
    REQUIRE(resetRgba == beforeRgba);
}
