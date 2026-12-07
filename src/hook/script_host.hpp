#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dt_hook {

struct ScriptTransformResult {
    bool modified = false;
    unsigned int hooks_matched = 0;
    unsigned int hooks_modified = 0;
    std::wstring last_mod_id;
    std::wstring last_mod_name;
    std::string error;
};

struct FrameContext {
    float dt = 0.0f;
    unsigned long long frame = 0;
    float width = 0.0f;
    float height = 0.0f;
    bool in_menu = false;
    bool focused = true;
};

enum class UiAnchor : uint8_t {
    None = 0,
    TopLeft = 1,
    TopCenter = 2,
    TopRight = 3,
    BottomLeft = 4,
    BottomCenter = 5,
    BottomRight = 6,
};

struct UiToastEntry {
    std::string message;
    uint8_t kind = 0;  // 0=info, 1=ok, 2=warn, 3=error
    float remaining_sec = 0.0f;
    float total_sec = 3.5f;
};

struct UiToolbarEntry {
    std::string key;
    std::string label;
    bool active = false;
};

struct WorldTimeSnapshot {
    bool valid = false;
    int32_t tick = 0;
    double seconds = 0.0;
    float dt = 1.0f / 60.0f;
};

struct WorldWeatherSnapshot {
    bool valid = false;
    float temp_c = 0.0f;
    float rain_mm_h = 0.0f;
    float snow_m_h = 0.0f;
    bool cycle = false;
    bool precipitation = false;
    bool overridden = false;
};

struct WorldWeatherOverride {
    bool has_temp = false;
    float temp_c = 0.0f;
    bool has_rain = false;
    float rain_mm_h = 0.0f;
    bool has_snow = false;
    float snow_m_h = 0.0f;
    bool has_cycle = false;
    bool cycle = false;
    bool has_precipitation = false;
    bool precipitation = false;
};

struct WorldEnvSnapshot {
    bool valid = false;
    float sun_hour = 12.0f;
    float sun_azimuth_deg = 0.0f;
    float sun_latitude_deg = 45.0f;
    float day_minutes = 0.0f;
    float cloud_coverage = 0.0f;
    float cloud_height = 500.0f;
    float cloud_shadow = 0.0f;
    float night_stars = 0.0f;
    float night_cycle_minutes = 0.0f;
    bool overridden = false;
};

struct WorldEnvOverride {
    bool has_sun_hour = false;
    float sun_hour = 12.0f;
    bool has_sun_azimuth_deg = false;
    float sun_azimuth_deg = 0.0f;
    bool has_sun_latitude_deg = false;
    float sun_latitude_deg = 45.0f;
    bool has_day_minutes = false;
    float day_minutes = 0.0f;
    bool has_cloud_coverage = false;
    float cloud_coverage = 0.0f;
    bool has_cloud_height = false;
    float cloud_height = 500.0f;
    bool has_cloud_shadow = false;
    float cloud_shadow = 0.0f;
    bool has_night_stars = false;
    float night_stars = 0.0f;
    bool has_night_cycle_minutes = false;
    float night_cycle_minutes = 0.0f;
};

struct CameraSnapshot {
    bool valid = false;
    double eye_x = 0.0;
    double eye_y = 0.0;
    double eye_z = 0.0;
    float dir_x = 0.0f;
    float dir_y = 0.0f;
    float dir_z = -1.0f;
    float yaw = 0.0f;
    float pitch = 0.0f;
    float roll = 0.0f;
    float fov_deg = 60.0f;
    float z_near = 0.1f;
    int32_t mode_code = 0; // 0=chase, 1=cab, else=free
};

struct MapBoundsSnapshot {
    bool valid = false;
    float min_x = 0.0f;
    float min_z = 0.0f;
    float max_x = 0.0f;
    float max_z = 0.0f;
    float size_x = 0.0f;
    float size_z = 0.0f;
    float cell_size = 0.0f;
};

