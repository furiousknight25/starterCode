#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#undef STB_IMAGE_IMPLEMENTATION

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <set>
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

TEST_CASE("parseObjScene loads MainScene objects, materials, and paint slots", "[renderlib]") {
    const fs::path scenePath = fs::path(STARTERCODE_SOURCE_DIR) / "renderlib" / "MainScene" / "coremodels.mtl.obj";
    REQUIRE(fs::exists(scenePath));

    renderlib::SceneMesh mesh;
    std::string err;
    REQUIRE(renderlib::parseObjScene(scenePath.string(), mesh, err));
    INFO(err);

    REQUIRE(mesh.vertices.size() > 1000);
    REQUIRE(mesh.subMeshes.size() == 5);
    REQUIRE(mesh.paintSlotCount == 5);

    std::set<std::string> names;
    std::set<int> slots;
    bool foundSphereTexture = false;
    for (const auto& sm : mesh.subMeshes) {
        names.insert(sm.objectName);
        slots.insert(sm.paintSlot);
        const auto& mat = mesh.materials[static_cast<size_t>(sm.materialIndex)];
        if (mat.name == "Material.001") {
            REQUIRE(fs::exists(mat.texturePath));
            foundSphereTexture = true;
        }
    }

    REQUIRE(names == std::set<std::string>{"Suzanne", "Suzanne.001", "Cube", "Cone", "Torus"});
    REQUIRE(slots == std::set<int>{0, 1, 2, 3, 4});
    REQUIRE(foundSphereTexture);
}

TEST_CASE("SubwayRenderer renders Blinn-Phong scene and splats UV paint into PaintAtlas", "[renderlib][gl]") {
    renderlib::GLContext ctx;
    std::string err;
    if (!ctx.init(256, 256, "utest_renderlib", false, err)) {
        SUCCEED("Skipping GL integration test without display: " + err);
        return;
    }

    const fs::path scenePath = fs::path(STARTERCODE_SOURCE_DIR) / "renderlib" / "MainScene" / "coremodels.mtl.obj";
    const fs::path shaderDir = fs::path(STARTERCODE_SOURCE_DIR) / "renderlib" / "shaders";

    renderlib::SubwayRenderer renderer;
    REQUIRE(renderer.init(256, 256, shaderDir.string(), err));
    REQUIRE(renderer.loadScene(scenePath.string(), err));

    renderer.renderFrame();
    std::vector<uint8_t> beforeRgba;
    renderer.readColorPixelsTopDown(beforeRgba);
    REQUIRE(beforeRgba.size() == 256u * 256u * 4u);

    // Splat Amber and Teal ink onto the centered MainScene geometry.
    renderer.splatInk(glm::vec2(115.0f, 128.0f), 40.0f, true);
    renderer.splatInk(glm::vec2(141.0f, 128.0f), 40.0f, false);
    renderer.renderFrame();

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
    renderer.renderFrame();
    std::vector<uint8_t> resetRgba;
    renderer.readColorPixelsTopDown(resetRgba);
    REQUIRE(resetRgba == beforeRgba);
}
