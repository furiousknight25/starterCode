#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#undef STB_IMAGE_IMPLEMENTATION

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>

#include "png++/png.hpp"
#include "renderlib/GLContext.hpp"
#include "renderlib/SubwayRenderer.hpp"

namespace fs = std::filesystem;

namespace {

constexpr int kDefaultSize = 1080;

std::string resolveExistingPath(const std::string& relPath, const std::string& sourceRoot) {
    if (fs::exists(relPath)) {
        return relPath;
    }
    fs::path fromSrc = fs::path(sourceRoot) / relPath;
    if (fs::exists(fromSrc)) {
        return fromSrc.string();
    }
    return relPath;
}

bool writeRgbaPng(const std::string& path, const std::vector<uint8_t>& rgba, int w, int h) {
    if (rgba.size() != static_cast<size_t>(w) * static_cast<size_t>(h) * 4) {
        return false;
    }
    png::image<png::rgba_pixel> img(static_cast<png::uint_32>(w), static_cast<png::uint_32>(h));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t idx = (static_cast<size_t>(y) * w + x) * 4;
            img[y][x] = png::rgba_pixel(rgba[idx + 0], rgba[idx + 1], rgba[idx + 2], rgba[idx + 3]);
        }
    }
    img.write(path);
    return true;
}

struct CameraPreset {
    glm::vec3 pos;
    glm::vec3 target;
    float fov;
};

} // namespace