struct MapCurrentSnapshot {
    bool valid = false;
    bool loaded = false;
    std::string id;
    std::string name;
    std::string resource;
    MapBoundsSnapshot bounds{};
};

struct VehicleSnapshot {
    uint32_t id = 0;
    uint32_t slot = 0;
    std::string name;
    bool active = false;
    double pos_x = 0.0;
    double pos_y = 0.0;
    double pos_z = 0.0;
    float dir_x = 0.0f;
    float dir_y = 0.0f;
    float dir_z = 1.0f;
    float yaw = 0.0f;
    float vel_x = 0.0f;
    float vel_y = 0.0f;
    float vel_z = 0.0f;
    float speed = 0.0f;
    float speed_kmh = 0.0f;
    float rpm = -1.0f; // Unavailable; zero is a valid stopped engine reading.
    float rpm_max = 0.0f;
    bool has_drive_info = false;
    float top_speed = 0.0f;
    bool has_top_speed = false;
    float stock_top_speed = 0.0f;
    int32_t range = 0;
    int32_t range_count = 0;
    bool has_physics = false;
    bool has_gear_ratios = false;
    float stock_engine_torque = 0.0f;
    float stock_engine_max_rpm = 0.0f;
    float idle_rpm = 0.0f;
    float engine_torque = 0.0f;
    float engine_max_rpm = 0.0f;
    float gear_ratio_scale = 1.0f;
    bool has_traction = false;
    float stock_rimpull = 0.0f;
    float rimpull = 0.0f;
    float stock_engine_power = 0.0f;
    float engine_power = 0.0f;
    float drive_force = 0.0f;
    int32_t seat_count = -1;
};

struct GameFeatureSnapshot {
    std::string id;
    std::string label;
    bool enabled = false;
    bool default_enabled = false;
    bool overridden = false;
    bool reversible = true;
};

enum class MapLifecycleEvent : uint8_t {
    Loaded = 0,
    Unloading = 1,
    Unloaded = 2,
};

struct MapMarkerEntry {
    std::string key;
    std::string label;
    float x = 0.0f;
    float z = 0.0f;
    uint32_t rgba = 0xFF2882E0u;
};

struct NativeHudPosOverride {
    bool active = false;
    UiAnchor anchor = UiAnchor::None;
    float x = 0.0f;
    float y = 0.0f;
};

struct UiCanvasCmd {
    enum Kind : uint8_t {
        Rect = 0,
        Border = 1,
        Line = 2,
        Dot = 3,
        Text = 4,
        Circle = 5,
        Ring = 6,
        Arc = 7,
        Tri = 8,
        Clear = 9,
    };
    Kind kind = Rect;
    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;
    float param = 0.0f;
    float param2 = 0.0f;
    uint32_t rgba = 0;
    uint8_t align = 0;
    std::string text;
};

struct UiMapCircleOpts {
    float radius = 92.0f;
    float zoom_meters = 180.0f;
    float center_x = 0.0f;
    float center_z = 0.0f;
    bool has_center = false;
    float player_yaw_rad = 0.0f;
    bool has_player_yaw = false;
    bool rotate_with_heading = false;
    float map_heading_rad = 0.0f;
    float opacity = 0.94f;
    bool prefer_site_map = true;
    bool fallback_to_minimap = true;
    bool show_north = true;
    bool show_compass = true;
    bool show_player_arrow = true;
    bool show_markers = true;
    bool show_vehicles = true;
    bool has_bg_rgba = false;
    uint32_t border_rgba = 0;
    uint32_t bg_rgba = 0;
    uint32_t player_rgba = 0;
    uint32_t vehicle_rgba = 0;
    std::string top_label;
};

