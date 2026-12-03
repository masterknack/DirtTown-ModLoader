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

struct UiDrawBridge {
    void* user = nullptr;
    bool (*begin_panel)(void* user, const char* id, const char* title,
                        float x, float y, float width, bool hud, uint8_t anchor, bool* open_inout) = nullptr;
    void (*end_panel)(void* user) = nullptr;
    void (*text)(void* user, const char* text, uint32_t rgba) = nullptr;
    void (*header)(void* user, const char* text) = nullptr;
    bool (*button)(void* user, const char* id_label, bool active) = nullptr;
    void (*progress)(void* user, float fraction, const char* label) = nullptr;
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
ScriptHostSummary script_host_summary();

} // namespace dt_hook
