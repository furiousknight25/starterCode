#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#undef STB_IMAGE_IMPLEMENTATION

#include <algorithm>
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
    fs::path fromSrc = fs::path(sourceRoot) / relPath;
    if (fs::exists(fromSrc)) {
        return fromSrc.string();
    }
    if (fs::exists(relPath)) {
        return relPath;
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

void directionToYawPitchDeg(const glm::vec3& dir, float& outYawDeg, float& outPitchDeg) {
    const glm::vec3 d = glm::normalize(dir);
    outPitchDeg = glm::degrees(std::asin(std::clamp(d.y, -0.99f, 0.99f)));
    outYawDeg = glm::degrees(std::atan2(d.z, d.x));
}

} // namespace

int main(int argc, char* argv[]) {
#ifdef STARTERCODE_SOURCE_DIR
    const std::string sourceRoot = STARTERCODE_SOURCE_DIR;
#else
    const std::string sourceRoot = ".";
#endif

    std::string scenePath = resolveExistingPath("renderlib/MainScene/coremodels.mtl.obj", sourceRoot);
    std::string shaderDir = resolveExistingPath("renderlib/shaders", sourceRoot);
#ifdef RENDERLIB_DEFAULT_SHADER_DIR
    if (!fs::exists(shaderDir)) {
        shaderDir = RENDERLIB_DEFAULT_SHADER_DIR;
    }
#endif

    std::string dumpFramePath;
    int renderSize = kDefaultSize;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if ((arg == "--scene" || arg == "--subway") && i + 1 < argc) {
            scenePath = argv[++i];
        } else if (arg == "--size" && i + 1 < argc) {
            renderSize = std::max(128, std::stoi(argv[++i]));
        } else if (arg == "--dump-frame" && i + 1 < argc) {
            dumpFramePath = argv[++i];
        }
    }

    const bool offscreenMode = !dumpFramePath.empty();

    renderlib::GLContext ctx;
    std::string err;
    if (!ctx.init(renderSize, renderSize, "Basic Blinn-Phong + UV Splat Demo", !offscreenMode, err)) {
        std::cerr << "[subwayDebug] GLContext init failed: " << err << std::endl;
        return 1;
    }

    renderlib::SubwayRenderer renderer;
    if (!renderer.init(renderSize, renderSize, shaderDir, err)) {
        std::cerr << "[subwayDebug] Renderer init failed: " << err << std::endl;
        return 1;
    }

    if (!renderer.loadScene(scenePath, err)) {
        std::cerr << "[subwayDebug] Failed to load scene: " << err << std::endl;
        return 1;
    }
    std::cout << "[subwayDebug] Loaded " << scenePath
              << " (" << renderer.subMeshCount() << " submeshes)" << std::endl;

    const glm::vec3 kDefaultCamPos = renderer.defaultCameraPos();
    const glm::vec3 kDefaultCamTarget = renderer.defaultCameraTarget();
    constexpr float kDefaultFov = 55.0f;

    glm::vec3 camPos = kDefaultCamPos;
    glm::vec3 camTarget = kDefaultCamTarget;
    bool freeCam = false;
    float yawDeg = -90.0f;
    float pitchDeg = 0.0f;
    directionToYawPitchDeg(camTarget - camPos, yawDeg, pitchDeg);
    float brushRadius = 36.0f;

    renderer.setCamera(camPos, camTarget, kDefaultFov);

    if (offscreenMode) {
        renderer.renderFrame();
        renderer.splatInk(glm::vec2(renderSize * 0.45f, renderSize * 0.50f), 75.0f, true);
        renderer.splatInk(glm::vec2(renderSize * 0.55f, renderSize * 0.50f), 75.0f, false);
        renderer.renderFrame();

        std::vector<uint8_t> frameRgba;
        renderer.readColorPixelsTopDown(frameRgba);
        writeRgbaPng(dumpFramePath, frameRgba, renderSize, renderSize);
        std::cout << "[subwayDebug] Wrote frame dump: " << dumpFramePath << std::endl;
        return 0;
    }

    std::cout << "\n=== Basic Lighting & UV Splat Controls (" << renderSize << "x" << renderSize << ") ===\n"
              << "  Left Mouse Drag/Click : Splat AMBER ink (Team A)\n"
              << "  Right Mouse Drag/Click: Splat TEAL ink (Team B)\n"
              << "  [ / ]                 : Shrink / Grow ink brush\n"
              << "  1 / 2 / 3             : View Lit Scene / 2D PaintAtlas / Depth Buffer\n"
              << "  C                     : Toggle Default View <-> FreeCam\n"
              << "  WASD + Q/E + Arrows   : Move & look in FreeCam mode\n"
              << "  L                     : Move single point light to camera position\n"
              << "  T                     : Toggle GL_NEAREST / GL_LINEAR texture filter\n"
              << "  R                     : Reset painted ink\n"
              << "  ESC                   : Exit\n" << std::endl;

    GLFWwindow* win = ctx.window();
    auto keyJustPressed = [win](int key, bool& prev) -> bool {
        const bool down = (glfwGetKey(win, key) == GLFW_PRESS);
        const bool fired = down && !prev;
        prev = down;
        return fired;
    };

    bool prevC = false, prevL = false, prevT = false, prevR = false;
    bool prev1 = false, prev2 = false, prev3 = false;

    double lastTime = glfwGetTime();
    while (!ctx.shouldClose()) {
        const double now = glfwGetTime();
        const float dt = static_cast<float>(std::min(0.05, now - lastTime));
        lastTime = now;

        ctx.pollEvents();

        if (glfwGetKey(win, GLFW_KEY_ESCAPE) == GLFW_PRESS) {
            glfwSetWindowShouldClose(win, GLFW_TRUE);
        }

        if (keyJustPressed(GLFW_KEY_1, prev1)) renderer.setDebugViewMode(renderlib::DebugViewMode::LitDisplay);
        if (keyJustPressed(GLFW_KEY_2, prev2)) renderer.setDebugViewMode(renderlib::DebugViewMode::PaintAtlas);
        if (keyJustPressed(GLFW_KEY_3, prev3)) renderer.setDebugViewMode(renderlib::DebugViewMode::DepthBuffer);

        if (keyJustPressed(GLFW_KEY_C, prevC)) {
            freeCam = !freeCam;
            if (freeCam) {
                directionToYawPitchDeg(camTarget - camPos, yawDeg, pitchDeg);
            }
            std::cout << "[Camera] " << (freeCam ? "FreeCam" : "Default Preset") << std::endl;
        }
        if (keyJustPressed(GLFW_KEY_L, prevL)) {
            renderer.setLight(camPos, glm::vec3(1.45f, 1.38f, 1.28f), glm::vec3(0.32f, 0.34f, 0.38f));
            std::cout << "[Light] Moved light to camera (" << camPos.x << ", " << camPos.y << ", " << camPos.z << ")\n";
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

        if (!freeCam) {
            const float blend = 1.0f - std::exp(-5.5f * dt);
            camPos = glm::mix(camPos, kDefaultCamPos, blend);
            camTarget = glm::mix(camTarget, kDefaultCamTarget, blend);
        } else {
            const float lookSpeed = 85.0f * dt;
            if (glfwGetKey(win, GLFW_KEY_LEFT) == GLFW_PRESS) yawDeg -= lookSpeed;
            if (glfwGetKey(win, GLFW_KEY_RIGHT) == GLFW_PRESS) yawDeg += lookSpeed;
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
            if (glfwGetKey(win, GLFW_KEY_W) == GLFW_PRESS) camPos += fwd * moveSpeed;
            if (glfwGetKey(win, GLFW_KEY_S) == GLFW_PRESS) camPos -= fwd * moveSpeed;
            if (glfwGetKey(win, GLFW_KEY_D) == GLFW_PRESS) camPos += right * moveSpeed;
            if (glfwGetKey(win, GLFW_KEY_A) == GLFW_PRESS) camPos -= right * moveSpeed;
            if (glfwGetKey(win, GLFW_KEY_E) == GLFW_PRESS) camPos.y += moveSpeed;
            if (glfwGetKey(win, GLFW_KEY_Q) == GLFW_PRESS) camPos.y -= moveSpeed;
            camTarget = camPos + fwd * 8.0f;
        }
        renderer.setCamera(camPos, camTarget, kDefaultFov);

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

        renderer.renderFrame();

        int fbW = 1, fbH = 1;
        glfwGetFramebufferSize(win, &fbW, &fbH);
        renderer.blitToDefaultFramebuffer(fbW, fbH);
        ctx.swapBuffers();
    }

    return 0;
}