struct UiDrawBridge {
    void* user = nullptr;
    bool (*begin_panel)(void* user, const char* id, const char* title,
                        float x, float y, float width, bool hud, bool frameless,
                        uint8_t anchor, bool* open_inout) = nullptr;
    void (*end_panel)(void* user) = nullptr;
    void (*text)(void* user, const char* text, uint32_t rgba) = nullptr;
    void (*header)(void* user, const char* text) = nullptr;
    bool (*button)(void* user, const char* id_label, bool active) = nullptr;
    bool (*small_button)(void* user, const char* id_label, bool active) = nullptr;
    void (*progress)(void* user, float fraction, const char* label) = nullptr;
    void (*progress_colored)(void* user, float fraction, const char* label, uint32_t fill_rgba) = nullptr;
    bool (*slider_track)(void* user, const char* id_key, float* fraction_inout,
                         const char* label, const char* value_text) = nullptr;
    bool (*selectable)(void* user, const char* label, bool selected,
                       const char* right_text, uint32_t right_rgba) = nullptr;
    int (*segmented)(void* user, const char* const* items, int count, int selected) = nullptr;
    bool (*drag_number)(void* user, const char* id_key, const char* label, double* value_inout,
                        double speed, double min_v, double max_v, const char* formatted_value) = nullptr;
    int (*input_text)(void* user, const char* id_key, const char* label,
                      std::string& text_inout, size_t max_len) = nullptr;
    int (*text_box)(void* user, const char* id_key, const char* label,
                    std::string& text_inout, size_t max_len, float height,
                    bool multiline, bool read_only, const char* placeholder) = nullptr;
    int (*combobox)(void* user, const char* id_key, const char* label,
                    const char* const* items, const char* const* rights,
                    int count, int selected, float max_height, bool searchable,
                    const char* placeholder) = nullptr;
    int (*begin_tab_view)(void* user, const char* id_key,
                          const char* const* labels, const char* const* badges,
                          int count, int active_idx) = nullptr;
    void (*end_tab_view)(void* user) = nullptr;
    bool (*keybind)(void* user, const char* id_key, const char* label, std::string& combo_inout) = nullptr;
    int (*table)(void* user, const char* id_key, const char* const* headers, int col_count,
                 const float* col_weights, const char* const* cells, int row_count,
                 int selected_row, float max_height) = nullptr;
    void (*begin_card)(void* user, const char* title, const char* subtitle, int kind) = nullptr;
    void (*end_card)(void* user) = nullptr;
    void (*begin_columns)(void* user, int count) = nullptr;
    void (*next_column)(void* user) = nullptr;
    void (*end_columns)(void* user) = nullptr;
    void (*plot)(void* user, const char* label, const float* values, int count, bool bars,
                 float min_v, float max_v, float height, uint32_t rgba, const char* overlay) = nullptr;
    bool (*canvas)(void* user, const char* id_key, float width, float height,
                   const UiCanvasCmd* cmds, size_t count,
                   float* rel_x_out, float* rel_y_out, bool* hovered_out) = nullptr;
    void (*pixel_image)(void* user, const char* label, int width, int height,
                        const uint32_t* pixels, float pixel_scale) = nullptr;
    bool (*dynamic_image)(void* user, const char* id_key, const char* label,
                          int img_w, int img_h, const uint32_t* pixels,
                          float display_w, float display_h,
                          const UiCanvasCmd* overlays, size_t overlay_count,
                          float* rel_x_out, float* rel_y_out, bool* hovered_out) = nullptr;
    bool (*map_circle)(void* user, const char* id_key, const UiMapCircleOpts& opts,
                       const MapMarkerEntry* markers, size_t marker_count,
                       const char** source_used_out, float* rel_x_out, float* rel_y_out,
                       bool* hovered_out) = nullptr;
    void (*row)(void* user, const char* label, const char* value, uint32_t value_rgba) = nullptr;
    void (*badge)(void* user, const char* text, uint32_t bg_rgba, uint32_t fg_rgba) = nullptr;
    void (*banner)(void* user, const char* message, int kind) = nullptr;
    void (*color_swatch)(void* user, const char* label, uint32_t rgba, float size) = nullptr;
    bool (*begin_scroll)(void* user, const char* id, float height) = nullptr;
    void (*end_scroll)(void* user) = nullptr;
    bool (*is_hovered)(void* user) = nullptr;
    void (*tooltip)(void* user, const char* text) = nullptr;
    void (*separator)(void* user) = nullptr;
    void (*same_line)(void* user, float spacing) = nullptr;
    void (*spacer)(void* user, float height) = nullptr;
};

