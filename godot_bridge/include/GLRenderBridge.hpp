#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/string.hpp>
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
                       const godot::String& enemy_obj_path = "",
                       const godot::String& shader_dir = "");
    void shutdown();
    bool is_initialized() const { return m_initialized; }
    godot::String get_last_error() const { return m_lastError; }

    bool load_scene(const godot::String& obj_path);
    bool register_enemy_archetype(const godot::String& archetype_id,
                                  const godot::String& obj_path,
                                  double normalize_scale = 1.8);

    godot::Ref<godot::ImageTexture> render_frame(double time_seconds);
    godot::Ref<godot::ImageTexture> get_texture() const { return m_outputTexture; }
    godot::Ref<godot::Image> get_image() const { return m_outputImage; }

    bool set_object_visible(const godot::String& object_name, bool visible);
    bool set_object_paintable(const godot::String& object_name, bool paintable);
    godot::PackedStringArray get_object_names() const;

    void set_camera(const godot::Vector3& pos, const godot::Vector3& target, double fov_deg);
    void set_ortho_camera(const godot::Vector3& pos, const godot::Vector3& target, double ortho_half_height);
    void set_orthographic(bool enabled, double explicit_half_height = -1.0);
    bool is_orthographic() const;
    void set_calibrated_2d_camera(double fov_deg = 50.0, const godot::Vector3& world_offset = godot::Vector3());
    void set_camera_shake(const godot::Vector2& offset_2d, double roll_rad);

    void upsert_enemy(int64_t id,
                      const godot::String& archetype_id,
                      const godot::Vector2& pos_2d,
                      const godot::Vector3& rot_euler,
                      double hurt_flash,
                      double scale);
    void remove_enemy(int64_t id);
    void clear_enemies();

    void splat_ink(const godot::Vector2& screen_pos_top_left, double radius_px, bool is_white);
    void reset_ink();
    bool seed_ink_from_image(const godot::Ref<godot::Image>& image);

    godot::Dictionary get_ink_counts();
    godot::Ref<godot::Image> get_score_mask_image();

    void set_texture_filter_nearest(bool nearest);
    void set_debug_view_mode(int mode);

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

    std::vector<uint8_t> m_stdPixels;
    godot::PackedByteArray m_pixelBuffer;
    godot::Ref<godot::Image> m_outputImage;
    godot::Ref<godot::ImageTexture> m_outputTexture;
};

} // namespace counter_effects
