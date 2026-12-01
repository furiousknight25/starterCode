#include "GLRenderBridge.hpp"

#include <cstring>
#include <filesystem>

#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

namespace fs = std::filesystem;

namespace counter_effects {

namespace {
std::string to_std_string(const godot::String& s) {
    godot::CharString utf8 = s.utf8();
    return std::string(utf8.get_data() ? utf8.get_data() : "");
}

godot::String to_godot_string(const std::string& s) {
    return godot::String::utf8(s.c_str());
}
} // namespace

GLRenderBridge::~GLRenderBridge() {
    shutdown();
}

void GLRenderBridge::set_error(const std::string& err) {
    m_lastError = to_godot_string(err);
    godot::UtilityFunctions::push_warning("[GLRenderBridge] ", m_lastError);
}

std::string GLRenderBridge::resolve_asset_path(const godot::String& requested, const char* default_rel) const {
    auto globalize = [](const godot::String& gp) -> std::string {
        if (auto* ps = godot::ProjectSettings::get_singleton()) {
            return to_std_string(ps->globalize_path(gp));
        }
        return to_std_string(gp);
    };

    if (!requested.is_empty()) {
        return globalize(requested);
    }

    godot::String res_candidate = godot::String("res://") + default_rel;
    std::string res_path = globalize(res_candidate);
    if (fs::exists(res_path)) {
        return res_path;
    }

#ifdef STARTERCODE_SOURCE_DIR
    fs::path starter_path = fs::path(STARTERCODE_SOURCE_DIR) / default_rel;
    if (fs::exists(starter_path)) {
        return starter_path.string();
    }
#endif
    return res_path;
}

void GLRenderBridge::allocate_output_buffers(int width, int height) {
    const int64_t byte_count = static_cast<int64_t>(width) * height * 4;
    m_stdPixels.assign(static_cast<size_t>(byte_count), 0);
    m_pixelBuffer.resize(byte_count);
    std::memset(m_pixelBuffer.ptrw(), 0, static_cast<size_t>(byte_count));

    m_outputImage = godot::Image::create_from_data(width, height, false, godot::Image::FORMAT_RGBA8, m_pixelBuffer);
    if (m_outputTexture.is_null()) {
        m_outputTexture = godot::ImageTexture::create_from_image(m_outputImage);
    } else {
        m_outputTexture->set_image(m_outputImage);
    }
}

bool GLRenderBridge::init_renderer(int width,
                                   int height,
                                   const godot::String& subway_obj_path,
                                   const godot::String& enemy_obj_path,
                                   const godot::String& shader_dir) {
    shutdown();

    if (width <= 0 || height <= 0) {
        set_error("Invalid renderer dimensions");
        return false;
    }

    const std::string resolved_shaders = resolve_asset_path(shader_dir, "renderlib/shaders");
    const std::string resolved_subway = resolve_asset_path(subway_obj_path, "OpenGL/subway.obj");
    const std::string resolved_enemy = resolve_asset_path(enemy_obj_path, "issac.obj");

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

    if (fs::exists(resolved_subway)) {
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

    if (fs::exists(resolved_enemy)) {
        if (!m_renderer->registerEnemyArchetype("issac", resolved_enemy, 1.8f, err)) {
            godot::UtilityFunctions::push_warning("[GLRenderBridge] Warning loading enemy OBJ: ",
                                                  to_godot_string(err));
        }
    }

    m_renderer->setCamera(glm::vec3(5.2f, 0.2f, 0.0f), glm::vec3(-8.5f, -0.4f, 0.0f), 50.0f);
    allocate_output_buffers(width, height);
    m_initialized = true;
    m_lastError = "";
    return true;
}

void GLRenderBridge::shutdown() {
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

bool GLRenderBridge::load_scene(const godot::String& obj_path) {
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

bool GLRenderBridge::register_enemy_archetype(const godot::String& archetype_id,
                                              const godot::String& obj_path,
                                              double normalize_scale) {
    if (!m_initialized || !m_renderer || !m_ctx) {
        return false;
    }
    m_ctx->makeCurrent();
    std::string err;
    const std::string resolved = resolve_asset_path(obj_path, "issac.obj");
    if (!m_renderer->registerEnemyArchetype(to_std_string(archetype_id), resolved,
                                            static_cast<float>(normalize_scale), err)) {
        set_error(err);
        return false;
    }
    return true;
}

godot::Ref<godot::ImageTexture> GLRenderBridge::render_frame(double time_seconds) {
    if (!m_initialized || !m_renderer || !m_ctx) {
        return godot::Ref<godot::ImageTexture>();
    }
    m_ctx->makeCurrent();
    m_renderer->renderFrame(static_cast<float>(time_seconds));
    m_renderer->readDisplayPixels(m_stdPixels);

    const int w = m_renderer->width();
    const int h = m_renderer->height();
    const size_t expected = static_cast<size_t>(w) * static_cast<size_t>(h) * 4;
    if (m_stdPixels.size() == expected) {
        if (m_pixelBuffer.size() != static_cast<int64_t>(expected)) {
            allocate_output_buffers(w, h);
        }
        std::memcpy(m_pixelBuffer.ptrw(), m_stdPixels.data(), expected);
        m_outputImage->set_data(w, h, false, godot::Image::FORMAT_RGBA8, m_pixelBuffer);
        m_outputTexture->update(m_outputImage);
    }
    return m_outputTexture;
}

bool GLRenderBridge::set_object_visible(const godot::String& object_name, bool visible) {
    if (!m_initialized || !m_renderer) {
        return false;
    }
    return m_renderer->setObjectVisible(to_std_string(object_name), visible);
}

bool GLRenderBridge::set_object_paintable(const godot::String& object_name, bool paintable) {
    if (!m_initialized || !m_renderer) {
        return false;
    }
    return m_renderer->setObjectPaintable(to_std_string(object_name), paintable);
}

godot::PackedStringArray GLRenderBridge::get_object_names() const {
    godot::PackedStringArray out;
    if (!m_initialized || !m_renderer) {
        return out;
    }
    for (const auto& name : m_renderer->getObjectNames()) {
        out.push_back(to_godot_string(name));
    }
    return out;
}

void GLRenderBridge::set_camera(const godot::Vector3& pos, const godot::Vector3& target, double fov_deg) {
    if (!m_initialized || !m_renderer) {
        return;
    }
    m_renderer->setCamera(glm::vec3(pos.x, pos.y, pos.z),
                          glm::vec3(target.x, target.y, target.z),
                          static_cast<float>(fov_deg));
}

void GLRenderBridge::set_ortho_camera(const godot::Vector3& pos, const godot::Vector3& target, double ortho_half_height) {
    if (!m_initialized || !m_renderer) {
        return;
    }
    m_renderer->setOrthoCamera(glm::vec3(pos.x, pos.y, pos.z),
                               glm::vec3(target.x, target.y, target.z),
                               static_cast<float>(ortho_half_height));
}

void GLRenderBridge::set_orthographic(bool enabled, double explicit_half_height) {
    if (!m_initialized || !m_renderer) {
        return;
    }
    m_renderer->setOrthographic(enabled, static_cast<float>(explicit_half_height));
}

bool GLRenderBridge::is_orthographic() const {
    return (m_initialized && m_renderer) ? m_renderer->isOrthographic() : true;
}

void GLRenderBridge::set_calibrated_2d_camera(double fov_deg, const godot::Vector3& world_offset) {
    if (!m_initialized || !m_renderer) {
        return;
    }
    m_renderer->setCalibrated2DCamera(static_cast<float>(fov_deg),
                                      glm::vec3(world_offset.x, world_offset.y, world_offset.z));
}

void GLRenderBridge::set_camera_shake(const godot::Vector2& offset_2d, double roll_rad) {
    if (!m_initialized || !m_renderer) {
        return;
    }
    m_renderer->setCameraShake(glm::vec2(offset_2d.x, offset_2d.y), static_cast<float>(roll_rad));
}

void GLRenderBridge::upsert_enemy(int64_t id,
                                  const godot::String& archetype_id,
                                  const godot::Vector2& pos_2d,
                                  const godot::Vector3& rot_euler,
                                  double hurt_flash,
                                  double scale) {
    if (!m_initialized || !m_renderer) {
        return;
    }
    m_renderer->upsertEnemy(static_cast<int>(id & 0x7fffffff),
                            to_std_string(archetype_id),
                            glm::vec2(pos_2d.x, pos_2d.y),
                            glm::vec3(rot_euler.x, rot_euler.y, rot_euler.z),
                            static_cast<float>(hurt_flash),
                            static_cast<float>(scale));
}

void GLRenderBridge::remove_enemy(int64_t id) {
    if (!m_initialized || !m_renderer || !m_ctx) {
        return;
    }
    m_ctx->makeCurrent();
    m_renderer->removeEnemy(static_cast<int>(id & 0x7fffffff));
}

void GLRenderBridge::clear_enemies() {
    if (!m_initialized || !m_renderer || !m_ctx) {
        return;
    }
    m_ctx->makeCurrent();
    m_renderer->clearEnemies();
}

void GLRenderBridge::splat_ink(const godot::Vector2& screen_pos_top_left, double radius_px, bool is_white) {
    if (!m_initialized || !m_renderer) {
        return;
    }
    m_renderer->splatInk(glm::vec2(screen_pos_top_left.x, screen_pos_top_left.y),
                         static_cast<float>(radius_px),
                         is_white);
}

void GLRenderBridge::reset_ink() {
    if (!m_initialized || !m_renderer || !m_ctx) {
        return;
    }
    m_ctx->makeCurrent();
    m_renderer->resetInk();
}

bool GLRenderBridge::seed_ink_from_image(const godot::Ref<godot::Image>& image) {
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

godot::Dictionary GLRenderBridge::get_ink_counts() {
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

godot::Ref<godot::Image> GLRenderBridge::get_score_mask_image() {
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

void GLRenderBridge::set_texture_filter_nearest(bool nearest) {
    if (!m_initialized || !m_renderer || !m_ctx) {
        return;
    }
    m_ctx->makeCurrent();
    m_renderer->setTextureFilterNearest(nearest);
}

void GLRenderBridge::set_debug_view_mode(int mode) {
    if (!m_initialized || !m_renderer) {
        return;
    }
    const int clamped = (mode < 0) ? 0 : (mode > 3 ? 3 : mode);
    m_renderer->setDebugViewMode(static_cast<renderlib::DebugViewMode>(clamped));
}

void GLRenderBridge::_bind_methods() {
    using namespace godot;
    ClassDB::bind_method(
        D_METHOD("init_renderer", "width", "height", "subway_obj_path", "enemy_obj_path", "shader_dir"),
        &GLRenderBridge::init_renderer,
        DEFVAL(1080), DEFVAL(1080), DEFVAL(String("")), DEFVAL(String("")), DEFVAL(String("")));
    ClassDB::bind_method(D_METHOD("shutdown"), &GLRenderBridge::shutdown);
    ClassDB::bind_method(D_METHOD("is_initialized"), &GLRenderBridge::is_initialized);
    ClassDB::bind_method(D_METHOD("get_last_error"), &GLRenderBridge::get_last_error);

    ClassDB::bind_method(D_METHOD("load_scene", "obj_path"), &GLRenderBridge::load_scene);
    ClassDB::bind_method(D_METHOD("register_enemy_archetype", "archetype_id", "obj_path", "normalize_scale"),
                         &GLRenderBridge::register_enemy_archetype, DEFVAL(1.8));
    ClassDB::bind_method(D_METHOD("render_frame", "time_seconds"), &GLRenderBridge::render_frame);
    ClassDB::bind_method(D_METHOD("get_texture"), &GLRenderBridge::get_texture);
    ClassDB::bind_method(D_METHOD("get_image"), &GLRenderBridge::get_image);

    ClassDB::bind_method(D_METHOD("set_object_visible", "object_name", "visible"), &GLRenderBridge::set_object_visible);
    ClassDB::bind_method(D_METHOD("set_object_paintable", "object_name", "paintable"), &GLRenderBridge::set_object_paintable);
    ClassDB::bind_method(D_METHOD("get_object_names"), &GLRenderBridge::get_object_names);

    ClassDB::bind_method(D_METHOD("set_camera", "pos", "target", "fov_deg"), &GLRenderBridge::set_camera);
    ClassDB::bind_method(D_METHOD("set_ortho_camera", "pos", "target", "ortho_half_height"), &GLRenderBridge::set_ortho_camera);
    ClassDB::bind_method(D_METHOD("set_orthographic", "enabled", "explicit_half_height"),
                         &GLRenderBridge::set_orthographic, DEFVAL(-1.0));
    ClassDB::bind_method(D_METHOD("is_orthographic"), &GLRenderBridge::is_orthographic);
    ClassDB::bind_method(D_METHOD("set_calibrated_2d_camera", "fov_deg", "world_offset"),
                         &GLRenderBridge::set_calibrated_2d_camera, DEFVAL(50.0), DEFVAL(Vector3()));
    ClassDB::bind_method(D_METHOD("set_camera_shake", "offset_2d", "roll_rad"), &GLRenderBridge::set_camera_shake);

    ClassDB::bind_method(D_METHOD("upsert_enemy", "id", "archetype_id", "pos_2d", "rot_euler", "hurt_flash", "scale"),
                         &GLRenderBridge::upsert_enemy);
    ClassDB::bind_method(D_METHOD("remove_enemy", "id"), &GLRenderBridge::remove_enemy);
    ClassDB::bind_method(D_METHOD("clear_enemies"), &GLRenderBridge::clear_enemies);

    ClassDB::bind_method(D_METHOD("splat_ink", "screen_pos_top_left", "radius_px", "is_white"),
                         &GLRenderBridge::splat_ink);
    ClassDB::bind_method(D_METHOD("reset_ink"), &GLRenderBridge::reset_ink);
    ClassDB::bind_method(D_METHOD("seed_ink_from_image", "image"), &GLRenderBridge::seed_ink_from_image);

    ClassDB::bind_method(D_METHOD("get_ink_counts"), &GLRenderBridge::get_ink_counts);
    ClassDB::bind_method(D_METHOD("get_score_mask_image"), &GLRenderBridge::get_score_mask_image);
    ClassDB::bind_method(D_METHOD("set_texture_filter_nearest", "nearest"), &GLRenderBridge::set_texture_filter_nearest);
    ClassDB::bind_method(D_METHOD("set_debug_view_mode", "mode"), &GLRenderBridge::set_debug_view_mode);
}

} // namespace counter_effects