int main(int argc, char* argv[]) {
#ifdef STARTERCODE_SOURCE_DIR
    const std::string sourceRoot = STARTERCODE_SOURCE_DIR;
#else
    const std::string sourceRoot = ".";
#endif

    std::string subwayPath = resolveExistingPath("OpenGL/subway.obj", sourceRoot);
    std::string shaderDir = resolveExistingPath("renderlib/shaders", sourceRoot);
#ifdef RENDERLIB_DEFAULT_SHADER_DIR
    if (!fs::exists(shaderDir)) {
        shaderDir = RENDERLIB_DEFAULT_SHADER_DIR;
    }
#endif

    std::string dumpFramePath;
    std::string dumpScorePath;
    std::string animClipName;
    int previewLevelIdx = 0;
    float animTimeSec = 0.0f;
    int renderSize = kDefaultSize;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--subway" && i + 1 < argc) {
            subwayPath = argv[++i];
        } else if (arg == "--size" && i + 1 < argc) {
            renderSize = std::max(128, std::stoi(argv[++i]));
        } else if (arg == "--dump-frame" && i + 1 < argc) {
            dumpFramePath = argv[++i];
        } else if (arg == "--dump-score" && i + 1 < argc) {
            dumpScorePath = argv[++i];
        } else if (arg == "--level" && i + 1 < argc) {
            previewLevelIdx = std::max(0, std::stoi(argv[++i]));
        } else if (arg == "--anim" && i + 1 < argc) {
            animClipName = argv[++i];
        } else if (arg == "--anim-time" && i + 1 < argc) {
            animTimeSec = std::max(0.0f, std::stof(argv[++i]));
        }
    }

    const bool offscreenMode = !dumpFramePath.empty() || !dumpScorePath.empty();

    renderlib::GLContext ctx;
    std::string err;
    if (!ctx.init(renderSize, renderSize, "Counter-Effects Subway OpenGL Debug (1080x1080)", !offscreenMode, err)) {
        std::cerr << "[subwayDebug] GLContext init failed: " << err << std::endl;
        return 1;
    }

    renderlib::SubwayRenderer renderer;
    if (!renderer.init(renderSize, renderSize, shaderDir, err)) {
        std::cerr << "[subwayDebug] Renderer init failed: " << err << std::endl;
        return 1;
    }

    if (!renderer.loadSubwayScene(subwayPath, err)) {
        std::cerr << "[subwayDebug] Failed to load subway scene: " << err << std::endl;
        return 1;
    }
    std::cout << "[subwayDebug] Loaded " << subwayPath
              << " (" << renderer.getObjectNames().size() << " objects)" << std::endl;

    // Default prop group visibility for preview: isolate selected LEVELS subset (0 = levels_1).
    const std::vector<std::vector<std::string>> kPreviewLevelSets = {
        {"Plane.012", "Cylinder.007", "Cube.015", "Cylinder.010", "Plane.013", "Plane.038", "Cube.016", "Plane.039"},
        {"Plane.040", "Cylinder.011", "Cube.017", "Cube.019", "Cube.020", "Plane.041", "Cube.023", "Plane.042"},
        {"Plane.043", "Cylinder.012", "Cube.024", "Cube.025", "Cube.026", "Cube.027", "Cube.056", "Cube.057", "Cube.058", "Cube.059", "Cube.060", "Cube.061", "Cube.062", "Cube.063", "Cylinder.013", "Cylinder.014"},
        {"Plane.044", "Cylinder.015", "Cube.064", "Plane.045", "Cylinder.016", "Cube.065", "Plane.046", "Cylinder.017", "Cube.066", "Plane.047"}
    };
    const size_t activeLevelIdx = static_cast<size_t>(previewLevelIdx) % kPreviewLevelSets.size();
    for (size_t li = 0; li < kPreviewLevelSets.size(); ++li) {
        const bool active = (li == activeLevelIdx);
        for (const std::string& objName : kPreviewLevelSets[li]) {
            renderer.setObjectPaintable(objName, false);
            renderer.setObjectForegroundProp(objName, true);
            renderer.setObjectVisible(objName, active);
        }
    }

    renderer.setObjectPaintable("GLASS", true);
    static const char* const kBehindGlass[] = {
        "Cube.007", "Cube.008", "Cube.009", "Cube.014", "Cube.018", "Cube.021",
        "Cube.029", "Cube.030", "Cube.031", "Cube.032", "Cube.033", "Cube.034",
        "Cube.035", "Cube.039", "Cube.040", "Cube.041", "Cube.042", "Cube.054",
        "Cylinder.003", "Cylinder.004", "Cylinder.005", "Paint_Layer_1", "Paint_Layer_6",
        "Plane.003", "Plane.007", "Plane.008", "Plane.009", "Plane.010", "Plane.011",
        "Plane.014", "Plane.018", "eyegraff", "garagedoor"
    };
    for (const char* objName : kBehindGlass) {
        renderer.setObjectPaintable(objName, false);
    }

    const auto& camHint = renderer.sceneCameraHint();
    const CameraPreset kStationPreset = camHint.valid
        ? CameraPreset{camHint.position, camHint.target, camHint.fovDeg}
        : CameraPreset{glm::vec3(7.36f, 5.63f, 5.25f), glm::vec3(-8.5f, 5.63f, 5.25f), 61.045f};
    const CameraPreset kLowerShopPreset{
        kStationPreset.pos - glm::vec3(0.0f, 12.0f, 0.0f),
        kStationPreset.target - glm::vec3(0.0f, 12.0f, 0.0f),
        kStationPreset.fov};

    int camMode = 0; // 0 = Station Arena, 1 = Lower Underground Shop Pan, 2 = Free Camera
    glm::vec3 curCamPos = kStationPreset.pos;
    glm::vec3 curCamTarget = kStationPreset.target;
    float curCamFov = kStationPreset.fov;

    // Free camera spherical look angles
    float yawDeg = 180.0f;
    float pitchDeg = -3.0f;

    float brushRadius = 36.0f;
    bool doorsVisible = true;
    size_t clipCursor = 0;

    renderer.setCamera(curCamPos, curCamTarget, curCamFov);
    if (!animClipName.empty()) {
        if (renderer.playAnimation(animClipName, false)) {
            renderer.advanceAnimation(animTimeSec);
        } else {
            std::cerr << "[subwayDebug] Animation clip not found: " << animClipName << std::endl;
        }
    }

    if (offscreenMode) {
        // Render initial frame for Z-prepass, splat test White & Black ink, then capture outputs.
        renderer.renderFrame(0.0f);
        renderer.splatInk(glm::vec2(renderSize * 0.36f, renderSize * 0.50f), 65.0f, true);
        renderer.splatInk(glm::vec2(renderSize * 0.64f, renderSize * 0.50f), 65.0f, false);
        renderer.renderFrame(0.25f);

        int whitePx = 0, blackPx = 0;
        std::vector<uint8_t> scoreRgba;
        renderer.computeInkCounts(whitePx, blackPx, dumpScorePath.empty() ? nullptr : &scoreRgba);
        std::cout << "[subwayDebug] Offscreen score tally -> White: " << whitePx
                  << " | Black: " << blackPx << std::endl;

        if (!dumpFramePath.empty()) {
            std::vector<uint8_t> frameRgba;
            renderer.readDisplayPixelsSync(frameRgba);
            writeRgbaPng(dumpFramePath, frameRgba, renderSize, renderSize);
            std::cout << "[subwayDebug] Wrote frame dump: " << dumpFramePath << std::endl;
        }
        if (!dumpScorePath.empty()) {
            writeRgbaPng(dumpScorePath, scoreRgba,
                         renderlib::SubwayRenderer::kScoreWidth,
                         renderlib::SubwayRenderer::kScoreHeight);
            std::cout << "[subwayDebug] Wrote score mask dump: " << dumpScorePath << std::endl;
        }
        return 0;
    }

    std::cout << "\n=== subwayDebug Controls (" << renderSize << "x" << renderSize << ") ===\n"
              << "  Left Mouse Drag/Click : Splat WHITE ink\n"
              << "  Right Mouse Drag/Click: Splat BLACK ink\n"
              << "  [ / ]                 : Shrink / Grow ink brush\n"
              << "  1 / 2 / 3 / 4         : View Lit / ScoreMask / PaintAtlas / Depth\n"
              << "  C                     : Cycle Camera (Station -> Lower Shop Pan -> FreeCam)\n"
              << "  O                     : Toggle Orthographic / Perspective projection\n"
              << "  N / L                 : Play next exported rig clip / Reset rest pose\n"
              << "  WASD + Q/E + Arrows   : Move & look in FreeCam mode\n"
              << "  H                     : Toggle train doors (doorl*) visibility\n"
              << "  T                     : Toggle GL_NEAREST / GL_LINEAR texture filter\n"
              << "  P                     : Print ink counts + FPS stats\n"
              << "  R                     : Reset ink\n"
              << "  ESC                   : Exit\n" << std::endl;

    GLFWwindow* win = ctx.window();
    auto keyJustPressed = [win](int key, bool& prev) -> bool {
        const bool down = (glfwGetKey(win, key) == GLFW_PRESS);
        const bool fired = down && !prev;
        prev = down;
        return fired;
    };

    bool prevC = false, prevH = false, prevT = false, prevP = false, prevR = false, prevO = false;
    bool prevN = false, prevL = false;
    bool prev1 = false, prev2 = false, prev3 = false, prev4 = false;

    double lastTime = glfwGetTime();
    double fpsTimer = 0.0;
    int fpsFrames = 0;

    while (!ctx.shouldClose()) {
        const double now = glfwGetTime();
        const float dt = static_cast<float>(std::min(0.05, now - lastTime));
        lastTime = now;

        ctx.pollEvents();

        if (glfwGetKey(win, GLFW_KEY_ESCAPE) == GLFW_PRESS) {
            glfwSetWindowShouldClose(win, GLFW_TRUE);
        }

        if (keyJustPressed(GLFW_KEY_1, prev1)) renderer.setDebugViewMode(renderlib::DebugViewMode::LitDisplay);
        if (keyJustPressed(GLFW_KEY_2, prev2)) renderer.setDebugViewMode(renderlib::DebugViewMode::ScoreMask);
        if (keyJustPressed(GLFW_KEY_3, prev3)) renderer.setDebugViewMode(renderlib::DebugViewMode::PaintAtlas);
        if (keyJustPressed(GLFW_KEY_4, prev4)) renderer.setDebugViewMode(renderlib::DebugViewMode::DepthBuffer);

        if (keyJustPressed(GLFW_KEY_C, prevC)) {
            camMode = (camMode + 1) % 3;
            std::cout << "[Camera] Mode -> "
                      << (camMode == 0 ? "Station View" : (camMode == 1 ? "Lower Underground Shop Pan" : "FreeCam"))
                      << std::endl;
        }
        if (keyJustPressed(GLFW_KEY_N, prevN)) {
            const auto clips = renderer.animationClipNames();
            if (!clips.empty()) {
                const std::string& clip = clips[clipCursor % clips.size()];
                ++clipCursor;
                renderer.playAnimation(clip, false);
                std::cout << "[Anim] Playing clip: " << clip << std::endl;
            } else {
                std::cout << "[Anim] No exported clips in subway_rig.json" << std::endl;
            }
        }
        if (keyJustPressed(GLFW_KEY_L, prevL)) {
            renderer.resetAnimationPose();
            std::cout << "[Anim] Reset pose" << std::endl;
        }
        if (keyJustPressed(GLFW_KEY_O, prevO)) {
            const bool nextOrtho = !renderer.isOrthographic();
            renderer.setOrthographic(nextOrtho);
            std::cout << "[Projection] " << (nextOrtho ? "Orthographic" : "Perspective") << std::endl;
        }

        if (keyJustPressed(GLFW_KEY_H, prevH)) {
            doorsVisible = !doorsVisible;
            renderer.setObjectVisible("doorl", doorsVisible);
            renderer.setObjectVisible("doorr", doorsVisible);
            renderer.setObjectVisible("leftdoor", doorsVisible);
            renderer.setObjectVisible("rightdoor", doorsVisible);
            renderer.setObjectVisible("doorl.001", doorsVisible);
            renderer.setObjectVisible("doorl.002", doorsVisible);
            renderer.setObjectVisible("doorl.003", doorsVisible);
            std::cout << "[Subway] Doors visible = " << (doorsVisible ? "true" : "false") << std::endl;
        }

        if (keyJustPressed(GLFW_KEY_T, prevT)) {
            const bool nextNearest = !renderer.isTextureFilterNearest();
            renderer.setTextureFilterNearest(nextNearest);
            std::cout << "[TextureFilter] " << (nextNearest ? "GL_NEAREST" : "GL_LINEAR") << std::endl;
        }

        if (keyJustPressed(GLFW_KEY_R, prevR)) {
            renderer.resetInk();
            std::cout << "[Ink] Reset!" << std::endl;
        }

        if (glfwGetKey(win, GLFW_KEY_LEFT_BRACKET) == GLFW_PRESS) {
            brushRadius = std::max(6.0f, brushRadius - 60.0f * dt);
        }
        if (glfwGetKey(win, GLFW_KEY_RIGHT_BRACKET) == GLFW_PRESS) {
            brushRadius = std::min(160.0f, brushRadius + 60.0f * dt);
        }

        // Camera update
        if (camMode == 0 || camMode == 1) {
            const CameraPreset& goal = (camMode == 0) ? kStationPreset : kLowerShopPreset;
            const float blend = 1.0f - std::exp(-5.5f * dt);
            curCamPos = glm::mix(curCamPos, goal.pos, blend);
            curCamTarget = glm::mix(curCamTarget, goal.target, blend);
            curCamFov = glm::mix(curCamFov, goal.fov, blend);
        } else {
            const float lookSpeed = 85.0f * dt;
            if (glfwGetKey(win, GLFW_KEY_LEFT) == GLFW_PRESS) yawDeg += lookSpeed;
            if (glfwGetKey(win, GLFW_KEY_RIGHT) == GLFW_PRESS) yawDeg -= lookSpeed;
            if (glfwGetKey(win, GLFW_KEY_UP) == GLFW_PRESS) pitchDeg = std::min(80.0f, pitchDeg + lookSpeed);
            if (glfwGetKey(win, GLFW_KEY_DOWN) == GLFW_PRESS) pitchDeg = std::max(-80.0f, pitchDeg - lookSpeed);

            const float yawRad = glm::radians(yawDeg);
            const float pitchRad = glm::radians(pitchDeg);
            const glm::vec3 fwd(
                std::cos(pitchRad) * std::cos(yawRad),
                std::sin(pitchRad),
                std::cos(pitchRad) * std::sin(yawRad));
            const glm::vec3 right = glm::normalize(glm::cross(fwd, glm::vec3(0.0f, 1.0f, 0.0f)));
            const float moveSpeed = 7.5f * dt;
            if (glfwGetKey(win, GLFW_KEY_W) == GLFW_PRESS) curCamPos += fwd * moveSpeed;
            if (glfwGetKey(win, GLFW_KEY_S) == GLFW_PRESS) curCamPos -= fwd * moveSpeed;
            if (glfwGetKey(win, GLFW_KEY_D) == GLFW_PRESS) curCamPos += right * moveSpeed;
            if (glfwGetKey(win, GLFW_KEY_A) == GLFW_PRESS) curCamPos -= right * moveSpeed;
            if (glfwGetKey(win, GLFW_KEY_E) == GLFW_PRESS) curCamPos.y += moveSpeed;
            if (glfwGetKey(win, GLFW_KEY_Q) == GLFW_PRESS) curCamPos.y -= moveSpeed;
            curCamTarget = curCamPos + fwd * 8.0f;
        }
        renderer.setCamera(curCamPos, curCamTarget, curCamFov);

        // Mouse click/drag ink splats
        double mx = 0.0, my = 0.0;
        glfwGetCursorPos(win, &mx, &my);
        int winW = 1, winH = 1;
        glfwGetWindowSize(win, &winW, &winH);
        const float scaleX = static_cast<float>(renderSize) / static_cast<float>(std::max(1, winW));
        const float scaleY = static_cast<float>(renderSize) / static_cast<float>(std::max(1, winH));
        const glm::vec2 splatPos(static_cast<float>(mx) * scaleX, static_cast<float>(my) * scaleY);

        if (glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS) {
            renderer.splatInk(splatPos, brushRadius, true);
        }
        if (glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS) {
            renderer.splatInk(splatPos, brushRadius, false);
        }

        renderer.renderFrame(static_cast<float>(now));

        int fbW = 1, fbH = 1;
        glfwGetFramebufferSize(win, &fbW, &fbH);
        renderer.blitToDefaultFramebuffer(fbW, fbH);

        if (keyJustPressed(GLFW_KEY_P, prevP)) {
            int whitePx = 0, blackPx = 0;
            renderer.computeInkCounts(whitePx, blackPx, nullptr);
            std::cout << "[Score] White=" << whitePx << " Black=" << blackPx << std::endl;
        }

        ctx.swapBuffers();

        ++fpsFrames;
        fpsTimer += dt;
        if (fpsTimer >= 1.0) {
            const double avgMs = (fpsTimer / static_cast<double>(fpsFrames)) * 1000.0;
            std::cout << "[Perf] " << fpsFrames << " FPS (" << avgMs << " ms/frame)" << std::endl;
            fpsFrames = 0;
            fpsTimer = 0.0;
        }
    }

    return 0;
}
