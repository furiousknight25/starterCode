#pragma once

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include "renderlib/GLContext.hpp"
#include "renderlib/SubwayRenderer.hpp"

namespace counter_effects {

class GLRenderBridge : public godot::Node {
    GDCLASS(GLRenderBridge, godot::Node)

public:
    GLRenderBridge() = default;
    ~GLRenderBridge() override;

    bool init_renderer(int width = 1080,
                       int height = 1080,
                       const godot::String& subway_obj_path = "",
                       const godot::String& shader_dir = "");
    void shutdown();
    bool is_initialized() const { return m_initialized; }
    godot::String get_last_error() const { return m_lastError; }

    bool load_scene(const godot::String& obj_path);

    godot::Ref<godot::ImageTexture> render_frame(double time_seconds);
    godot::Ref<godot::ImageTexture> get_texture() const { return m_outputTexture; }
    godot::Ref<godot::Image> get_image() const { return m_outputImage; }

    bool set_object_visible(const godot::String& object_name, bool visible);
    bool set_object_paintable(const godot::String& object_name, bool paintable);
    bool set_object_foreground_prop(const godot::String& object_name, bool enabled);
    godot::PackedStringArray get_object_names() const;

    void set_camera(const godot::Vector3& pos, const godot::Vector3& target, double fov_deg);
    void set_ortho_camera(const godot::Vector3& pos, const godot::Vector3& target, double ortho_half_height);
    void set_orthographic(bool enabled, double explicit_half_height = -1.0);
    bool is_orthographic() const;
    void set_calibrated_2d_camera(double fov_deg = 50.0, const godot::Vector3& world_offset = godot::Vector3());
    void set_camera_shake(const godot::Vector2& offset_2d, double roll_rad);

    void splat_ink(const godot::Vector2& screen_pos_top_left, double radius_px, bool is_white);
    void reset_ink();
    bool seed_ink_from_image(const godot::Ref<godot::Image>& image);

    godot::Dictionary get_ink_counts();
    godot::Ref<godot::Image> get_score_mask_image();

    void set_texture_filter_nearest(bool nearest);
    void set_debug_view_mode(int mode);
    void set_invert_sweep(double progress);
    double get_invert_sweep() const;

    bool play_scene_animation(const godot::String& clip_name, bool loop = false);
    void stop_scene_animation();
    void reset_scene_pose();
    bool is_scene_animation_playing() const;
    double get_scene_animation_duration(const godot::String& clip_name) const;
    godot::PackedStringArray get_scene_animation_names() const;

protected:
    static void _bind_methods();

private:
    std::string resolve_asset_path(const godot::String& requested, const char* default_rel) const;
    void allocate_output_buffers(int width, int height);
    void set_error(const std::string& err);

    std::unique_ptr<renderlib::GLContext> m_ctx;
    std::unique_ptr<renderlib::SubwayRenderer> m_renderer;
    bool m_initialized = false;
    godot::String m_lastError;