struct LuaPanelStatus {
    std::string key;
    std::string title;
    std::string mod_name;
    std::string hotkey_label;
    bool open = false;
    bool hud = false;
    bool auto_cursor = false;
    bool disabled = false;
};

struct ScriptHostSummary {
    unsigned int loaded_scripts = 0;
    unsigned int failed_scripts = 0;
    unsigned int registered_hooks = 0;
    unsigned int registered_panels = 0;
    unsigned int registered_frame_hooks = 0;
    unsigned int registered_tick_hooks = 0;
    unsigned int input_action_count = 0;
    unsigned int patches_applied = 0;
    unsigned int runtime_errors = 0;
    std::vector<std::string> recent_errors;
};

void script_host_shutdown();
bool script_host_load_source(const std::wstring& mod_id, const std::wstring& mod_name,
                             const std::wstring& script_label, const std::string& source_code,
                             std::string& error_out);
bool script_host_initialize_from_session();
bool script_host_has_matching_hooks(const std::wstring& resource_path);
ScriptTransformResult apply_resource_scripts(const std::wstring& resource_path,
                                             std::vector<char>& bytes);
void script_host_dispatch_frame(const FrameContext& frame);
void script_host_dispatch_tick(float dt_seconds, unsigned long long tick_number);
void script_host_dispatch_map_event(MapLifecycleEvent ev, const MapCurrentSnapshot& map_info);
void script_host_poll_panel_hotkeys(bool game_focused, bool in_menu, bool text_input_active);
bool script_host_trigger_hotkey_for_test(uint16_t vk, uint8_t modifiers, bool in_menu);
void script_host_render_ui_panels(const UiDrawBridge& bridge);
void script_host_register_input_actions(const std::vector<std::string>& action_names);
void script_host_update_input_state(const std::vector<uint8_t>& down_flags,
                                    const std::vector<float>& axis_values,
                                    bool captured);
void script_host_clear_input_state(bool captured);
bool script_host_is_ui_visible();
void script_host_set_ui_visible(bool visible);
void script_host_toggle_ui_visible();
unsigned int script_host_panel_count();
unsigned int script_host_tick_hook_count();
std::vector<LuaPanelStatus> script_host_list_panels();
bool script_host_set_panel_open_by_key(const std::string& key, bool open);
std::vector<UiToastEntry> script_host_active_toasts();
unsigned int script_host_toast_count();
unsigned int script_host_toolbar_count();
std::vector<UiToolbarEntry> script_host_list_toolbar_items();
bool script_host_click_toolbar_item(const std::string& key);
std::string script_host_game_state();
bool script_host_hud_is_visible(int slot);
bool script_host_hud_has_replace(int slot);
bool script_host_hud_has_extend(int slot);
bool script_host_hud_get_pos_override(int slot, NativeHudPosOverride& out);
void script_host_render_hud_extensions(int slot, const UiDrawBridge& bridge);
bool script_host_render_hud_replacement(int slot, const UiDrawBridge& bridge,
                                        uint8_t default_anchor, float default_x, float default_y,
                                        float default_width);
std::vector<MapMarkerEntry> script_host_list_map_markers();
unsigned int script_host_map_marker_count();
bool script_host_mod_has_config(const std::wstring& mod_id);
void script_host_render_mod_config(const std::wstring& mod_id, const UiDrawBridge& bridge);
ScriptHostSummary script_host_summary();

} // namespace dt_hook