    godot::PackedByteArray m_pixelBuffers[2];
    int m_pixelBufferIndex = 0;
    godot::Ref<godot::Image> m_outputImage;
    godot::Ref<godot::ImageTexture> m_outputTexture;
};

namespace detail {

inline std::string to_std_string(const godot::String& s) {
    godot::CharString utf8 = s.utf8();
    return std::string(utf8.get_data() ? utf8.get_data() : "");
}

inline godot::String to_godot_string(const std::string& s) {
    return godot::String::utf8(s.c_str());
}

} // namespace detail

inline GLRenderBridge::~GLRenderBridge() {
    shutdown();
}

inline void GLRenderBridge::set_error(const std::string& err) {
    m_lastError = detail::to_godot_string(err);
    godot::UtilityFunctions::push_warning("[GLRenderBridge] ", m_lastError);
}

inline std::string GLRenderBridge::resolve_asset_path(const godot::String& requested, const char* default_rel) const {
    auto globalize = [](const godot::String& gp) -> std::string {
        if (auto* ps = godot::ProjectSettings::get_singleton()) {
            return detail::to_std_string(ps->globalize_path(gp));
        }
        return detail::to_std_string(gp);
    };

    if (!requested.is_empty()) {
        return globalize(requested);
    }

    godot::String res_candidate = godot::String("res://") + default_rel;
    std::string res_path = globalize(res_candidate);
    if (std::filesystem::exists(res_path)) {
        return res_path;
    }

    if (auto* os = godot::OS::get_singleton()) {
        const std::string exe_dir = detail::to_std_string(os->get_executable_path().get_base_dir());
        if (!exe_dir.empty()) {
            std::filesystem::path exe_candidate = std::filesystem::path(exe_dir) / default_rel;
            if (std::filesystem::exists(exe_candidate)) {
                return exe_candidate.string();
            }
        }
    }

#ifdef STARTERCODE_SOURCE_DIR
    std::filesystem::path starter_path = std::filesystem::path(STARTERCODE_SOURCE_DIR) / default_rel;
    if (std::filesystem::exists(starter_path)) {
        return starter_path.string();
    }
#endif
    return res_path;
}

inline void GLRenderBridge::allocate_output_buffers(int width, int height) {
    const int64_t byte_count = static_cast<int64_t>(width) * height * 4;
    for (int i = 0; i < 2; ++i) {
        m_pixelBuffers[i].resize(byte_count);
        std::memset(m_pixelBuffers[i].ptrw(), 0, static_cast<size_t>(byte_count));
    }

    m_outputImage = godot::Image::create_from_data(width, height, false, godot::Image::FORMAT_RGBA8, m_pixelBuffers[0]);
    m_pixelBufferIndex = 1;
    if (m_outputTexture.is_null()) {
        m_outputTexture = godot::ImageTexture::create_from_image(m_outputImage);
    } else {
        m_outputTexture->set_image(m_outputImage);
    }
}

inline bool GLRenderBridge::init_renderer(int width,
                                          int height,
                                          const godot::String& subway_obj_path,
                                          const godot::String& shader_dir) {
    shutdown();

    if (width <= 0 || height <= 0) {
        set_error("Invalid renderer dimensions");
        return false;
    }

    const std::string resolved_shaders = resolve_asset_path(shader_dir, "renderlib/shaders");
    const std::string resolved_subway = resolve_asset_path(subway_obj_path, "OpenGL/subway.obj");

    m_ctx = std::make_unique<renderlib::GLContext>();
    std::string err;
    if (!m_ctx->init(width, height, "Counter-Effects Offscreen GL", false, err)) {
        set_error(err);
        m_ctx.reset();
        return false;
    }

    m_renderer = std::make_unique<renderlib::SubwayRenderer>();
    if (!m_renderer->init(width, height, resolved_shaders, err)) {
        set_error(err);
        shutdown();
        return false;
    }

    if (std::filesystem::exists(resolved_subway)) {
        if (!m_renderer->loadSubwayScene(resolved_subway, err)) {
            set_error("loadSubwayScene failed: " + err);
            shutdown();
            return false;
        }
    } else {
        set_error("Subway OBJ not found: " + resolved_subway);
        shutdown();
        return false;
    }

    const auto& camHint = m_renderer->sceneCameraHint();
    if (camHint.valid) {
        m_renderer->setOrthographic(camHint.orthographic);
        m_renderer->setCamera(camHint.position, camHint.target, camHint.fovDeg);
    } else {
        m_renderer->setCamera(glm::vec3(7.36f, 5.63f, 5.25f), glm::vec3(-8.5f, 5.63f, 5.25f), 61.045f);
    }
    allocate_output_buffers(width, height);
    m_initialized = true;
    m_lastError = "";
    return true;
}

inline void GLRenderBridge::shutdown() {
    if (m_ctx && m_ctx->isValid()) {
        m_ctx->makeCurrent();
        m_renderer.reset();
        m_ctx->shutdown();
    } else {
        m_renderer.reset();
    }
    m_ctx.reset();
    m_initialized = false;
}

inline bool GLRenderBridge::load_scene(const godot::String& obj_path) {
    if (!m_initialized || !m_renderer || !m_ctx) {
        return false;
    }
    m_ctx->makeCurrent();
    std::string err;
    const std::string resolved = resolve_asset_path(obj_path, "OpenGL/subway.obj");
    if (!m_renderer->loadSubwayScene(resolved, err)) {
        set_error(err);
        return false;
    }
    return true;
}

inline godot::Ref<godot::ImageTexture> GLRenderBridge::render_frame(double time_seconds) {
    if (!m_initialized || !m_renderer || !m_ctx) {
        return godot::Ref<godot::ImageTexture>();
    }
    m_ctx->makeCurrent();
    m_renderer->renderFrame(static_cast<float>(time_seconds));

    const int w = m_renderer->width();
    const int h = m_renderer->height();
    const size_t expected = static_cast<size_t>(w) * static_cast<size_t>(h) * 4;
    if (m_pixelBuffers[0].size() != static_cast<int64_t>(expected)) {
        allocate_output_buffers(w, h);
    }

    godot::PackedByteArray& dst = m_pixelBuffers[m_pixelBufferIndex];
    if (m_renderer->readDisplayPixelsDirect(dst.ptrw(), expected)) {
        m_outputImage->set_data(w, h, false, godot::Image::FORMAT_RGBA8, dst);
        m_outputTexture->update(m_outputImage);
        m_pixelBufferIndex = 1 - m_pixelBufferIndex;
    }
    return m_outputTexture;
}

inline bool GLRenderBridge::set_object_visible(const godot::String& object_name, bool visible) {
    if (!m_initialized || !m_renderer) {
        return false;
    }
    return m_renderer->setObjectVisible(detail::to_std_string(object_name), visible);
}

inline bool GLRenderBridge::set_object_paintable(const godot::String& object_name, bool paintable) {
    if (!m_initialized || !m_renderer) {
        return false;
    }
    return m_renderer->setObjectPaintable(detail::to_std_string(object_name), paintable);
}

inline bool GLRenderBridge::set_object_foreground_prop(const godot::String& object_name, bool enabled) {
    if (!m_initialized || !m_renderer) {
        return false;
    }
    return m_renderer->setObjectForegroundProp(detail::to_std_string(object_name), enabled);
}

inline godot::PackedStringArray GLRenderBridge::get_object_names() const {
    godot::PackedStringArray out;
    if (!m_initialized || !m_renderer) {
        return out;
    }
    for (const auto& name : m_renderer->getObjectNames()) {
        out.push_back(detail::to_godot_string(name));
    }
    return out;
}

inline void GLRenderBridge::set_camera(const godot::Vector3& pos, const godot::Vector3& target, double fov_deg) {
    if (!m_initialized || !m_renderer) {
        return;
    }
    m_renderer->setCamera(glm::vec3(pos.x, pos.y, pos.z),
                          glm::vec3(target.x, target.y, target.z),
                          static_cast<float>(fov_deg));
}

inline void GLRenderBridge::set_ortho_camera(const godot::Vector3& pos,
                                             const godot::Vector3& target,
                                             double ortho_half_height) {
    if (!m_initialized || !m_renderer) {
        return;
    }
    m_renderer->setOrthoCamera(glm::vec3(pos.x, pos.y, pos.z),
                               glm::vec3(target.x, target.y, target.z),
                               static_cast<float>(ortho_half_height));
}

inline void GLRenderBridge::set_orthographic(bool enabled, double explicit_half_height) {
    if (!m_initialized || !m_renderer) {
        return;
    }
    m_renderer->setOrthographic(enabled, static_cast<float>(explicit_half_height));
}

inline bool GLRenderBridge::is_orthographic() const {
    return (m_initialized && m_renderer) ? m_renderer->isOrthographic() : true;
}

inline void GLRenderBridge::set_calibrated_2d_camera(double fov_deg, const godot::Vector3& world_offset) {
    if (!m_initialized || !m_renderer) {
        return;
    }
    m_renderer->setCalibrated2DCamera(static_cast<float>(fov_deg),
                                      glm::vec3(world_offset.x, world_offset.y, world_offset.z));
}

inline void GLRenderBridge::set_camera_shake(const godot::Vector2& offset_2d, double roll_rad) {
    if (!m_initialized || !m_renderer) {
        return;
    }
    m_renderer->setCameraShake(glm::vec2(offset_2d.x, offset_2d.y), static_cast<float>(roll_rad));
}

inline void GLRenderBridge::splat_ink(const godot::Vector2& screen_pos_top_left, double radius_px, bool is_white) {
    if (!m_initialized || !m_renderer) {
        return;
    }
    m_renderer->splatInk(glm::vec2(screen_pos_top_left.x, screen_pos_top_left.y),
                         static_cast<float>(radius_px),
                         is_white);
}

inline void GLRenderBridge::reset_ink() {
    if (!m_initialized || !m_renderer || !m_ctx) {
        return;
    }
    m_ctx->makeCurrent();
    m_renderer->resetInk();
}

inline bool GLRenderBridge::seed_ink_from_image(const godot::Ref<godot::Image>& image) {
    if (!m_initialized || !m_renderer || !m_ctx || image.is_null() || image->is_empty()) {
        return false;
    }
    m_ctx->makeCurrent();
    godot::Ref<godot::Image> src = image->duplicate();
    if (src->get_format() != godot::Image::FORMAT_RGBA8) {
        src->convert(godot::Image::FORMAT_RGBA8);
    }
    godot::PackedByteArray data = src->get_data();
    std::string err;
    if (!m_renderer->seedInkFromImage(data.ptr(), src->get_width(), src->get_height(), err)) {
        set_error(err);
        return false;
    }
    return true;
}

inline godot::Dictionary GLRenderBridge::get_ink_counts() {
    godot::Dictionary res;
    res["white"] = 0;
    res["black"] = 0;
    if (!m_initialized || !m_renderer || !m_ctx) {
        return res;
    }
    m_ctx->makeCurrent();
    int white_px = 0;
    int black_px = 0;
    m_renderer->computeInkCounts(white_px, black_px, nullptr);
    res["white"] = white_px;
    res["black"] = black_px;
    return res;
}

inline godot::Ref<godot::Image> GLRenderBridge::get_score_mask_image() {
    if (!m_initialized || !m_renderer || !m_ctx) {
        return godot::Ref<godot::Image>();
    }
    m_ctx->makeCurrent();
    int white_px = 0;
    int black_px = 0;
    std::vector<uint8_t> rgba;
    m_renderer->computeInkCounts(white_px, black_px, &rgba);
    if (rgba.empty()) {
        return godot::Ref<godot::Image>();
    }
    godot::PackedByteArray bytes;
    bytes.resize(static_cast<int64_t>(rgba.size()));
    std::memcpy(bytes.ptrw(), rgba.data(), rgba.size());
    return godot::Image::create_from_data(renderlib::SubwayRenderer::kScoreWidth,
                                          renderlib::SubwayRenderer::kScoreHeight,
                                          false,
                                          godot::Image::FORMAT_RGBA8,
                                          bytes);
}

inline void GLRenderBridge::set_texture_filter_nearest(bool nearest) {
    if (!m_initialized || !m_renderer || !m_ctx) {
        return;
    }
    m_ctx->makeCurrent();
    m_renderer->setTextureFilterNearest(nearest);
}

inline void GLRenderBridge::set_debug_view_mode(int mode) {
    if (!m_initialized || !m_renderer) {
        return;
    }
    const int clamped = (mode < 0) ? 0 : (mode > 3 ? 3 : mode);
    m_renderer->setDebugViewMode(static_cast<renderlib::DebugViewMode>(clamped));
}

inline void GLRenderBridge::set_invert_sweep(double progress) {
    if (!m_initialized || !m_renderer) {
        return;
    }
    m_renderer->setInvertSweep(static_cast<float>(progress));
}

inline double GLRenderBridge::get_invert_sweep() const {
    if (!m_initialized || !m_renderer) {
        return 0.0;
    }
    return static_cast<double>(m_renderer->invertSweep());
}

inline bool GLRenderBridge::play_scene_animation(const godot::String& clip_name, bool loop) {
    if (!m_initialized || !m_renderer) {
        return false;
    }
    return m_renderer->playAnimation(detail::to_std_string(clip_name), loop);
}

inline void GLRenderBridge::stop_scene_animation() {
    if (!m_initialized || !m_renderer) {
        return;
    }
    m_renderer->stopAnimation();
}

inline void GLRenderBridge::reset_scene_pose() {
    if (!m_initialized || !m_renderer) {
        return;
    }
    m_renderer->resetAnimationPose();
}

inline bool GLRenderBridge::is_scene_animation_playing() const {
    return m_initialized && m_renderer && m_renderer->isAnimationPlaying();
}

inline double GLRenderBridge::get_scene_animation_duration(const godot::String& clip_name) const {
    if (!m_initialized || !m_renderer) {
        return 0.0;
    }
    return static_cast<double>(m_renderer->animationDuration(detail::to_std_string(clip_name)));
}

inline godot::PackedStringArray GLRenderBridge::get_scene_animation_names() const {
    godot::PackedStringArray out;
    if (!m_initialized || !m_renderer) {
        return out;
    }
    for (const auto& name : m_renderer->animationClipNames()) {
        out.push_back(detail::to_godot_string(name));
    }
    return out;
}

inline void GLRenderBridge::_bind_methods() {
    using namespace godot;
    ClassDB::bind_method(
        D_METHOD("init_renderer", "width", "height", "subway_obj_path", "shader_dir"),
        &GLRenderBridge::init_renderer,
        DEFVAL(1080), DEFVAL(1080), DEFVAL(String("")), DEFVAL(String("")));
    ClassDB::bind_method(D_METHOD("shutdown"), &GLRenderBridge::shutdown);
    ClassDB::bind_method(D_METHOD("is_initialized"), &GLRenderBridge::is_initialized);
    ClassDB::bind_method(D_METHOD("get_last_error"), &GLRenderBridge::get_last_error);

    ClassDB::bind_method(D_METHOD("load_scene", "obj_path"), &GLRenderBridge::load_scene);
    ClassDB::bind_method(D_METHOD("render_frame", "time_seconds"), &GLRenderBridge::render_frame);
    ClassDB::bind_method(D_METHOD("get_texture"), &GLRenderBridge::get_texture);
    ClassDB::bind_method(D_METHOD("get_image"), &GLRenderBridge::get_image);

    ClassDB::bind_method(D_METHOD("set_object_visible", "object_name", "visible"), &GLRenderBridge::set_object_visible);
    ClassDB::bind_method(D_METHOD("set_object_paintable", "object_name", "paintable"), &GLRenderBridge::set_object_paintable);
    ClassDB::bind_method(D_METHOD("set_object_foreground_prop", "object_name", "enabled"), &GLRenderBridge::set_object_foreground_prop);
    ClassDB::bind_method(D_METHOD("get_object_names"), &GLRenderBridge::get_object_names);

    ClassDB::bind_method(D_METHOD("set_camera", "pos", "target", "fov_deg"), &GLRenderBridge::set_camera);
    ClassDB::bind_method(D_METHOD("set_ortho_camera", "pos", "target", "ortho_half_height"), &GLRenderBridge::set_ortho_camera);
    ClassDB::bind_method(D_METHOD("set_orthographic", "enabled", "explicit_half_height"),
                         &GLRenderBridge::set_orthographic, DEFVAL(-1.0));
    ClassDB::bind_method(D_METHOD("is_orthographic"), &GLRenderBridge::is_orthographic);
    ClassDB::bind_method(D_METHOD("set_calibrated_2d_camera", "fov_deg", "world_offset"),
                         &GLRenderBridge::set_calibrated_2d_camera, DEFVAL(50.0), DEFVAL(Vector3()));
    ClassDB::bind_method(D_METHOD("set_camera_shake", "offset_2d", "roll_rad"), &GLRenderBridge::set_camera_shake);

    ClassDB::bind_method(D_METHOD("splat_ink", "screen_pos_top_left", "radius_px", "is_white"),
                         &GLRenderBridge::splat_ink);
    ClassDB::bind_method(D_METHOD("reset_ink"), &GLRenderBridge::reset_ink);
    ClassDB::bind_method(D_METHOD("seed_ink_from_image", "image"), &GLRenderBridge::seed_ink_from_image);

    ClassDB::bind_method(D_METHOD("get_ink_counts"), &GLRenderBridge::get_ink_counts);
    ClassDB::bind_method(D_METHOD("get_score_mask_image"), &GLRenderBridge::get_score_mask_image);
    ClassDB::bind_method(D_METHOD("set_texture_filter_nearest", "nearest"), &GLRenderBridge::set_texture_filter_nearest);
    ClassDB::bind_method(D_METHOD("set_debug_view_mode", "mode"), &GLRenderBridge::set_debug_view_mode);
    ClassDB::bind_method(D_METHOD("set_invert_sweep", "progress"), &GLRenderBridge::set_invert_sweep);
    ClassDB::bind_method(D_METHOD("get_invert_sweep"), &GLRenderBridge::get_invert_sweep);

    ClassDB::bind_method(D_METHOD("play_scene_animation", "clip_name", "loop"),
                         &GLRenderBridge::play_scene_animation, DEFVAL(false));
    ClassDB::bind_method(D_METHOD("stop_scene_animation"), &GLRenderBridge::stop_scene_animation);
    ClassDB::bind_method(D_METHOD("reset_scene_pose"), &GLRenderBridge::reset_scene_pose);
    ClassDB::bind_method(D_METHOD("is_scene_animation_playing"), &GLRenderBridge::is_scene_animation_playing);
    ClassDB::bind_method(D_METHOD("get_scene_animation_duration", "clip_name"),
                         &GLRenderBridge::get_scene_animation_duration);
    ClassDB::bind_method(D_METHOD("get_scene_animation_names"), &GLRenderBridge::get_scene_animation_names);
}

} // namespace counter_effects
