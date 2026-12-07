#include "state.hpp"
#include "vehicle_paint_catalog.hpp"
#include "mod_storage.hpp"
#include "script_host.hpp"
#include "paint_shop.hpp"

extern "C" {
#include "third_party/lua/src/lua.h"
#include "third_party/lua/src/lauxlib.h"
#include "third_party/lua/src/lualib.h"
}

#include <cmath>
#include <iomanip>
#include <sstream>

namespace dt_hook {

namespace {

constexpr size_t kMaxLuaMemoryBytes = 8 * 1024 * 1024;
constexpr int kMaxLuaInstructionsPerCall = 2000000;
constexpr int kMaxLuaInstructionsPerFrame = 250000;
constexpr int kMaxLuaInstructionsPerTick = 250000;
constexpr size_t kMaxScriptFileBytes = 1024 * 1024;
constexpr size_t kMaxScriptOutputBytes = 16 * 1024 * 1024;
constexpr size_t kMaxHooksPerMod = 64;
constexpr size_t kMaxPanelsPerMod = 16;
constexpr size_t kMaxFrameHooksPerMod = 16;
constexpr size_t kMaxTickHooksPerMod = 16;
constexpr size_t kMaxEventHooksPerMod = 32;
constexpr size_t kMaxCustomEventHooksPerMod = 32;
constexpr size_t kMaxTimersPerMod = 64;
constexpr size_t kMaxScriptHotkeysPerMod = 32;
constexpr size_t kMaxToolbarButtonsPerMod = 8;
constexpr size_t kMaxMapMarkersPerMod = 64;
constexpr size_t kMaxHudExtendsPerMod = 16;
constexpr size_t kMaxActiveToasts = 6;
constexpr unsigned int kMaxEmitDepth = 8;
constexpr unsigned int kMaxConsecutiveCallbackErrors = 3;
constexpr size_t kMaxRecentScriptErrors = 32;
constexpr double kPauseDetectSeconds = 0.15;
constexpr unsigned int kPauseDetectFrames = 3;

enum class PanelShowIn : uint8_t {
    Gameplay = 0,
    Menu = 1,
    All = 2,
    Loading = 3,
};

enum class GameState : uint8_t {
    Unknown = 0,
    Menu = 1,
    Gameplay = 2,
    Pause = 3,
    Loading = 4,
};

enum class LifecycleEventType : uint8_t {
    MenuEnter = 0,
    GameEnter = 1,
    PauseEnter = 2,
    PauseExit = 3,
    StateChange = 4,
    FocusLost = 5,
    FocusGained = 6,
    LoadingEnter = 7,
    LoadingExit = 8,
    MapLoaded = 9,
    MapUnloading = 10,
    MapUnloaded = 11,
};

struct LuaMemoryTracker {
    size_t used = 0;
    size_t limit = kMaxLuaMemoryBytes;
};

struct RegisteredResourceHook {
    std::wstring mod_id;
    std::wstring mod_name;
    std::string pattern_lower;
    int callback_ref = LUA_NOREF;
    bool native_toml = false;
};

struct RegisteredFrameHook {
    uint64_t handle = 0;
    std::wstring mod_id;
    std::wstring mod_name;
    std::string mod_id_utf8;
    std::string mod_name_utf8;
    int callback_ref = LUA_NOREF;
    unsigned int consecutive_errors = 0;
    bool disabled = false;
    bool removed = false;
};

struct RegisteredTickHook {
    uint64_t handle = 0;
    std::wstring mod_id;
    std::wstring mod_name;
    std::string mod_id_utf8;
    std::string mod_name_utf8;
    int callback_ref = LUA_NOREF;
    unsigned int consecutive_errors = 0;
    bool disabled = false;
    bool removed = false;
};

struct RegisteredEventHook {
    uint64_t handle = 0;
    LifecycleEventType event = LifecycleEventType::StateChange;
    std::wstring mod_id;
    std::wstring mod_name;
    std::string mod_id_utf8;
    std::string mod_name_utf8;
    int callback_ref = LUA_NOREF;
    unsigned int consecutive_errors = 0;
    bool disabled = false;
    bool removed = false;
};

struct RegisteredTimer {
    uint64_t handle = 0;
    std::wstring mod_id;
    std::wstring mod_name;
    std::string mod_id_utf8;
    std::string mod_name_utf8;
    double interval_sec = 0.0;
    double remaining_sec = 0.0;
    bool repeating = false;
    bool sim_time = false;
    int callback_ref = LUA_NOREF;
    unsigned int consecutive_errors = 0;
    bool disabled = false;
    bool removed = false;
};

struct InputActionState {
    std::unordered_map<std::string, size_t> name_to_index;
    std::vector<uint8_t> curr_down;
    std::vector<uint8_t> prev_down;
    std::vector<uint8_t> frame_just_pressed;
    std::vector<uint8_t> tick_latched_press;
    std::vector<uint8_t> tick_just_pressed;
    std::vector<float> curr_axis;
    bool captured = true;
};

constexpr uint8_t kHotkeyModCtrl = 1u;
constexpr uint8_t kHotkeyModAlt = 2u;
constexpr uint8_t kHotkeyModShift = 4u;

struct PanelHotkey {
    uint16_t vk = 0;
    uint8_t modifiers = 0;
    std::string label;
    bool prev_down = false;
};

struct RegisteredScriptHotkey {
    uint64_t handle = 0;
    std::wstring mod_id;
    std::wstring mod_name;
    std::string mod_id_utf8;
    std::string mod_name_utf8;
    PanelHotkey hotkey{};
    PanelShowIn when = PanelShowIn::Gameplay;
    int callback_ref = LUA_NOREF;
    unsigned int consecutive_errors = 0;
    bool disabled = false;
    bool removed = false;
};

struct RegisteredCustomEventHook {
    uint64_t handle = 0;
    std::string event_lower;
    std::wstring mod_id;
    std::wstring mod_name;
    std::string mod_id_utf8;
    std::string mod_name_utf8;
    int callback_ref = LUA_NOREF;
    unsigned int consecutive_errors = 0;
    bool disabled = false;
    bool removed = false;
};

struct RegisteredToolbarButton {
    uint64_t handle = 0;
    std::wstring mod_id;
    std::wstring mod_name;
    std::string mod_id_utf8;
    std::string mod_name_utf8;
    std::string key;
    std::string label;
    PanelShowIn show_in = PanelShowIn::Gameplay;
    int callback_ref = LUA_NOREF;
    unsigned int consecutive_errors = 0;
    bool disabled = false;
    bool removed = false;
};

struct ToastRateBucket {
    double tokens = 6.0;
    double last_time_sec = 0.0;
};

struct RegisteredUiPanel {
    std::wstring mod_id;
    std::wstring mod_name;
    std::string mod_id_utf8;
    std::string mod_name_utf8;
    std::string key;       // mod_id + ":" + id (lowercase)
    std::string id;
    std::string title;
    float x = 24.0f;
    float y = 24.0f;
    float width = 320.0f;
    bool hud = false;
    bool frameless = false;
    bool open = true;
    bool auto_cursor = false;
    PanelShowIn show_in = PanelShowIn::Gameplay;
    UiAnchor anchor = UiAnchor::None;
    std::string toolbar_label;
    PanelHotkey hotkey{};
    int callback_ref = LUA_NOREF;
    unsigned int consecutive_errors = 0;
    bool disabled = false;
};

struct ActiveUiDrawState {
    const UiDrawBridge* bridge = nullptr;
    std::string panel_key;
    unsigned int widget_seq = 0;
    int scroll_depth = 0;
    int card_depth = 0;
    int tab_view_depth = 0;
    int col_depth = 0;
};

struct DynamicUiImage {
    uint64_t handle = 0;
    std::wstring mod_id;
    std::string key;
    int width = 0;
    int height = 0;
    std::vector<uint32_t> pixels;
};

struct LuaUiImageHandle {
    uint64_t handle = 0;
};

constexpr const char* kUiImageMetatable = "DtUiImage";
constexpr size_t kMaxDynamicUiImagesPerMod = 16;
constexpr int kMaxDynamicUiImageDim = 128;

enum class ModConfigFieldType : uint8_t {
    Bool = 0,
    Int = 1,
    Float = 2,
    String = 3,
    Choice = 4,
    Color = 5,
    Keybind = 6,
};

struct ModConfigField {
    std::string key;
    std::string label;
    std::string description;
    std::string section;
    std::string unit;
    ModConfigFieldType type = ModConfigFieldType::Bool;
    bool def_bool = false;
    bool val_bool = false;
    double def_num = 0.0;
    double val_num = 0.0;
    double min_num = 0.0;
    double max_num = 100.0;
    double step_num = 1.0;
    std::string def_str;
    std::string val_str;
    std::vector<std::string> options;
    int def_choice = 0;
    int val_choice = 0;
    float def_rgb[3]{1.0f, 1.0f, 1.0f};
    float val_rgb[3]{1.0f, 1.0f, 1.0f};
};

struct RegisteredModConfig {
    std::wstring mod_id;
    std::wstring mod_name;
    std::string mod_id_utf8;
    std::string mod_name_utf8;
    std::vector<ModConfigField> fields;
    int on_change_ref = LUA_NOREF;
};

constexpr size_t kMaxModConfigFields = 64;

struct RegisteredMapMarker {
    std::wstring mod_id;
    std::string key;    // mod_id_utf8 + ":" + id
    std::string id;
    std::string label;
    float x = 0.0f;
    float z = 0.0f;
    uint32_t rgba = 0;
};

struct RegisteredHudHide {
    std::wstring mod_id;
    int slot = -1;
};

struct RegisteredHudPos {
    std::wstring mod_id;
    int slot = -1;
    NativeHudPosOverride pos{};
};

struct RegisteredHudCallback {
    uint64_t handle = 0;
    std::wstring mod_id;
    std::wstring mod_name;
    std::string mod_id_utf8;
    std::string mod_name_utf8;
    std::string draw_key;
    int slot = -1;
    int callback_ref = LUA_NOREF;
    unsigned int consecutive_errors = 0;
    bool disabled = false;
    bool removed = false;
};

struct ScriptHostState {
    lua_State* L = nullptr;
    LuaMemoryTracker memory{};
    std::vector<RegisteredResourceHook> hooks;
    std::vector<RegisteredFrameHook> frame_hooks;
    std::vector<RegisteredTickHook> tick_hooks;
    std::vector<RegisteredEventHook> event_hooks;
    std::vector<RegisteredCustomEventHook> custom_event_hooks;
    std::vector<RegisteredTimer> timers;
    std::vector<RegisteredScriptHotkey> script_hotkeys;
    std::vector<RegisteredToolbarButton> toolbar_buttons;
    std::vector<RegisteredUiPanel> ui_panels;
    std::deque<UiToastEntry> toasts;
    std::unordered_map<std::wstring, ToastRateBucket> toast_rates;
    std::unordered_map<std::wstring, size_t> hooks_per_mod;
    std::unordered_map<std::wstring, size_t> frame_hooks_per_mod;
    std::unordered_map<std::wstring, size_t> tick_hooks_per_mod;
    std::unordered_map<std::wstring, size_t> event_hooks_per_mod;
    std::unordered_map<std::wstring, size_t> custom_event_hooks_per_mod;
    std::unordered_map<std::wstring, size_t> timers_per_mod;
    std::unordered_map<std::wstring, size_t> script_hotkeys_per_mod;
    std::unordered_map<std::wstring, size_t> toolbar_buttons_per_mod;
    std::unordered_map<std::wstring, size_t> panels_per_mod;
    std::unordered_map<uint64_t, DynamicUiImage> dynamic_images;
    std::unordered_map<std::string, uint64_t> dynamic_image_keys;
    std::unordered_map<std::wstring, size_t> dynamic_images_per_mod;
    std::unordered_map<std::wstring, RegisteredModConfig> mod_configs;
    std::vector<RegisteredMapMarker> map_markers;
    std::unordered_map<std::wstring, size_t> map_markers_per_mod;
    std::vector<RegisteredHudHide> hud_hidden;
    std::vector<RegisteredHudPos> hud_pos;
    std::vector<RegisteredHudCallback> hud_extends;
    std::vector<RegisteredHudCallback> hud_replaces;
    std::unordered_map<std::wstring, size_t> hud_extends_per_mod;
    std::unordered_map<std::wstring, size_t> hud_replaces_per_mod;
    uint64_t next_handle = 1;
    unsigned int dispatch_depth = 0;
    unsigned int emit_depth = 0;
    bool needs_compaction = false;
    double session_time_sec = 0.0;
    double sim_time_sec = 0.0;
    double time_since_last_tick_sec = 0.0;
    unsigned int frames_without_tick = 0;
    bool ever_ticked_in_gameplay = false;
    GameState game_state = GameState::Unknown;
    bool focus_initialized = false;
    bool last_focused = true;
    bool loading_script = false;
    std::wstring current_mod_id;
    std::wstring current_mod_name;
    std::string active_lua_mod_id_utf8;
    std::string active_lua_mod_name_utf8;
    int mod_table_ref = LUA_NOREF;
    int frame_table_ref = LUA_NOREF;
    int ui_table_ref = LUA_NOREF;
    ActiveUiDrawState active_draw{};
    std::unordered_map<std::string, bool> ui_widget_open;
    float last_viewport_w = 0.0f;
    float last_viewport_h = 0.0f;
    unsigned int loaded_scripts = 0;
    unsigned int failed_scripts = 0;
    unsigned int patches_applied = 0;
    unsigned int runtime_errors = 0;
    std::deque<std::string> recent_errors;
};

std::mutex g_script_mutex;
ScriptHostState g_host;
std::mutex g_input_mutex;
InputActionState g_input_state;
std::atomic<unsigned int> g_frame_hook_count{0};
std::atomic<unsigned int> g_tick_hook_count{0};
std::atomic<unsigned int> g_panel_count{0};
std::atomic<unsigned int> g_panel_hotkey_count{0};
std::atomic<unsigned int> g_script_hotkey_count{0};
std::atomic<unsigned int> g_toast_count{0};
std::atomic<unsigned int> g_toolbar_count{0};
std::atomic<unsigned int> g_map_marker_count{0};
std::atomic<uint32_t> g_hud_hidden_mask{0};
std::atomic<uint32_t> g_hud_pos_mask{0};
std::atomic<uint32_t> g_hud_extend_mask{0};
std::atomic<uint32_t> g_hud_replace_mask{0};
std::atomic<bool> g_ui_visible_atomic{true};
std::atomic<bool> g_last_frame_in_menu{false};
thread_local bool tl_in_tick_dispatch = false;

void record_script_error_locked(const std::string& message) {
    ++g_host.runtime_errors;
    if (g_host.recent_errors.size() >= kMaxRecentScriptErrors) {
        g_host.recent_errors.pop_front();
    }
    g_host.recent_errors.push_back(message);
}

void* bounded_lua_alloc(void* ud, void* ptr, size_t osize, size_t nsize) {
    auto* tracker = static_cast<LuaMemoryTracker*>(ud);
    const size_t old_bytes = ptr ? osize : 0;
    if (nsize == 0) {
        if (ptr) {
            tracker->used = (tracker->used >= old_bytes) ? (tracker->used - old_bytes) : 0;
            std::free(ptr);
        }
        return nullptr;
    }
    if (nsize > old_bytes && (nsize - old_bytes) > (tracker->limit - tracker->used)) {
        return nullptr;
    }
    void* resized = std::realloc(ptr, nsize);
    if (!resized) return nullptr;
    if (nsize >= old_bytes) {
        tracker->used += (nsize - old_bytes);
    } else {
        const size_t diff = old_bytes - nsize;
        tracker->used = (tracker->used >= diff) ? (tracker->used - diff) : 0;
    }
    return resized;
}

void instruction_limit_hook(lua_State* L, lua_Debug*) {
    luaL_error(L, "script exceeded instruction limit");
}

std::string ascii_lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

bool wildcard_match_lower(const char* pattern, const char* text) {
    const char* star = nullptr;
    const char* star_text = nullptr;
    while (*text) {
        if (*pattern == '?' || *pattern == *text) {
            ++pattern;
            ++text;
        } else if (*pattern == '*') {
            star = pattern++;
            star_text = text;
        } else if (star) {
            pattern = star + 1;
            text = ++star_text;
        } else {
            return false;
        }
    }
    while (*pattern == '*') ++pattern;
    return *pattern == '\0';
}

// --- Comment-preserving TOML scalar helpers ---

std::string trim_ws(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t')) ++start;
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t')) --end;
    return s.substr(start, end - start);
}

struct TomlLine {
    std::string body;
    std::string eol;
};

std::vector<TomlLine> split_toml_lines(const std::string& text) {
    std::vector<TomlLine> lines;
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t lf = text.find('\n', pos);
        if (lf == std::string::npos) {
            lines.push_back({text.substr(pos), ""});
            break;
        }
        if (lf > pos && text[lf - 1] == '\r') {
            lines.push_back({text.substr(pos, lf - 1 - pos), "\r\n"});
        } else {
            lines.push_back({text.substr(pos, lf - pos), "\n"});
        }
        pos = lf + 1;
    }
    return lines;
}

std::string join_toml_lines(const std::vector<TomlLine>& lines) {
    std::string out;
    for (const TomlLine& line : lines) {
        out += line.body;
        out += line.eol;
    }
    return out;
}

size_t find_comment_start(const std::string& line) {
    bool in_double = false;
    bool in_single = false;
    bool escaped = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];
        if (in_double) {
            if (escaped) {
                escaped = false;
            } else if (ch == '\\') {
                escaped = true;
            } else if (ch == '"') {
                in_double = false;
            }
        } else if (in_single) {
            if (ch == '\'') in_single = false;
        } else {
            if (ch == '"') in_double = true;
            else if (ch == '\'') in_single = true;
            else if (ch == '#') return i;
        }
    }
    return std::string::npos;
}

bool parse_section_header(const std::string& line, std::string& section_out) {
    const size_t comment = find_comment_start(line);
    const std::string code = trim_ws(comment == std::string::npos ? line : line.substr(0, comment));
    if (code.size() < 2 || code.front() != '[' || code.back() != ']') return false;
    if (code.size() >= 4 && code[1] == '[' && code[code.size() - 2] == ']') {
        section_out = trim_ws(code.substr(2, code.size() - 4));
        return true;
    }
    section_out = trim_ws(code.substr(1, code.size() - 2));
    return true;
}

struct KeyMatch {
    bool found = false;
    size_t line_index = 0;
    std::string prefix;
    std::string raw_value;
    std::string suffix;
    size_t section_end_line = std::string::npos;
    bool section_found = false;
};

void split_dotted_key(const std::string& full_key, std::string& section, std::string& key) {
    const size_t dot = full_key.rfind('.');
    if (dot == std::string::npos) {
        section.clear();
        key = trim_ws(full_key);
    } else {
        section = trim_ws(full_key.substr(0, dot));
        key = trim_ws(full_key.substr(dot + 1));
    }
}

KeyMatch locate_toml_key(const std::vector<TomlLine>& lines, const std::string& target_section,
                         const std::string& target_key) {
    KeyMatch match;
    std::string current_section;
    bool in_target_section = target_section.empty();
    if (in_target_section) {
        match.section_found = true;
        match.section_end_line = 0;
    }

    for (size_t i = 0; i < lines.size(); ++i) {
        std::string parsed_section;
        if (parse_section_header(lines[i].body, parsed_section)) {
            if (in_target_section && !target_section.empty() && match.section_end_line == std::string::npos) {
                match.section_end_line = i;
            }
            if (target_section.empty() && in_target_section) {
                match.section_end_line = i;
                in_target_section = false;
            }
            current_section = parsed_section;
            in_target_section = (current_section == target_section);
            if (in_target_section) {
                match.section_found = true;
                match.section_end_line = std::string::npos;
            }
            continue;
        }
        if (!in_target_section) continue;

        const size_t comment = find_comment_start(lines[i].body);
        const std::string code_part = (comment == std::string::npos)
            ? lines[i].body
            : lines[i].body.substr(0, comment);
        const std::string comment_part = (comment == std::string::npos)
            ? ""
            : lines[i].body.substr(comment);

        const size_t eq = code_part.find('=');
        if (eq == std::string::npos) continue;
        const std::string lhs = trim_ws(code_part.substr(0, eq));
        std::string unquoted_lhs = lhs;
        if (unquoted_lhs.size() >= 2 &&
            ((unquoted_lhs.front() == '"' && unquoted_lhs.back() == '"') ||
             (unquoted_lhs.front() == '\'' && unquoted_lhs.back() == '\''))) {
            unquoted_lhs = unquoted_lhs.substr(1, unquoted_lhs.size() - 2);
        }
        if (unquoted_lhs != target_key) continue;

        size_t val_start = eq + 1;
        while (val_start < code_part.size() && (code_part[val_start] == ' ' || code_part[val_start] == '\t')) {
            ++val_start;
        }
        size_t val_end = code_part.size();
        while (val_end > val_start && (code_part[val_end - 1] == ' ' || code_part[val_end - 1] == '\t')) {
            --val_end;
        }
        match.found = true;
        match.line_index = i;
        match.prefix = code_part.substr(0, val_start);
        match.raw_value = code_part.substr(val_start, val_end - val_start);
        match.suffix = code_part.substr(val_end) + comment_part;
        return match;
    }

    if (in_target_section && match.section_end_line == std::string::npos) {
        match.section_end_line = lines.size();
    }
    return match;
}

bool parse_toml_number(const std::string& raw, double& out, bool& is_int) {
    if (raw.empty()) return false;
    std::string cleaned;
    cleaned.reserve(raw.size());
    for (char ch : raw) {
        if (ch != '_') cleaned.push_back(ch);
    }
    if (cleaned.empty()) return false;
    char* end_int = nullptr;
    errno = 0;
    const long long iv = std::strtoll(cleaned.c_str(), &end_int, 10);
    if (errno == 0 && end_int && *end_int == '\0') {
        out = static_cast<double>(iv);
        is_int = true;
        return true;
    }
    char* end_dbl = nullptr;
    errno = 0;
    const double dv = std::strtod(cleaned.c_str(), &end_dbl);
    if (errno == 0 && end_dbl && *end_dbl == '\0' && std::isfinite(dv)) {
        out = dv;
        is_int = false;
        return true;
    }
    return false;
}

bool parse_toml_string(const std::string& raw, std::string& out) {
    if (raw.size() < 2) return false;
    if (raw.front() == '\'' && raw.back() == '\'') {
        out = raw.substr(1, raw.size() - 2);
        return true;
    }
    if (raw.front() == '"' && raw.back() == '"') {
        out.clear();
        for (size_t i = 1; i + 1 < raw.size(); ++i) {
            if (raw[i] == '\\' && i + 2 < raw.size()) {
                ++i;
                switch (raw[i]) {
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                default: out.push_back(raw[i]); break;
                }
            } else {
                out.push_back(raw[i]);
            }
        }
        return true;
    }
    return false;
}

std::string format_toml_string(const std::string& value) {
    std::string out = "\"";
    for (unsigned char ch : value) {
        switch (ch) {
        case '\\': out += "\\\\"; break;
        case '"': out += "\\\""; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (ch >= 32) out.push_back(static_cast<char>(ch));
            break;
        }
    }
    out.push_back('"');
    return out;
}

std::string format_toml_number(double value, bool prefer_int) {
    if (prefer_int && std::isfinite(value)) {
        const double rounded = std::round(value);
        if (std::fabs(value - rounded) < 1e-9 &&
            rounded >= -9e15 && rounded <= 9e15) {
            return std::to_string(static_cast<long long>(rounded));
        }
    }
    std::ostringstream oss;
    oss << std::setprecision(10) << value;
    std::string formatted = oss.str();
    if (!prefer_int && formatted.find('.') == std::string::npos &&
        formatted.find('e') == std::string::npos && formatted.find('E') == std::string::npos) {
        formatted += ".0";
    }
    return formatted;
}

void toml_set_lines_inplace(std::vector<TomlLine>& lines, const std::string& default_eol,
                            const std::string& full_key, const std::string& encoded_value) {
    std::string section;
    std::string key;
    split_dotted_key(full_key, section, key);
    if (key.empty()) return;

    const KeyMatch match = locate_toml_key(lines, section, key);
    if (match.found) {
        lines[match.line_index].body = match.prefix + encoded_value + match.suffix;
        return;
    }

    if (match.section_found) {
        size_t insert_at = match.section_end_line;
        while (insert_at > 0 && trim_ws(lines[insert_at - 1].body).empty()) {
            --insert_at;
        }
        if (insert_at > 0 && lines[insert_at - 1].eol.empty()) {
            lines[insert_at - 1].eol = default_eol;
        }
        lines.insert(lines.begin() + static_cast<ptrdiff_t>(insert_at),
                     TomlLine{key + " = " + encoded_value, default_eol});
        return;
    }

    if (!lines.empty() && lines.back().eol.empty()) {
        lines.back().eol = default_eol;
    }
    if (!lines.empty() && !trim_ws(lines.back().body).empty()) {
        lines.push_back(TomlLine{"", default_eol});
    }
    if (!section.empty()) {
        lines.push_back(TomlLine{"[" + section + "]", default_eol});
    }
    lines.push_back(TomlLine{key + " = " + encoded_value, default_eol});
}

std::string toml_set_raw(const std::string& text, const std::string& full_key,
                         const std::string& encoded_value) {
    std::string section;
    std::string key;
    split_dotted_key(full_key, section, key);
    if (key.empty()) return text;

    const std::string default_eol = (text.find("\r\n") != std::string::npos) ? "\r\n" : "\n";
    std::vector<TomlLine> lines = split_toml_lines(text);
    toml_set_lines_inplace(lines, default_eol, full_key, encoded_value);
    return join_toml_lines(lines);
}

// --- Lua C bindings ---

int lua_dt_has(lua_State* L) {
    const char* cap = luaL_checkstring(L, 1);
    bool supported =
        std::strcmp(cap, "logging") == 0 ||
        std::strcmp(cap, "resource_patch") == 0 ||
        std::strcmp(cap, "toml_patch") == 0 ||
        std::strcmp(cap, "toml_doc") == 0 ||
        std::strcmp(cap, "storage") == 0 ||
        std::strcmp(cap, "mod_config") == 0;
    if (!supported && (std::strcmp(cap, "in_game_ui") == 0 ||
                       std::strcmp(cap, "hud_api") == 0 ||
                       std::strcmp(cap, "ui_widgets") == 0)) {
        supported = g_in_game_ui_active.load(std::memory_order_acquire);
    } else if (!supported && std::strcmp(cap, "site_minimap") == 0) {
        supported = g_in_game_ui_active.load(std::memory_order_acquire) &&
            g_map_api_active.load(std::memory_order_acquire);
    } else if (!supported && std::strcmp(cap, "frame_events") == 0) {
        supported = g_frame_hook_active.load(std::memory_order_acquire);
    } else if (!supported && std::strcmp(cap, "tick_events") == 0) {
        supported = g_tick_hook_active.load(std::memory_order_acquire);
    } else if (!supported && std::strcmp(cap, "input_api") == 0) {
        supported = g_input_api_active.load(std::memory_order_acquire);
    } else if (!supported && std::strcmp(cap, "world_api") == 0) {
        supported = g_world_api_active.load(std::memory_order_acquire);
    } else if (!supported && std::strcmp(cap, "camera_api") == 0) {
        supported = g_camera_api_active.load(std::memory_order_acquire);
    } else if (!supported && std::strcmp(cap, "map_api") == 0) {
        supported = g_map_api_active.load(std::memory_order_acquire);
    } else if (!supported && std::strcmp(cap, "native_hud_api") == 0) {
        supported = g_native_hud_api_active.load(std::memory_order_acquire);
    } else if (!supported && std::strcmp(cap, "native_hud_windows") == 0) {
        supported = world_hud_windows_available();
    } else if (!supported && std::strcmp(cap, "paint_shop_api") == 0) {
        supported = paint_shop_available();
    } else if (!supported && std::strcmp(cap, "vehicle_api") == 0) {
        supported = g_vehicle_api_active.load(std::memory_order_acquire);
    } else if (!supported && std::strcmp(cap, "vehicle_tuning") == 0) {
        supported = world_hud_vehicle_tuning_available();
    } else if (!supported && std::strcmp(cap, "vehicle_physics") == 0) {
        supported = world_hud_vehicle_physics_available();
    } else if (!supported && std::strcmp(cap, "vehicle_traction") == 0) {
        supported = world_hud_vehicle_traction_available();
    } else if (!supported && std::strcmp(cap, "vehicle_top_speed") == 0) {
        supported = world_hud_vehicle_top_speed_available();
    } else if (!supported && std::strcmp(cap, "vehicle_placement") == 0) {
        supported = world_hud_vehicle_placement_available();
    } else if (!supported && std::strcmp(cap, "vehicle_spawn_catalog") == 0) {
        supported = world_hud_vehicle_catalog_available();
    } else if (!supported &&
               (std::strcmp(cap, "entity_api") == 0 || std::strcmp(cap, "vehicle_lifecycle") == 0)) {
        supported = world_hud_vehicle_lifecycle_available();
    } else if (!supported && std::strcmp(cap, "game_features") == 0) {
        supported = g_game_features_active.load(std::memory_order_acquire);
    } else if (!supported && std::strcmp(cap, "weather_control") == 0) {
        supported = g_weather_control_active.load(std::memory_order_acquire);
    } else if (!supported && std::strcmp(cap, "env_control") == 0) {
        supported = g_env_control_active.load(std::memory_order_acquire);
    } else if (!supported && std::strcmp(cap, "player_api") == 0) {
        supported = world_hud_local_context_available() &&
            g_vehicle_api_active.load(std::memory_order_acquire);
    } else if (!supported && std::strcmp(cap, "player_teleport") == 0) {
        supported = world_hud_player_teleport_available();
    } else if (!supported && std::strcmp(cap, "vehicle_teleport") == 0) {
        supported = world_hud_vehicle_teleport_available();
    } else if (!supported && std::strcmp(cap, "vehicle_seat") == 0) {
        supported = world_hud_vehicle_seat_available();
    } else if (!supported && std::strcmp(cap, "player_fly") == 0) {
        supported = world_hud_player_fly_available();
    } else if (!supported && std::strcmp(cap, "vehicle_model_paint") == 0) {
        supported = world_hud_vehicle_model_paint_available();
    } else if (!supported && std::strcmp(cap, "vehicle_model_paint_profile") == 0) {
        supported = world_hud_vehicle_model_paint_profile_available();
    } else if (!supported && std::strcmp(cap, "economy_api") == 0) {
        supported = world_hud_local_context_available();
    } else if (!supported && std::strcmp(cap, "game_session") == 0) {
        supported = world_hud_local_context_available();
    }
    lua_pushboolean(L, supported ? 1 : 0);
    return 1;
}

int lua_dt_log_impl(lua_State* L, const char* level) {
    const char* message = luaL_checkstring(L, 1);
    std::string mod_utf8;
    if (!wide_to_utf8(g_host.current_mod_id, mod_utf8) || mod_utf8.empty()) {
        mod_utf8 = "lua";
    }
    emit_lua_log(level, mod_utf8, message ? message : "");
    return 0;
}

int lua_dt_log(lua_State* L) { return lua_dt_log_impl(L, "INFO"); }
int lua_dt_warn(lua_State* L) { return lua_dt_log_impl(L, "WARN"); }
int lua_dt_error(lua_State* L) { return lua_dt_log_impl(L, "ERROR"); }

int register_resource_hook_impl(lua_State* L, bool native_toml) {
    const char* pattern = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    if (!pattern || !*pattern || std::strlen(pattern) > 256) {
        return luaL_error(L, "invalid resource pattern");
    }
    size_t& mod_count = g_host.hooks_per_mod[g_host.current_mod_id];
    if (mod_count >= kMaxHooksPerMod) {
        return luaL_error(L, "mod exceeded maximum resource hook limit");
    }
    std::string normalized(pattern);
    std::replace(normalized.begin(), normalized.end(), '\\', '/');
    lua_pushvalue(L, 2);
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    g_host.hooks.push_back({
        g_host.current_mod_id,
        g_host.current_mod_name,
        ascii_lower(std::move(normalized)),
        ref,
        native_toml
    });
    ++mod_count;
    return 0;
}

int lua_dt_on_resource(lua_State* L) { return register_resource_hook_impl(L, false); }
int lua_dt_on_toml(lua_State* L) { return register_resource_hook_impl(L, true); }

bool parse_toml_array(const std::string& raw, std::vector<std::string>& elements_out) {
    elements_out.clear();
    if (raw.size() < 2 || raw.front() != '[' || raw.back() != ']') return false;
    const std::string inner = trim_ws(raw.substr(1, raw.size() - 2));
    if (inner.empty()) return true;

    bool in_double = false;
    bool in_single = false;
    bool escaped = false;
    size_t start = 0;
    for (size_t i = 0; i < inner.size(); ++i) {
        const char ch = inner[i];
        if (in_double) {
            if (escaped) escaped = false;
            else if (ch == '\\') escaped = true;
            else if (ch == '"') in_double = false;
        } else if (in_single) {
            if (ch == '\'') in_single = false;
        } else {
            if (ch == '"') in_double = true;
            else if (ch == '\'') in_single = true;
            else if (ch == '[' || ch == ']' || ch == '{' || ch == '}') return false;
            else if (ch == ',') {
                const std::string item = trim_ws(inner.substr(start, i - start));
                if (item.empty()) return false;
                elements_out.push_back(item);
                start = i + 1;
            }
        }
    }
    if (in_double || in_single) return false;
    const std::string tail = trim_ws(inner.substr(start));
    if (!tail.empty()) {
        elements_out.push_back(tail);
    }
    return true;
}

void push_toml_scalar_or_raw(lua_State* L, const std::string& raw_value) {
    if (raw_value == "true") {
        lua_pushboolean(L, 1);
        return;
    }
    if (raw_value == "false") {
        lua_pushboolean(L, 0);
        return;
    }
    std::string parsed_str;
    if (parse_toml_string(raw_value, parsed_str)) {
        lua_pushlstring(L, parsed_str.data(), parsed_str.size());
        return;
    }
    double parsed_num = 0.0;
    bool is_int = false;
    if (parse_toml_number(raw_value, parsed_num, is_int)) {
        if (is_int && parsed_num >= -9e15 && parsed_num <= 9e15) {
            lua_pushinteger(L, static_cast<lua_Integer>(std::llround(parsed_num)));
        } else {
            lua_pushnumber(L, parsed_num);
        }
        return;
    }
    lua_pushlstring(L, raw_value.data(), raw_value.size());
}

bool encode_lua_scalar_to_toml(lua_State* L, int idx, std::string& out, const char*& error_out) {
    const int value_type = lua_type(L, idx);
    if (value_type == LUA_TBOOLEAN) {
        out = lua_toboolean(L, idx) ? "true" : "false";
        return true;
    }
    if (value_type == LUA_TNUMBER) {
        if (lua_isinteger(L, idx)) {
            out = std::to_string(static_cast<long long>(lua_tointeger(L, idx)));
            return true;
        }
        const double num = lua_tonumber(L, idx);
        if (!std::isfinite(num)) {
            error_out = "TOML numeric value must be finite";
            return false;
        }
        out = format_toml_number(num, false);
        return true;
    }
    if (value_type == LUA_TSTRING) {
        size_t str_len = 0;
        const char* str_ptr = lua_tolstring(L, idx, &str_len);
        out = format_toml_string(std::string(str_ptr, str_len));
        return true;
    }
    error_out = "TOML value must be a number, boolean, or string";
    return false;
}

int lua_dt_toml_get(lua_State* L) {
    size_t text_len = 0;
    const char* text_ptr = luaL_checklstring(L, 1, &text_len);
    const char* key_ptr = luaL_checkstring(L, 2);
    std::string section;
    std::string key;
    split_dotted_key(key_ptr, section, key);
    if (key.empty()) {
        lua_pushnil(L);
        return 1;
    }
    const std::vector<TomlLine> lines = split_toml_lines(std::string(text_ptr, text_len));
    const KeyMatch match = locate_toml_key(lines, section, key);
    if (!match.found) {
        lua_pushnil(L);
        return 1;
    }
    std::vector<std::string> array_items;
    if (parse_toml_array(match.raw_value, array_items)) {
        lua_createtable(L, static_cast<int>(array_items.size()), 0);
        for (size_t i = 0; i < array_items.size(); ++i) {
            push_toml_scalar_or_raw(L, array_items[i]);
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }
    push_toml_scalar_or_raw(L, match.raw_value);
    return 1;
}

bool encode_lua_toml_value(lua_State* L, int idx, const char* fn_name, std::string& encoded_out) {
    const int value_type = lua_type(L, idx);
    if (value_type == LUA_TTABLE) {
        const lua_Unsigned len = lua_rawlen(L, idx);
        if (len > 256) {
            luaL_error(L, "%s array exceeds maximum length (256)", fn_name);
            return false;
        }
        encoded_out = "[";
        for (lua_Unsigned i = 1; i <= len; ++i) {
            lua_rawgeti(L, idx, static_cast<lua_Integer>(i));
            std::string elem_encoded;
            const char* elem_err = nullptr;
            const bool ok = encode_lua_scalar_to_toml(L, -1, elem_encoded, elem_err);
            lua_pop(L, 1);
            if (!ok) {
                luaL_error(L, "%s array element %d: %s", fn_name,
                           static_cast<int>(i), elem_err ? elem_err : "invalid value");
                return false;
            }
            if (i > 1) encoded_out += ", ";
            encoded_out += elem_encoded;
        }
        encoded_out += "]";
        return true;
    }
    const char* scalar_err = nullptr;
    if (!encode_lua_scalar_to_toml(L, idx, encoded_out, scalar_err)) {
        luaL_error(L, "%s expects a number, boolean, string, or flat array (%s)",
                   fn_name, scalar_err ? scalar_err : "invalid value");
        return false;
    }
    return true;
}

int lua_dt_toml_set(lua_State* L) {
    size_t text_len = 0;
    const char* text_ptr = luaL_checklstring(L, 1, &text_len);
    const char* key_ptr = luaL_checkstring(L, 2);
    std::string encoded;
    encode_lua_toml_value(L, 3, "dt.toml.set", encoded);

    const std::string updated = toml_set_raw(std::string(text_ptr, text_len), key_ptr, encoded);
    lua_pushlstring(L, updated.data(), updated.size());
    return 1;
}

int lua_dt_toml_math_impl(lua_State* L, bool multiply) {
    size_t text_len = 0;
    const char* text_ptr = luaL_checklstring(L, 1, &text_len);
    const char* key_ptr = luaL_checkstring(L, 2);
    const double operand = luaL_checknumber(L, 3);
    if (!std::isfinite(operand)) {
        return luaL_error(L, "TOML math operand must be finite");
    }
    const std::string input(text_ptr, text_len);
    std::string section;
    std::string key;
    split_dotted_key(key_ptr, section, key);
    if (key.empty()) {
        lua_pushlstring(L, input.data(), input.size());
        return 1;
    }
    const std::vector<TomlLine> lines = split_toml_lines(input);
    const KeyMatch match = locate_toml_key(lines, section, key);
    double current = 0.0;
    bool was_int = false;
    if (!match.found || !parse_toml_number(match.raw_value, current, was_int)) {
        lua_pushlstring(L, input.data(), input.size());
        return 1;
    }
    const double next = multiply ? (current * operand) : (current + operand);
    if (!std::isfinite(next)) {
        return luaL_error(L, "TOML math result is not finite");
    }
    const bool keep_int = was_int && std::fabs(next - std::round(next)) < 1e-9;
    const std::string updated = toml_set_raw(input, key_ptr, format_toml_number(next, keep_int));
    lua_pushlstring(L, updated.data(), updated.size());
    return 1;
}

int lua_dt_toml_mul(lua_State* L) { return lua_dt_toml_math_impl(L, true); }
int lua_dt_toml_add(lua_State* L) { return lua_dt_toml_math_impl(L, false); }

// --- Zero-copy native TOML document handle (outside Lua's 8 MiB heap) ---

constexpr const char* kTomlDocMetatable = "dt.TomlDoc";
constexpr const char* kResourceCtxMetatable = "dt.ResourceCtx";

struct ActiveNativeTomlDoc {
    std::vector<char>* bytes = nullptr;
    std::vector<TomlLine> lines;
    std::string default_eol = "\n";
    bool parsed = false;
    bool dirty = false;
    bool modified = false;
    bool text_materialized = false;
    bool alive = true;

    void ensure_parsed() {
        if (parsed || !bytes) return;
        std::string raw(bytes->data(), bytes->size());
        default_eol = (raw.find("\r\n") != std::string::npos) ? "\r\n" : "\n";
        lines = split_toml_lines(raw);
        parsed = true;
    }

    bool flush(std::string& err_out) {
        if (!dirty || !bytes) return true;
        std::string joined = join_toml_lines(lines);
        if (joined.size() > kMaxScriptOutputBytes) {
            err_out = "TOML document exceeds 16 MiB limit";
            return false;
        }
        if (joined.size() != bytes->size() ||
            (!joined.empty() && std::memcmp(joined.data(), bytes->data(), joined.size()) != 0)) {
            bytes->assign(joined.begin(), joined.end());
            modified = true;
        }
        dirty = false;
        return true;
    }

    size_t current_byte_size() {
        if (!bytes) return 0;
        if (!dirty) return bytes->size();
        size_t total = 0;
        for (const TomlLine& ln : lines) total += ln.body.size() + ln.eol.size();
        return total;
    }
};

struct TomlDocUserdata {
    ActiveNativeTomlDoc* doc = nullptr;
};

ActiveNativeTomlDoc* check_live_toml_doc(lua_State* L, int idx) {
    auto* ud = static_cast<TomlDocUserdata*>(luaL_checkudata(L, idx, kTomlDocMetatable));
    if (!ud || !ud->doc || !ud->doc->alive || !ud->doc->bytes) {
        luaL_error(L, "TOML document handle is only valid during the resource callback");
        return nullptr;
    }
    return ud->doc;
}

int lua_toml_doc_get(lua_State* L) {
    ActiveNativeTomlDoc* doc = check_live_toml_doc(L, 1);
    const char* key_ptr = luaL_checkstring(L, 2);
    std::string section;
    std::string key;
    split_dotted_key(key_ptr, section, key);
    if (key.empty()) {
        lua_pushnil(L);
        return 1;
    }
    doc->ensure_parsed();
    const KeyMatch match = locate_toml_key(doc->lines, section, key);
    if (!match.found) {
        lua_pushnil(L);
        return 1;
    }
    std::vector<std::string> array_items;
    if (parse_toml_array(match.raw_value, array_items)) {
        lua_createtable(L, static_cast<int>(array_items.size()), 0);
        for (size_t i = 0; i < array_items.size(); ++i) {
            push_toml_scalar_or_raw(L, array_items[i]);
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }
    push_toml_scalar_or_raw(L, match.raw_value);
    return 1;
}

int lua_toml_doc_set(lua_State* L) {
    ActiveNativeTomlDoc* doc = check_live_toml_doc(L, 1);
    const char* key_ptr = luaL_checkstring(L, 2);
    std::string encoded;
    encode_lua_toml_value(L, 3, "doc:set", encoded);
    std::string section;
    std::string key;
    split_dotted_key(key_ptr, section, key);
    if (!key.empty()) {
        doc->ensure_parsed();
        toml_set_lines_inplace(doc->lines, doc->default_eol, key_ptr, encoded);
        if (doc->current_byte_size() > kMaxScriptOutputBytes) {
            doc->parsed = false;
            doc->dirty = false;
            doc->lines.clear();
            return luaL_error(L, "doc:set output exceeds 16 MiB limit");
        }
        doc->dirty = true;
    }
    lua_pushvalue(L, 1);
    return 1;
}

int lua_toml_doc_math_impl(lua_State* L, bool multiply) {
    ActiveNativeTomlDoc* doc = check_live_toml_doc(L, 1);
    const char* key_ptr = luaL_checkstring(L, 2);
    const double operand = luaL_checknumber(L, 3);
    if (!std::isfinite(operand)) {
        return luaL_error(L, "TOML math operand must be finite");
    }
    std::string section;
    std::string key;
    split_dotted_key(key_ptr, section, key);
    if (!key.empty()) {
        doc->ensure_parsed();
        const KeyMatch match = locate_toml_key(doc->lines, section, key);
        double current = 0.0;
        bool was_int = false;
        if (match.found && parse_toml_number(match.raw_value, current, was_int)) {
            const double next = multiply ? (current * operand) : (current + operand);
            if (!std::isfinite(next)) {
                return luaL_error(L, "TOML math result is not finite");
            }
            const bool keep_int = was_int && std::fabs(next - std::round(next)) < 1e-9;
            toml_set_lines_inplace(doc->lines, doc->default_eol, key_ptr, format_toml_number(next, keep_int));
            doc->dirty = true;
        }
    }
    lua_pushvalue(L, 1);
    return 1;
}

int lua_toml_doc_mul(lua_State* L) { return lua_toml_doc_math_impl(L, true); }
int lua_toml_doc_add(lua_State* L) { return lua_toml_doc_math_impl(L, false); }

int lua_toml_doc_size(lua_State* L) {
    ActiveNativeTomlDoc* doc = check_live_toml_doc(L, 1);
    lua_pushinteger(L, static_cast<lua_Integer>(doc->current_byte_size()));
    return 1;
}

int lua_resource_ctx_index(lua_State* L) {
    const char* field = lua_tostring(L, 2);
    if (!field) {
        lua_pushnil(L);
        return 1;
    }
    if (std::strcmp(field, "text") == 0 || std::strcmp(field, "size") == 0) {
        lua_pushliteral(L, "toml");
        lua_rawget(L, 1);
        auto* ud = static_cast<TomlDocUserdata*>(luaL_testudata(L, -1, kTomlDocMetatable));
        lua_pop(L, 1);
        if (!ud || !ud->doc || !ud->doc->alive || !ud->doc->bytes) {
            return luaL_error(L, "resource context '%s' is only valid during the callback", field);
        }
        if (std::strcmp(field, "size") == 0) {
            lua_pushinteger(L, static_cast<lua_Integer>(ud->doc->current_byte_size()));
            return 1;
        }
        ud->doc->text_materialized = true;
        if (ud->doc->dirty) {
            const std::string joined = join_toml_lines(ud->doc->lines);
            if (joined.size() > kMaxScriptOutputBytes) {
                return luaL_error(L, "TOML document exceeds 16 MiB limit");
            }
            lua_pushlstring(L, joined.data(), joined.size());
        } else {
            lua_pushlstring(L, ud->doc->bytes->data(), ud->doc->bytes->size());
        }
        return 1;
    }
    lua_pushnil(L);
    return 1;
}

// --- Lua dt.events & dt.ui bindings ---

uint32_t rgba_col32(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8) |
           (static_cast<uint32_t>(b) << 16) |
           (static_cast<uint32_t>(a) << 24);
}

uint32_t parse_lua_ui_color(lua_State* L, int idx) {
    // High-contrast ink colors tuned for Dirt Town's light paper panel theme.
    if (lua_isnoneornil(L, idx)) {
        return rgba_col32(28, 33, 41);
    }
    if (lua_isstring(L, idx)) {
        const char* name = lua_tostring(L, idx);
        if (std::strcmp(name, "ok") == 0) return rgba_col32(18, 122, 64);
        if (std::strcmp(name, "info") == 0) return rgba_col32(34, 88, 146);
        if (std::strcmp(name, "warn") == 0) return rgba_col32(174, 98, 12);
        if (std::strcmp(name, "error") == 0) return rgba_col32(186, 36, 44);
        if (std::strcmp(name, "muted") == 0) return rgba_col32(84, 92, 104);
        return rgba_col32(28, 33, 41);
    }
    if (lua_istable(L, idx)) {
        auto channel = [L, idx](int pos, double fallback) -> uint8_t {
            lua_rawgeti(L, idx, pos);
            const double val = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : fallback;
            lua_pop(L, 1);
            const double clamped = std::clamp(val, 0.0, 1.0);
            return static_cast<uint8_t>(std::lround(clamped * 255.0));
        };
        return rgba_col32(channel(1, 0.11), channel(2, 0.13), channel(3, 0.16), channel(4, 1.0));
    }
    return rgba_col32(28, 33, 41);
}

const UiDrawBridge* require_active_ui_bridge(lua_State* L) {
    if (!g_host.active_draw.bridge) {
        luaL_error(L, "ui drawing functions can only be called inside a dt.ui.panel, dt.hud.extend, or dt.hud.replace draw callback");
        return nullptr;
    }
    return g_host.active_draw.bridge;
}

std::string next_widget_id_label(const char* label) {
    ++g_host.active_draw.widget_seq;
    return std::string(label ? label : "") + "##dtui." +
        g_host.active_draw.panel_key + "." + std::to_string(g_host.active_draw.widget_seq);
}

int lua_ui_text(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* msg = luaL_checkstring(L, 1);
    const uint32_t color = parse_lua_ui_color(L, 2);
    if (bridge->text) bridge->text(bridge->user, msg, color);
    return 0;
}

int lua_ui_header(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* msg = luaL_checkstring(L, 1);
    if (bridge->header) bridge->header(bridge->user, msg);
    return 0;
}

int lua_ui_button(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = luaL_checkstring(L, 1);
    const bool active = lua_toboolean(L, 2) != 0;
    const std::string id_label = next_widget_id_label(label);
    const bool pressed = bridge->button ? bridge->button(bridge->user, id_label.c_str(), active) : false;
    lua_pushboolean(L, pressed ? 1 : 0);
    return 1;
}

int lua_ui_checkbox(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = luaL_checkstring(L, 1);
    const bool current = lua_toboolean(L, 2) != 0;
    const std::string display = std::string(current ? "[x] " : "[ ] ") + label;
    const std::string id_label = next_widget_id_label(display.c_str());
    const bool clicked = bridge->button ? bridge->button(bridge->user, id_label.c_str(), current) : false;
    const bool next_val = clicked ? !current : current;
    lua_pushboolean(L, next_val ? 1 : 0);
    lua_pushboolean(L, clicked ? 1 : 0);
    return 2;
}

bool ui_invoke_small_button(const UiDrawBridge* bridge, const char* id_label, bool active) {
    if (!bridge || !id_label) return false;
    if (bridge->small_button) return bridge->small_button(bridge->user, id_label, active);
    if (bridge->button) return bridge->button(bridge->user, id_label, active);
    return false;
}

std::string format_ui_number(double value, double step, const char* unit) {
    std::ostringstream oss;
    const bool whole = (step >= 1.0 && std::fabs(value - std::round(value)) < 1e-6);
    oss << std::fixed << std::setprecision(whole ? 0 : 2) << value;
    if (unit && *unit) {
        if (unit[0] != '%') oss << ' ';
        oss << unit;
    }
    return oss.str();
}

double snap_ui_value(double raw, double min_v, double max_v, double step) {
    const double clamped = std::clamp(raw, min_v, max_v);
    if (step > 0.0 && std::isfinite(step)) {
        const double steps = std::round((clamped - min_v) / step);
        return std::clamp(min_v + steps * step, min_v, max_v);
    }
    return clamped;
}

bool get_ui_widget_open_flag(const std::string& key, bool default_open) {
    auto it = g_host.ui_widget_open.find(key);
    if (it != g_host.ui_widget_open.end()) return it->second;
    if (g_host.ui_widget_open.size() < 512) {
        g_host.ui_widget_open.emplace(key, default_open);
    }
    return default_open;
}

void set_ui_widget_open_flag(const std::string& key, bool open) {
    auto it = g_host.ui_widget_open.find(key);
    if (it != g_host.ui_widget_open.end()) {
        it->second = open;
    } else if (g_host.ui_widget_open.size() < 512) {
        g_host.ui_widget_open.emplace(key, open);
    }
}

int lua_ui_small_button(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = luaL_checkstring(L, 1);
    const bool active = lua_toboolean(L, 2) != 0;
    const std::string id_label = next_widget_id_label(label);
    const bool pressed = ui_invoke_small_button(bridge, id_label.c_str(), active);
    lua_pushboolean(L, pressed ? 1 : 0);
    return 1;
}

int lua_ui_toggle(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = luaL_checkstring(L, 1);
    const bool current = lua_toboolean(L, 2) != 0;
    const std::string display = std::string(current ? "ON  | " : "OFF | ") + label;
    const std::string id_label = next_widget_id_label(display.c_str());
    const bool clicked = ui_invoke_small_button(bridge, id_label.c_str(), current);
    const bool next_val = clicked ? !current : current;
    lua_pushboolean(L, next_val ? 1 : 0);
    lua_pushboolean(L, clicked ? 1 : 0);
    return 2;
}

int lua_ui_slider_impl(lua_State* L, bool integer_mode) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = luaL_checkstring(L, 1);
    double value = luaL_checknumber(L, 2);
    const double min_v = luaL_checknumber(L, 3);
    const double max_v = luaL_checknumber(L, 4);
    if (!std::isfinite(value) || !std::isfinite(min_v) || !std::isfinite(max_v) || max_v <= min_v) {
        return luaL_error(L, "%s expects finite value and max > min",
                          integer_mode ? "ui.slider_int" : "ui.slider");
    }
    double step = lua_isnumber(L, 5) ? lua_tonumber(L, 5)
        : (integer_mode ? 1.0 : (max_v - min_v) * 0.05);
    if (!std::isfinite(step) || step <= 0.0) {
        step = integer_mode ? 1.0 : (max_v - min_v) * 0.05;
    }
    if (integer_mode) step = std::max(1.0, std::round(step));
    const char* unit = lua_isstring(L, 6) ? lua_tostring(L, 6) : nullptr;
    value = std::clamp(value, min_v, max_v);
    if (integer_mode) value = std::round(value);

    const std::string val_str = format_ui_number(value, step, unit);
    float frac = static_cast<float>((value - min_v) / (max_v - min_v));
    bool changed = false;

    if (bridge->slider_track) {
        const std::string track_key = next_widget_id_label("slider");
        if (bridge->slider_track(bridge->user, track_key.c_str(), &frac, label, val_str.c_str())) {
            const double raw = min_v + static_cast<double>(std::clamp(frac, 0.0f, 1.0f)) * (max_v - min_v);
            const double snapped = integer_mode
                ? std::clamp(std::round(snap_ui_value(raw, min_v, max_v, step)), min_v, max_v)
                : snap_ui_value(raw, min_v, max_v, step);
            if (std::fabs(snapped - value) > 1e-9) {
                value = snapped;
                changed = true;
            }
        }
    } else if (bridge->progress) {
        const std::string header = std::string(label) + ": " + val_str;
        bridge->progress(bridge->user, frac, header.c_str());
    }

    const std::string minus_id = next_widget_id_label("-");
    const std::string plus_id = next_widget_id_label("+");
    if (ui_invoke_small_button(bridge, minus_id.c_str(), false)) {
        value = std::clamp(value - step, min_v, max_v);
        if (integer_mode) value = std::round(value);
        changed = true;
    }
    if (bridge->same_line) bridge->same_line(bridge->user, 6.0f);
    if (ui_invoke_small_button(bridge, plus_id.c_str(), false)) {
        value = std::clamp(value + step, min_v, max_v);
        if (integer_mode) value = std::round(value);
        changed = true;
    }
    if (integer_mode) {
        lua_pushinteger(L, static_cast<lua_Integer>(std::llround(value)));
    } else {
        lua_pushnumber(L, value);
    }
    lua_pushboolean(L, changed ? 1 : 0);
    return 2;
}

int lua_ui_slider(lua_State* L) {
    return lua_ui_slider_impl(L, false);
}

int lua_ui_slider_int(lua_State* L) {
    return lua_ui_slider_impl(L, true);
}

int lua_ui_stepper(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = luaL_checkstring(L, 1);
    double value = luaL_checknumber(L, 2);
    const double min_v = luaL_checknumber(L, 3);
    const double max_v = luaL_checknumber(L, 4);
    if (!std::isfinite(value) || !std::isfinite(min_v) || !std::isfinite(max_v) || max_v <= min_v) {
        return luaL_error(L, "ui.stepper expects finite value and max > min");
    }
    double step = lua_isnumber(L, 5) ? lua_tonumber(L, 5) : 1.0;
    if (!std::isfinite(step) || step <= 0.0) step = 1.0;
    const char* unit = lua_isstring(L, 6) ? lua_tostring(L, 6) : nullptr;
    value = std::clamp(value, min_v, max_v);

    const std::string val_str = format_ui_number(value, step, unit);
    if (bridge->row) {
        bridge->row(bridge->user, label, val_str.c_str(), rgba_col32(28, 33, 41));
    } else if (bridge->text) {
        const std::string line = std::string(label) + ": " + val_str;
        bridge->text(bridge->user, line.c_str(), rgba_col32(28, 33, 41));
    }
    const std::string minus_id = next_widget_id_label("-");
    const std::string plus_id = next_widget_id_label("+");
    bool changed = false;
    if (ui_invoke_small_button(bridge, minus_id.c_str(), false)) {
        const double next_v = std::clamp(value - step, min_v, max_v);
        if (next_v != value) { value = next_v; changed = true; }
    }
    if (bridge->same_line) bridge->same_line(bridge->user, 6.0f);
    if (ui_invoke_small_button(bridge, plus_id.c_str(), false)) {
        const double next_v = std::clamp(value + step, min_v, max_v);
        if (next_v != value) { value = next_v; changed = true; }
    }
    lua_pushnumber(L, value);
    lua_pushboolean(L, changed ? 1 : 0);
    return 2;
}

int lua_ui_tabs(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    luaL_checktype(L, 1, LUA_TTABLE);
    const lua_Integer count = static_cast<lua_Integer>(lua_rawlen(L, 1));
    if (count < 1 || count > 16) {
        return luaL_error(L, "ui.tabs expects a non-empty array of 1..16 tab labels");
    }
    lua_Integer active = luaL_optinteger(L, 2, 1);
    if (active < 1 || active > count) active = 1;
    const lua_Integer per_row = luaL_optinteger(L, 3, 4);
    const lua_Integer wrap_n = std::clamp<lua_Integer>(per_row, 1, 16);

    lua_Integer next_active = active;
    bool changed = false;
    for (lua_Integer i = 1; i <= count; ++i) {
        lua_rawgeti(L, 1, i);
        const char* tab_lbl = luaL_checkstring(L, -1);
        if ((i - 1) % wrap_n != 0 && bridge->same_line) {
            bridge->same_line(bridge->user, 4.0f);
        }
        const std::string id_label = next_widget_id_label(tab_lbl);
        if (ui_invoke_small_button(bridge, id_label.c_str(), i == active)) {
            if (i != active) {
                next_active = i;
                changed = true;
            }
        }
        lua_pop(L, 1);
    }
    if (bridge->separator) bridge->separator(bridge->user);
    lua_pushinteger(L, next_active);
    lua_pushboolean(L, changed ? 1 : 0);
    return 2;
}

int lua_ui_combo(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    const lua_Integer count = static_cast<lua_Integer>(lua_rawlen(L, 2));
    if (count < 1 || count > 64) {
        return luaL_error(L, "ui.combo expects a non-empty array of 1..64 items");
    }
    lua_Integer selected = luaL_optinteger(L, 3, 1);
    if (selected < 1 || selected > count) selected = 1;

    std::vector<std::string> items;
    items.reserve(static_cast<size_t>(count));
    for (lua_Integer i = 1; i <= count; ++i) {
        lua_rawgeti(L, 2, i);
        const char* s = luaL_checkstring(L, -1);
        items.emplace_back(s ? s : "");
        lua_pop(L, 1);
    }

    const std::string state_key = g_host.active_draw.panel_key + "|combo|" + std::string(label);
    bool open = get_ui_widget_open_flag(state_key, false);

    if (bridge->row) {
        const std::string idx_text = std::to_string(selected) + " / " + std::to_string(count);
        bridge->row(bridge->user, label, idx_text.c_str(), rgba_col32(84, 92, 104));
    } else if (bridge->text) {
        bridge->text(bridge->user, label, rgba_col32(84, 92, 104));
    }

    bool changed = false;
    lua_Integer next_sel = selected;
    const std::string prev_id = next_widget_id_label("<");
    if (ui_invoke_small_button(bridge, prev_id.c_str(), false)) {
        next_sel = (selected - 2 + count) % count + 1;
        changed = (next_sel != selected);
    }
    if (bridge->same_line) bridge->same_line(bridge->user, 4.0f);
    const std::string cur_lbl = items[static_cast<size_t>(selected - 1)] + (open ? " [v]" : " [>]");
    const std::string cur_id = next_widget_id_label(cur_lbl.c_str());
    if (ui_invoke_small_button(bridge, cur_id.c_str(), open)) {
        open = !open;
        set_ui_widget_open_flag(state_key, open);
    }
    if (bridge->same_line) bridge->same_line(bridge->user, 4.0f);
    const std::string next_id = next_widget_id_label(">");
    if (ui_invoke_small_button(bridge, next_id.c_str(), false)) {
        next_sel = (selected % count) + 1;
        changed = (next_sel != selected);
    }

    if (open) {
        const float max_h = lua_isnumber(L, 4)
            ? std::clamp(static_cast<float>(lua_tonumber(L, 4)), 60.0f, 480.0f)
            : 168.0f;
        const bool use_scroll = (count > 5) && bridge->begin_scroll && bridge->end_scroll &&
            g_host.active_draw.scroll_depth < 4;
        if (use_scroll) {
            const std::string sc_id = next_widget_id_label("combo_list");
            bridge->begin_scroll(bridge->user, sc_id.c_str(), max_h);
            ++g_host.active_draw.scroll_depth;
        }
        for (lua_Integer i = 1; i <= count; ++i) {
            bool picked = false;
            if (bridge->selectable) {
                picked = bridge->selectable(bridge->user, items[static_cast<size_t>(i - 1)].c_str(),
                                            i == selected, nullptr, 0);
            } else {
                const std::string opt_lbl = (i == selected ? "* " : "  ") + items[static_cast<size_t>(i - 1)];
                const std::string opt_id = next_widget_id_label(opt_lbl.c_str());
                picked = ui_invoke_small_button(bridge, opt_id.c_str(), i == selected);
            }
            if (picked) {
                next_sel = i;
                changed = (next_sel != selected);
                open = false;
                set_ui_widget_open_flag(state_key, false);
            }
        }
        if (use_scroll && g_host.active_draw.scroll_depth > 0) {
            --g_host.active_draw.scroll_depth;
            bridge->end_scroll(bridge->user);
        }
    }

    lua_pushinteger(L, next_sel);
    lua_pushboolean(L, changed ? 1 : 0);
    return 2;
}

int lua_ui_presets(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = lua_isstring(L, 1) ? lua_tostring(L, 1) : nullptr;
    luaL_checktype(L, 2, LUA_TTABLE);
    const lua_Integer count = static_cast<lua_Integer>(lua_rawlen(L, 2));
    if (count < 1 || count > 16) {
        return luaL_error(L, "ui.presets expects a non-empty array of 1..16 options");
    }
    const bool has_current = !lua_isnoneornil(L, 3);
    if (label && *label && bridge->text) {
        bridge->text(bridge->user, label, rgba_col32(84, 92, 104));
    }

    int clicked_idx = 0;
    bool clicked_has_value = false;
    for (lua_Integer i = 1; i <= count; ++i) {
        if (i > 1 && (i - 1) % 4 != 0 && bridge->same_line) {
            bridge->same_line(bridge->user, 4.0f);
        }
        lua_rawgeti(L, 2, i);
        std::string item_label;
        bool is_active = false;
        if (lua_isstring(L, -1)) {
            item_label = lua_tostring(L, -1);
            if (has_current && lua_isinteger(L, 3) && lua_tointeger(L, 3) == i) is_active = true;
        } else if (lua_istable(L, -1)) {
            lua_getfield(L, -1, "label");
            const char* lbl = luaL_checkstring(L, -1);
            item_label = lbl ? lbl : "";
            lua_pop(L, 1);
            if (has_current) {
                lua_getfield(L, -1, "value");
                if (!lua_isnil(L, -1) && lua_compare(L, -1, 3, LUA_OPEQ)) is_active = true;
                lua_pop(L, 1);
            }
        } else {
            lua_pop(L, 1);
            return luaL_error(L, "ui.presets entries must be strings or { label = ..., value = ... } tables");
        }
        const std::string id_label = next_widget_id_label(item_label.c_str());
        if (ui_invoke_small_button(bridge, id_label.c_str(), is_active)) {
            clicked_idx = static_cast<int>(i);
            if (lua_istable(L, -1)) {
                lua_getfield(L, -1, "value");
                clicked_has_value = !lua_isnil(L, -1);
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
    }

    if (clicked_idx > 0) {
        if (clicked_has_value) {
            lua_rawgeti(L, 2, clicked_idx);
            lua_getfield(L, -1, "value");
            lua_remove(L, -2);
        } else {
            lua_pushinteger(L, clicked_idx);
        }
        lua_pushboolean(L, 1);
        return 2;
    }
    if (has_current) {
        lua_pushvalue(L, 3);
    } else {
        lua_pushnil(L);
    }
    lua_pushboolean(L, 0);
    return 2;
}

int lua_ui_row(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = luaL_checkstring(L, 1);
    const char* value = luaL_checkstring(L, 2);
    const uint32_t color = parse_lua_ui_color(L, 3);
    if (bridge->row) {
        bridge->row(bridge->user, label, value, color);
    } else if (bridge->text) {
        const std::string line = std::string(label) + ": " + value;
        bridge->text(bridge->user, line.c_str(), color);
    }
    return 0;
}

int lua_ui_badge(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* text = luaL_checkstring(L, 1);
    uint32_t bg = rgba_col32(58, 72, 92, 230);
    uint32_t fg = rgba_col32(246, 243, 236, 255);
    if (lua_isstring(L, 2)) {
        const char* kind = lua_tostring(L, 2);
        if (std::strcmp(kind, "ok") == 0 || std::strcmp(kind, "live") == 0) {
            bg = rgba_col32(24, 132, 72, 240);
        } else if (std::strcmp(kind, "warn") == 0 || std::strcmp(kind, "restart") == 0) {
            bg = rgba_col32(184, 114, 18, 240);
        } else if (std::strcmp(kind, "error") == 0) {
            bg = rgba_col32(182, 38, 44, 240);
        } else if (std::strcmp(kind, "info") == 0) {
            bg = rgba_col32(38, 92, 148, 240);
        } else if (std::strcmp(kind, "muted") == 0) {
            bg = rgba_col32(110, 116, 126, 225);
        }
    } else if (lua_istable(L, 2)) {
        bg = parse_lua_ui_color(L, 2);
    }
    if (bridge->badge) {
        bridge->badge(bridge->user, text, bg, fg);
    } else if (bridge->text) {
        const std::string fallback = "[" + std::string(text) + "]";
        bridge->text(bridge->user, fallback.c_str(), bg);
    }
    return 0;
}

int lua_ui_banner(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* msg = luaL_checkstring(L, 1);
    int kind = 0;
    if (lua_isstring(L, 2)) {
        const char* k = lua_tostring(L, 2);
        if (std::strcmp(k, "ok") == 0) kind = 1;
        else if (std::strcmp(k, "warn") == 0) kind = 2;
        else if (std::strcmp(k, "error") == 0) kind = 3;
    }
    if (bridge->banner) {
        bridge->banner(bridge->user, msg, kind);
    } else if (bridge->text) {
        bridge->text(bridge->user, msg, parse_lua_ui_color(L, 2));
    }
    return 0;
}

int lua_ui_section(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* title = luaL_checkstring(L, 1);
    const bool default_open = lua_isnoneornil(L, 2) ? false : (lua_toboolean(L, 2) != 0);
    const std::string state_key = g_host.active_draw.panel_key + "|sec|" + std::string(title);
    bool open = get_ui_widget_open_flag(state_key, default_open);
    const std::string lbl = std::string(open ? "[-] " : "[+] ") + title;
    const std::string id_label = next_widget_id_label(lbl.c_str());
    if (ui_invoke_small_button(bridge, id_label.c_str(), open)) {
        open = !open;
        set_ui_widget_open_flag(state_key, open);
    }
    lua_pushboolean(L, open ? 1 : 0);
    return 1;
}

int lua_ui_begin_scroll(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* id = luaL_checkstring(L, 1);
    const double height = luaL_checknumber(L, 2);
    if (!std::isfinite(height) || height < 20.0 || height > 2000.0) {
        return luaL_error(L, "ui.begin_scroll expects finite height between 20 and 2000");
    }
    if (!bridge->begin_scroll || !bridge->end_scroll || g_host.active_draw.scroll_depth >= 4) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const std::string child_id = next_widget_id_label(id);
    const bool visible = bridge->begin_scroll(bridge->user, child_id.c_str(), static_cast<float>(height));
    ++g_host.active_draw.scroll_depth;
    lua_pushboolean(L, visible ? 1 : 0);
    return 1;
}

int lua_ui_end_scroll(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    if (g_host.active_draw.scroll_depth > 0) {
        --g_host.active_draw.scroll_depth;
        if (bridge->end_scroll) bridge->end_scroll(bridge->user);
    }
    return 0;
}

uint32_t rgb01_to_col32(double r, double g, double b) {
    const auto c = [](double v) -> uint8_t {
        if (!std::isfinite(v)) return 0;
        return static_cast<uint8_t>(std::lround(std::clamp(v, 0.0, 1.0) * 255.0));
    };
    return rgba_col32(c(r), c(g), c(b), 255);
}

int lua_ui_color_swatch(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = lua_isstring(L, 1) ? lua_tostring(L, 1) : "";
    double r = 0.0, g = 0.0, b = 0.0;
    float size = 0.0f;
    if (lua_istable(L, 2)) {
        lua_rawgeti(L, 2, 1); r = luaL_checknumber(L, -1); lua_pop(L, 1);
        lua_rawgeti(L, 2, 2); g = luaL_checknumber(L, -1); lua_pop(L, 1);
        lua_rawgeti(L, 2, 3); b = luaL_checknumber(L, -1); lua_pop(L, 1);
        if (lua_isnumber(L, 3)) size = static_cast<float>(lua_tonumber(L, 3));
    } else {
        r = luaL_checknumber(L, 2);
        g = luaL_checknumber(L, 3);
        b = luaL_checknumber(L, 4);
        if (lua_isnumber(L, 5)) size = static_cast<float>(lua_tonumber(L, 5));
    }
    if (!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b)) {
        return luaL_error(L, "ui.color_swatch expects finite RGB values in 0..1");
    }
    const uint32_t col = rgb01_to_col32(r, g, b);
    if (bridge->color_swatch) {
        bridge->color_swatch(bridge->user, label, col, size);
    } else if (bridge->text && label && *label) {
        bridge->text(bridge->user, label, col);
    }
    return 0;
}

int lua_ui_color_picker(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = luaL_checkstring(L, 1);
    double r = luaL_checknumber(L, 2);
    double g = luaL_checknumber(L, 3);
    double b = luaL_checknumber(L, 4);
    if (!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b)) {
        return luaL_error(L, "ui.color_picker expects finite RGB values in 0..1");
    }
    r = std::clamp(r, 0.0, 1.0);
    g = std::clamp(g, 0.0, 1.0);
    b = std::clamp(b, 0.0, 1.0);
    bool changed = false;

    const int ri = static_cast<int>(std::lround(r * 255.0));
    const int gi = static_cast<int>(std::lround(g * 255.0));
    const int bi = static_cast<int>(std::lround(b * 255.0));
    char hex_buf[96]{};
    std::snprintf(hex_buf, sizeof(hex_buf), "%s  #%02X%02X%02X (%d, %d, %d)",
                  label, ri, gi, bi, ri, gi, bi);
    if (bridge->color_swatch) {
        bridge->color_swatch(bridge->user, hex_buf, rgb01_to_col32(r, g, b), 0.0f);
    } else if (bridge->text) {
        bridge->text(bridge->user, hex_buf, rgb01_to_col32(r, g, b));
    }

    struct SwatchPreset { const char* name; double r, g, b; };
    static constexpr SwatchPreset kSwatches[] = {
        {"Red", 0.85, 0.16, 0.14},
        {"Amber", 0.90, 0.56, 0.08},
        {"Green", 0.16, 0.56, 0.28},
        {"Teal", 0.12, 0.56, 0.66},
        {"Slate", 0.24, 0.30, 0.38},
        {"White", 0.92, 0.92, 0.89},
    };
    for (size_t i = 0; i < sizeof(kSwatches) / sizeof(kSwatches[0]); ++i) {
        if (i > 0 && bridge->same_line) bridge->same_line(bridge->user, 4.0f);
        const std::string sid = next_widget_id_label(kSwatches[i].name);
        if (ui_invoke_small_button(bridge, sid.c_str(), false)) {
            r = kSwatches[i].r; g = kSwatches[i].g; b = kSwatches[i].b;
            changed = true;
        }
    }

    auto channel_slider = [&](const char* cname, double& ch) {
        double v255 = std::round(ch * 255.0);
        const std::string vstr = std::to_string(static_cast<int>(v255));
        float frac = static_cast<float>(v255 / 255.0);
        if (bridge->slider_track) {
            const std::string tk = next_widget_id_label(cname);
            if (bridge->slider_track(bridge->user, tk.c_str(), &frac, cname, vstr.c_str())) {
                const double nv = std::clamp(std::round(static_cast<double>(frac) * 255.0), 0.0, 255.0);
                if (nv != v255) { v255 = nv; ch = v255 / 255.0; changed = true; }
            }
        } else if (bridge->progress) {
            const std::string lbl = std::string(cname) + ": " + vstr;
            bridge->progress(bridge->user, frac, lbl.c_str());
        }
        const std::string mid = next_widget_id_label("-");
        const std::string pid = next_widget_id_label("+");
        if (ui_invoke_small_button(bridge, mid.c_str(), false)) {
            v255 = std::clamp(v255 - 5.0, 0.0, 255.0); ch = v255 / 255.0; changed = true;
        }
        if (bridge->same_line) bridge->same_line(bridge->user, 4.0f);
        if (ui_invoke_small_button(bridge, pid.c_str(), false)) {
            v255 = std::clamp(v255 + 5.0, 0.0, 255.0); ch = v255 / 255.0; changed = true;
        }
    };
    channel_slider("Red", r);
    channel_slider("Green", g);
    channel_slider("Blue", b);

    lua_pushnumber(L, r);
    lua_pushnumber(L, g);
    lua_pushnumber(L, b);
    lua_pushboolean(L, changed ? 1 : 0);
    return 4;
}

int lua_ui_progress(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const double frac = luaL_checknumber(L, 1);
    const char* label = lua_isstring(L, 2) ? lua_tostring(L, 2) : nullptr;
    const float clamped = std::isfinite(frac) ? static_cast<float>(std::clamp(frac, 0.0, 1.0)) : 0.0f;
    if (!lua_isnoneornil(L, 3) && bridge->progress_colored) {
        bridge->progress_colored(bridge->user, clamped, label, parse_lua_ui_color(L, 3));
    } else if (bridge->progress) {
        bridge->progress(bridge->user, clamped, label);
    }
    return 0;
}

int lua_ui_separator(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    if (bridge->separator) bridge->separator(bridge->user);
    return 0;
}

int lua_ui_same_line(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const float spacing = lua_isnumber(L, 1) ? static_cast<float>(lua_tonumber(L, 1)) : -1.0f;
    if (bridge->same_line) bridge->same_line(bridge->user, spacing);
    return 0;
}

int lua_ui_is_hovered(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const bool hovered = bridge->is_hovered ? bridge->is_hovered(bridge->user) : false;
    lua_pushboolean(L, hovered ? 1 : 0);
    return 1;
}

int lua_ui_tooltip(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* text = luaL_checkstring(L, 1);
    const bool hovered = bridge->is_hovered ? bridge->is_hovered(bridge->user) : false;
    if (hovered && bridge->tooltip && text && *text) {
        bridge->tooltip(bridge->user, text);
    }
    lua_pushboolean(L, hovered ? 1 : 0);
    return 1;
}

int lua_ui_selectable(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = luaL_checkstring(L, 1);
    const bool selected = !lua_isnoneornil(L, 2) && (lua_toboolean(L, 2) != 0);
    const char* right_text = lua_isstring(L, 3) ? lua_tostring(L, 3) : nullptr;
    const uint32_t right_rgba = lua_isnoneornil(L, 4) ? 0u : parse_lua_ui_color(L, 4);
    bool clicked = false;
    if (bridge->selectable) {
        clicked = bridge->selectable(bridge->user, label, selected, right_text, right_rgba);
    } else {
        std::string full = (selected ? "* " : "  ") + std::string(label);
        if (right_text && *right_text) full += "  [" + std::string(right_text) + "]";
        const std::string id_label = next_widget_id_label(full.c_str());
        clicked = ui_invoke_small_button(bridge, id_label.c_str(), selected);
    }
    lua_pushboolean(L, clicked ? 1 : 0);
    return 1;
}

int lua_ui_listbox(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = lua_isstring(L, 1) ? lua_tostring(L, 1) : nullptr;
    luaL_checktype(L, 2, LUA_TTABLE);
    const lua_Integer count = static_cast<lua_Integer>(lua_rawlen(L, 2));
    if (count < 0 || count > 256) {
        return luaL_error(L, "ui.listbox expects an array of 0..256 items");
    }
    lua_Integer selected = luaL_optinteger(L, 3, 1);
    if (count > 0 && (selected < 1 || selected > count)) selected = 1;
    const float height = lua_isnumber(L, 4)
        ? std::clamp(static_cast<float>(lua_tonumber(L, 4)), 44.0f, 480.0f)
        : 140.0f;

    if (label && *label) {
        const std::string count_txt = count > 0
            ? (std::to_string(selected) + " / " + std::to_string(count))
            : "0";
        if (bridge->row) bridge->row(bridge->user, label, count_txt.c_str(), rgba_col32(84, 92, 104));
        else if (bridge->text) bridge->text(bridge->user, label, rgba_col32(84, 92, 104));
    }

    const bool use_scroll = bridge->begin_scroll && bridge->end_scroll && g_host.active_draw.scroll_depth < 4;
    if (use_scroll) {
        const std::string sc_id = next_widget_id_label(label ? label : "listbox");
        bridge->begin_scroll(bridge->user, sc_id.c_str(), height);
        ++g_host.active_draw.scroll_depth;
    }

    lua_Integer next_sel = selected;
    bool changed = false;
    for (lua_Integer i = 1; i <= count; ++i) {
        lua_rawgeti(L, 2, i);
        std::string item_lbl;
        std::string item_right;
        uint32_t right_col = 0;
        if (lua_isstring(L, -1)) {
            item_lbl = lua_tostring(L, -1);
        } else if (lua_istable(L, -1)) {
            lua_getfield(L, -1, "label");
            if (lua_isstring(L, -1)) item_lbl = lua_tostring(L, -1);
            lua_pop(L, 1);
            lua_getfield(L, -1, "right");
            if (lua_isstring(L, -1)) item_right = lua_tostring(L, -1);
            lua_pop(L, 1);
            lua_getfield(L, -1, "color");
            if (!lua_isnil(L, -1)) right_col = parse_lua_ui_color(L, -1);
            lua_pop(L, 1);
        } else {
            lua_pop(L, 1);
            if (use_scroll && g_host.active_draw.scroll_depth > 0) {
                --g_host.active_draw.scroll_depth;
                bridge->end_scroll(bridge->user);
            }
            return luaL_error(L, "ui.listbox item #%d must be a string or table", static_cast<int>(i));
        }
        lua_pop(L, 1);

        bool clicked = false;
        if (bridge->selectable) {
            clicked = bridge->selectable(bridge->user, item_lbl.c_str(), i == selected,
                                         item_right.empty() ? nullptr : item_right.c_str(), right_col);
        } else {
            std::string full = (i == selected ? "* " : "  ") + item_lbl;
            if (!item_right.empty()) full += " (" + item_right + ")";
            const std::string id_label = next_widget_id_label(full.c_str());
            clicked = ui_invoke_small_button(bridge, id_label.c_str(), i == selected);
        }
        if (clicked) {
            next_sel = i;
            changed = (next_sel != selected);
        }
    }

    if (use_scroll && g_host.active_draw.scroll_depth > 0) {
        --g_host.active_draw.scroll_depth;
        bridge->end_scroll(bridge->user);
    }

    lua_pushinteger(L, count > 0 ? next_sel : 0);
    lua_pushboolean(L, changed ? 1 : 0);
    return 2;
}

int lua_ui_multi_select(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = lua_isstring(L, 1) ? lua_tostring(L, 1) : nullptr;
    luaL_checktype(L, 2, LUA_TTABLE);
    luaL_checktype(L, 3, LUA_TTABLE);
    const lua_Integer count = static_cast<lua_Integer>(lua_rawlen(L, 2));
    if (count < 0 || count > 256) {
        return luaL_error(L, "ui.multi_select expects an array of 0..256 items");
    }
    const float height = lua_isnumber(L, 4)
        ? std::clamp(static_cast<float>(lua_tonumber(L, 4)), 44.0f, 480.0f)
        : 140.0f;

    int selected_count = 0;
    struct MultiItem {
        std::string key;
        std::string label;
        std::string right;
        bool has_key = false;
        bool selected = false;
    };
    std::vector<MultiItem> items;
    items.reserve(static_cast<size_t>(count));
    for (lua_Integer i = 1; i <= count; ++i) {
        MultiItem it{};
        lua_rawgeti(L, 2, i);
        if (lua_isstring(L, -1)) {
            it.label = lua_tostring(L, -1);
        } else if (lua_istable(L, -1)) {
            lua_getfield(L, -1, "key");
            if (lua_isstring(L, -1)) { it.key = lua_tostring(L, -1); it.has_key = true; }
            lua_pop(L, 1);
            lua_getfield(L, -1, "label");
            if (lua_isstring(L, -1)) it.label = lua_tostring(L, -1);
            else it.label = it.key;
            lua_pop(L, 1);
            lua_getfield(L, -1, "right");
            if (lua_isstring(L, -1)) it.right = lua_tostring(L, -1);
            lua_pop(L, 1);
        }
        lua_pop(L, 1);

        if (it.has_key) {
            lua_getfield(L, 3, it.key.c_str());
        } else {
            lua_rawgeti(L, 3, i);
        }
        it.selected = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
        if (it.selected) ++selected_count;
        items.push_back(std::move(it));
    }

    if (label && *label) {
        const std::string cnt = std::to_string(selected_count) + " / " + std::to_string(count);
        if (bridge->row) bridge->row(bridge->user, label, cnt.c_str(), rgba_col32(84, 92, 104));
        else if (bridge->text) bridge->text(bridge->user, label, rgba_col32(84, 92, 104));
    }

    const bool use_scroll = bridge->begin_scroll && bridge->end_scroll && g_host.active_draw.scroll_depth < 4;
    if (use_scroll) {
        const std::string sc_id = next_widget_id_label(label ? label : "multi_select");
        bridge->begin_scroll(bridge->user, sc_id.c_str(), height);
        ++g_host.active_draw.scroll_depth;
    }

    bool any_changed = false;
    int changed_idx = 0;
    for (lua_Integer i = 1; i <= count; ++i) {
        auto& it = items[static_cast<size_t>(i - 1)];
        const std::string row_lbl = std::string(it.selected ? "[x] " : "[ ] ") + it.label;
        bool clicked = false;
        if (bridge->selectable) {
            clicked = bridge->selectable(bridge->user, row_lbl.c_str(), it.selected,
                                         it.right.empty() ? nullptr : it.right.c_str(), 0);
        } else {
            const std::string id_label = next_widget_id_label(row_lbl.c_str());
            clicked = ui_invoke_small_button(bridge, id_label.c_str(), it.selected);
        }
        if (clicked) {
            it.selected = !it.selected;
            any_changed = true;
            changed_idx = static_cast<int>(i);
            lua_pushboolean(L, it.selected ? 1 : 0);
            if (it.has_key) lua_setfield(L, 3, it.key.c_str());
            else lua_rawseti(L, 3, i);
        }
    }

    if (use_scroll && g_host.active_draw.scroll_depth > 0) {
        --g_host.active_draw.scroll_depth;
        bridge->end_scroll(bridge->user);
    }

    if (any_changed) {
        const auto& ch = items[static_cast<size_t>(changed_idx - 1)];
        if (ch.has_key) lua_pushstring(L, ch.key.c_str());
        else lua_pushinteger(L, changed_idx);
    } else {
        lua_pushnil(L);
    }
    lua_pushboolean(L, any_changed ? 1 : 0);
    return 2;
}

int lua_ui_segmented(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = lua_isstring(L, 1) ? lua_tostring(L, 1) : nullptr;
    luaL_checktype(L, 2, LUA_TTABLE);
    const lua_Integer count = static_cast<lua_Integer>(lua_rawlen(L, 2));
    if (count < 1 || count > 8) {
        return luaL_error(L, "ui.segmented expects an array of 1..8 items");
    }
    lua_Integer selected = luaL_optinteger(L, 3, 1);
    if (selected < 1 || selected > count) selected = 1;

    std::vector<std::string> items;
    std::vector<const char*> ptrs;
    items.reserve(static_cast<size_t>(count));
    ptrs.reserve(static_cast<size_t>(count));
    for (lua_Integer i = 1; i <= count; ++i) {
        lua_rawgeti(L, 2, i);
        items.emplace_back(luaL_checkstring(L, -1));
        lua_pop(L, 1);
    }
    for (const auto& s : items) ptrs.push_back(s.c_str());

    if (label && *label && bridge->text) {
        bridge->text(bridge->user, label, rgba_col32(84, 92, 104));
    }

    lua_Integer next_sel = selected;
    bool changed = false;
    if (bridge->segmented) {
        const int clicked = bridge->segmented(bridge->user, ptrs.data(), static_cast<int>(count),
                                              static_cast<int>(selected - 1));
        if (clicked >= 0 && clicked < count) {
            next_sel = clicked + 1;
            changed = (next_sel != selected);
        }
    } else {
        for (lua_Integer i = 1; i <= count; ++i) {
            if (i > 1 && bridge->same_line) bridge->same_line(bridge->user, 4.0f);
            const std::string id_label = next_widget_id_label(items[static_cast<size_t>(i - 1)].c_str());
            if (ui_invoke_small_button(bridge, id_label.c_str(), i == selected)) {
                next_sel = i;
                changed = (next_sel != selected);
            }
        }
    }
    lua_pushinteger(L, next_sel);
    lua_pushboolean(L, changed ? 1 : 0);
    return 2;
}

int lua_ui_drag_number(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = luaL_checkstring(L, 1);
    double value = luaL_checknumber(L, 2);
    const double speed = lua_isnumber(L, 3) ? std::max(1e-6, std::fabs(lua_tonumber(L, 3))) : 1.0;
    const double min_v = lua_isnumber(L, 4) ? lua_tonumber(L, 4) : -1e9;
    const double max_v = lua_isnumber(L, 5) ? lua_tonumber(L, 5) : 1e9;
    const char* unit = lua_isstring(L, 6) ? lua_tostring(L, 6) : nullptr;
    if (!std::isfinite(value) || !std::isfinite(min_v) || !std::isfinite(max_v) || max_v < min_v) {
        return luaL_error(L, "ui.drag_number expects finite bounds with max >= min");
    }
    value = std::clamp(value, min_v, max_v);
    bool changed = false;
    const std::string fmt = format_ui_number(value, speed, unit);
    if (bridge->drag_number) {
        const std::string key = next_widget_id_label("drag");
        double next_val = value;
        if (bridge->drag_number(bridge->user, key.c_str(), label, &next_val, speed, min_v, max_v, fmt.c_str())) {
            const double snapped = snap_ui_value(next_val, min_v, max_v, speed);
            if (std::fabs(snapped - value) > 1e-9) {
                value = snapped;
                changed = true;
            }
        }
    } else {
        if (bridge->row) bridge->row(bridge->user, label, fmt.c_str(), rgba_col32(28, 33, 41));
        const std::string minus_id = next_widget_id_label("-");
        const std::string plus_id = next_widget_id_label("+");
        if (ui_invoke_small_button(bridge, minus_id.c_str(), false)) {
            value = std::clamp(value - speed, min_v, max_v);
            changed = true;
        }
        if (bridge->same_line) bridge->same_line(bridge->user, 4.0f);
        if (ui_invoke_small_button(bridge, plus_id.c_str(), false)) {
            value = std::clamp(value + speed, min_v, max_v);
            changed = true;
        }
    }
    lua_pushnumber(L, value);
    lua_pushboolean(L, changed ? 1 : 0);
    return 2;
}

int lua_ui_input_text(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = luaL_checkstring(L, 1);
    std::string text = lua_isstring(L, 2) ? lua_tostring(L, 2) : "";
    const size_t max_len = lua_isnumber(L, 3)
        ? static_cast<size_t>(std::clamp<lua_Integer>(lua_tointeger(L, 3), 1, 256))
        : 64u;
    if (text.size() > max_len) text.resize(max_len);
    int flags = 0;
    if (bridge->input_text) {
        const std::string key = next_widget_id_label("input");
        flags = bridge->input_text(bridge->user, key.c_str(), label, text, max_len);
    } else if (bridge->row) {
        bridge->row(bridge->user, label, text.c_str(), rgba_col32(28, 33, 41));
    }
    lua_pushlstring(L, text.data(), text.size());
    lua_pushboolean(L, (flags & 1) ? 1 : 0);
    lua_pushboolean(L, (flags & 2) ? 1 : 0);
    return 3;
}

int lua_ui_keybind(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = luaL_checkstring(L, 1);
    std::string combo = lua_isstring(L, 2) ? lua_tostring(L, 2) : "";
    bool changed = false;
    if (bridge->keybind) {
        const std::string key = next_widget_id_label("keybind");
        changed = bridge->keybind(bridge->user, key.c_str(), label, combo);
    } else if (bridge->row) {
        bridge->row(bridge->user, label, combo.empty() ? "Off" : combo.c_str(), rgba_col32(28, 33, 41));
    }
    lua_pushlstring(L, combo.data(), combo.size());
    lua_pushboolean(L, changed ? 1 : 0);
    return 2;
}

int lua_ui_table(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    luaL_checktype(L, 1, LUA_TTABLE);
    luaL_checktype(L, 2, LUA_TTABLE);
    const int col_count = static_cast<int>(lua_rawlen(L, 1));
    const int row_count = static_cast<int>(lua_rawlen(L, 2));
    if (col_count < 1 || col_count > 8) {
        return luaL_error(L, "ui.table expects 1..8 columns");
    }
    if (row_count < 0 || row_count > 256) {
        return luaL_error(L, "ui.table expects 0..256 rows");
    }

    std::vector<std::string> header_storage;
    std::vector<const char*> header_ptrs;
    header_storage.reserve(static_cast<size_t>(col_count));
    for (int c = 1; c <= col_count; ++c) {
        lua_rawgeti(L, 1, c);
        header_storage.emplace_back(lua_isstring(L, -1) ? lua_tostring(L, -1) : "");
        lua_pop(L, 1);
    }
    for (const auto& h : header_storage) header_ptrs.push_back(h.c_str());

    std::vector<std::string> cell_storage(static_cast<size_t>(row_count * col_count));
    std::vector<const char*> cell_ptrs(static_cast<size_t>(row_count * col_count));
    for (int r = 1; r <= row_count; ++r) {
        lua_rawgeti(L, 2, r);
        if (lua_istable(L, -1)) {
            for (int c = 1; c <= col_count; ++c) {
                lua_rawgeti(L, -1, c);
                const size_t idx = static_cast<size_t>((r - 1) * col_count + (c - 1));
                if (lua_isstring(L, -1)) cell_storage[idx] = lua_tostring(L, -1);
                else if (lua_isnumber(L, -1)) cell_storage[idx] = format_ui_number(lua_tonumber(L, -1), 0.1, nullptr);
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
    }
    for (size_t i = 0; i < cell_storage.size(); ++i) cell_ptrs[i] = cell_storage[i].c_str();

    float max_height = 0.0f;
    int selected_row = 0;
    std::vector<float> weights;
    std::string id_key;
    if (lua_istable(L, 3)) {
        lua_getfield(L, 3, "height");
        if (lua_isnumber(L, -1)) max_height = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 3, "selected");
        if (lua_isnumber(L, -1)) selected_row = static_cast<int>(lua_tointeger(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 3, "id");
        if (lua_isstring(L, -1)) id_key = lua_tostring(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 3, "widths");
        if (lua_istable(L, -1)) {
            weights.assign(static_cast<size_t>(col_count), 1.0f);
            for (int c = 1; c <= col_count; ++c) {
                lua_rawgeti(L, -1, c);
                if (lua_isnumber(L, -1)) weights[static_cast<size_t>(c - 1)] = std::max(0.1f, static_cast<float>(lua_tonumber(L, -1)));
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
    }
    const std::string full_id = next_widget_id_label(id_key.empty() ? "table" : id_key.c_str());

    int clicked_row = 0;
    if (bridge->table) {
        clicked_row = bridge->table(bridge->user, full_id.c_str(), header_ptrs.data(), col_count,
                                    weights.empty() ? nullptr : weights.data(),
                                    cell_ptrs.empty() ? nullptr : cell_ptrs.data(),
                                    row_count, selected_row, max_height);
    } else if (bridge->text) {
        for (int r = 0; r < row_count; ++r) {
            std::string line;
            for (int c = 0; c < col_count; ++c) {
                if (c > 0) line += " | ";
                line += cell_storage[static_cast<size_t>(r * col_count + c)];
            }
            bridge->text(bridge->user, line.c_str(), rgba_col32(28, 33, 41));
        }
    }
    if (clicked_row > 0) lua_pushinteger(L, clicked_row);
    else lua_pushnil(L);
    return 1;
}

int lua_ui_begin_card(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* title = lua_isstring(L, 1) ? lua_tostring(L, 1) : "";
    const char* subtitle = lua_isstring(L, 2) ? lua_tostring(L, 2) : nullptr;
    int kind = 4;
    if (lua_isstring(L, 3)) {
        const char* k = lua_tostring(L, 3);
        if (std::strcmp(k, "info") == 0) kind = 0;
        else if (std::strcmp(k, "ok") == 0) kind = 1;
        else if (std::strcmp(k, "warn") == 0) kind = 2;
        else if (std::strcmp(k, "error") == 0) kind = 3;
    }
    if (bridge->begin_card && g_host.active_draw.card_depth < 4) {
        bridge->begin_card(bridge->user, title, subtitle, kind);
        ++g_host.active_draw.card_depth;
    } else if (bridge->header && title && *title) {
        bridge->header(bridge->user, title);
    }
    return 0;
}

int lua_ui_end_card(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    if (g_host.active_draw.card_depth > 0) {
        --g_host.active_draw.card_depth;
        if (bridge->end_card) bridge->end_card(bridge->user);
    }
    return 0;
}

int lua_ui_begin_columns(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const int count = static_cast<int>(std::clamp<lua_Integer>(luaL_optinteger(L, 1, 2), 1, 4));
    if (bridge->begin_columns && bridge->end_columns && g_host.active_draw.col_depth < 2) {
        bridge->begin_columns(bridge->user, count);
        ++g_host.active_draw.col_depth;
    }
    return 0;
}

int lua_ui_next_column(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    if (g_host.active_draw.col_depth > 0 && bridge->next_column) {
        bridge->next_column(bridge->user);
    }
    return 0;
}

int lua_ui_end_columns(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    if (g_host.active_draw.col_depth > 0) {
        --g_host.active_draw.col_depth;
        if (bridge->end_columns) bridge->end_columns(bridge->user);
    }
    return 0;
}

int lua_ui_plot_impl(lua_State* L, bool bars) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = lua_isstring(L, 1) ? lua_tostring(L, 1) : nullptr;
    luaL_checktype(L, 2, LUA_TTABLE);
    const int count = static_cast<int>(std::min<lua_Integer>(lua_rawlen(L, 2), 256));
    std::vector<float> vals;
    vals.reserve(static_cast<size_t>(count));
    for (int i = 1; i <= count; ++i) {
        lua_rawgeti(L, 2, i);
        vals.push_back(lua_isnumber(L, -1) ? static_cast<float>(lua_tonumber(L, -1)) : 0.0f);
        lua_pop(L, 1);
    }
    float min_v = std::numeric_limits<float>::quiet_NaN();
    float max_v = std::numeric_limits<float>::quiet_NaN();
    float height = 68.0f;
    uint32_t rgba = 0;
    std::string overlay;
    if (lua_istable(L, 3)) {
        lua_getfield(L, 3, "min");
        if (lua_isnumber(L, -1)) min_v = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 3, "max");
        if (lua_isnumber(L, -1)) max_v = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 3, "height");
        if (lua_isnumber(L, -1)) height = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 3, "color");
        if (!lua_isnil(L, -1)) rgba = parse_lua_ui_color(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 3, "overlay");
        if (lua_isstring(L, -1)) overlay = lua_tostring(L, -1);
        lua_pop(L, 1);
    }
    if (bridge->plot) {
        bridge->plot(bridge->user, label, vals.empty() ? nullptr : vals.data(), count, bars,
                     min_v, max_v, height, rgba, overlay.empty() ? nullptr : overlay.c_str());
    }
    return 0;
}

int lua_ui_plot_lines(lua_State* L) { return lua_ui_plot_impl(L, false); }
int lua_ui_plot_bars(lua_State* L) { return lua_ui_plot_impl(L, true); }

void parse_lua_canvas_cmds(lua_State* L, int table_idx, std::vector<UiCanvasCmd>& cmds) {
    const int abs_idx = lua_absindex(L, table_idx);
    const int n = static_cast<int>(std::min<lua_Integer>(lua_rawlen(L, abs_idx), 512));
    cmds.reserve(static_cast<size_t>(n));
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, abs_idx, i);
        if (lua_istable(L, -1)) {
            lua_rawgeti(L, -1, 1);
            const char* kind = lua_isstring(L, -1) ? lua_tostring(L, -1) : nullptr;
            lua_pop(L, 1);
            auto num_at = [L](int pos, float def = 0.0f) {
                lua_rawgeti(L, -1, pos);
                const float v = lua_isnumber(L, -1) ? static_cast<float>(lua_tonumber(L, -1)) : def;
                lua_pop(L, 1);
                return std::isfinite(v) ? v : def;
            };
            auto col_at = [L](int pos) {
                lua_rawgeti(L, -1, pos);
                const uint32_t c = parse_lua_ui_color(L, -1);
                lua_pop(L, 1);
                return c;
            };
            if (kind) {
                UiCanvasCmd cmd{};
                if (std::strcmp(kind, "clear") == 0) {
                    cmd.kind = UiCanvasCmd::Clear;
                    lua_rawgeti(L, -1, 2);
                    cmd.rgba = lua_isnil(L, -1) ? 0u : parse_lua_ui_color(L, -1);
                    lua_pop(L, 1);
                    cmd.param = num_at(3, 5.0f);
                    cmds.push_back(std::move(cmd));
                } else if (std::strcmp(kind, "rect") == 0) {
                    cmd.kind = UiCanvasCmd::Rect;
                    cmd.x0 = num_at(2); cmd.y0 = num_at(3); cmd.x1 = num_at(4); cmd.y1 = num_at(5);
                    cmd.rgba = col_at(6); cmd.param = num_at(7, 0.0f);
                    cmds.push_back(std::move(cmd));
                } else if (std::strcmp(kind, "border") == 0) {
                    cmd.kind = UiCanvasCmd::Border;
                    cmd.x0 = num_at(2); cmd.y0 = num_at(3); cmd.x1 = num_at(4); cmd.y1 = num_at(5);
                    cmd.rgba = col_at(6); cmd.param = num_at(7, 1.5f);
                    cmds.push_back(std::move(cmd));
                } else if (std::strcmp(kind, "line") == 0) {
                    cmd.kind = UiCanvasCmd::Line;
                    cmd.x0 = num_at(2); cmd.y0 = num_at(3); cmd.x1 = num_at(4); cmd.y1 = num_at(5);
                    cmd.rgba = col_at(6); cmd.param = num_at(7, 1.8f);
                    cmds.push_back(std::move(cmd));
                } else if (std::strcmp(kind, "dot") == 0) {
                    cmd.kind = UiCanvasCmd::Dot;
                    cmd.x0 = num_at(2); cmd.y0 = num_at(3); cmd.param = num_at(4, 3.5f);
                    cmd.rgba = col_at(5);
                    cmds.push_back(std::move(cmd));
                } else if (std::strcmp(kind, "circle") == 0) {
                    cmd.kind = UiCanvasCmd::Circle;
                    cmd.x0 = num_at(2); cmd.y0 = num_at(3); cmd.param = num_at(4, 12.0f);
                    cmd.rgba = col_at(5);
                    cmds.push_back(std::move(cmd));
                } else if (std::strcmp(kind, "ring") == 0) {
                    cmd.kind = UiCanvasCmd::Ring;
                    cmd.x0 = num_at(2); cmd.y0 = num_at(3);
                    cmd.x1 = num_at(4, 8.0f); cmd.y1 = num_at(5, 12.0f);
                    cmd.rgba = col_at(6);
                    cmds.push_back(std::move(cmd));
                } else if (std::strcmp(kind, "arc") == 0) {
                    cmd.kind = UiCanvasCmd::Arc;
                    cmd.x0 = num_at(2); cmd.y0 = num_at(3);
                    cmd.x1 = num_at(4, 8.0f); cmd.y1 = num_at(5, 12.0f);
                    cmd.param = num_at(6, 0.0f); cmd.param2 = num_at(7, 90.0f);
                    cmd.rgba = col_at(8);
                    cmds.push_back(std::move(cmd));
                } else if (std::strcmp(kind, "tri") == 0) {
                    cmd.kind = UiCanvasCmd::Tri;
                    cmd.x0 = num_at(2); cmd.y0 = num_at(3);
                    cmd.x1 = num_at(4); cmd.y1 = num_at(5);
                    cmd.param = num_at(6); cmd.param2 = num_at(7);
                    cmd.rgba = col_at(8);
                    cmds.push_back(std::move(cmd));
                } else if (std::strcmp(kind, "text") == 0) {
                    cmd.kind = UiCanvasCmd::Text;
                    cmd.x0 = num_at(2); cmd.y0 = num_at(3);
                    lua_rawgeti(L, -1, 4);
                    if (lua_isstring(L, -1)) cmd.text = lua_tostring(L, -1);
                    lua_pop(L, 1);
                    lua_rawgeti(L, -1, 5);
                    cmd.rgba = lua_isnil(L, -1) ? 0u : parse_lua_ui_color(L, -1);
                    lua_pop(L, 1);
                    lua_rawgeti(L, -1, 6);
                    if (lua_isstring(L, -1)) {
                        const char* al = lua_tostring(L, -1);
                        if (al && std::strcmp(al, "center") == 0) cmd.align = 1;
                        else if (al && std::strcmp(al, "right") == 0) cmd.align = 2;
                    }
                    lua_pop(L, 1);
                    cmds.push_back(std::move(cmd));
                }
            }
        }
        lua_pop(L, 1);
    }
}

int lua_ui_canvas(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* id = luaL_checkstring(L, 1);
    const float width = static_cast<float>(luaL_checknumber(L, 2));
    const float height = static_cast<float>(luaL_checknumber(L, 3));
    luaL_checktype(L, 4, LUA_TTABLE);
    if (!std::isfinite(width) || !std::isfinite(height)) {
        return luaL_error(L, "ui.canvas expects finite width and height");
    }

    std::vector<UiCanvasCmd> cmds;
    parse_lua_canvas_cmds(L, 4, cmds);

    float rx = 0.0f, ry = 0.0f;
    bool hovered = false;
    bool clicked = false;
    if (bridge->canvas) {
        const std::string key = next_widget_id_label(id);
        clicked = bridge->canvas(bridge->user, key.c_str(), width, height,
                                 cmds.empty() ? nullptr : cmds.data(), cmds.size(),
                                 &rx, &ry, &hovered);
    }
    lua_pushboolean(L, clicked ? 1 : 0);
    lua_pushnumber(L, rx);
    lua_pushnumber(L, ry);
    lua_pushboolean(L, hovered ? 1 : 0);
    return 4;
}

int lua_ui_pixel_image(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = lua_isstring(L, 1) ? lua_tostring(L, 1) : nullptr;
    const int width = static_cast<int>(luaL_checkinteger(L, 2));
    const int height = static_cast<int>(luaL_checkinteger(L, 3));
    luaL_checktype(L, 4, LUA_TTABLE);
    if (width < 1 || width > 64 || height < 1 || height > 64) {
        return luaL_error(L, "ui.pixel_image expects width and height between 1 and 64");
    }
    const float scale = lua_isnumber(L, 5) ? static_cast<float>(lua_tonumber(L, 5)) : 0.0f;
    const size_t total = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<uint32_t> pixels(total, 0u);
    for (size_t i = 0; i < total; ++i) {
        lua_rawgeti(L, 4, static_cast<lua_Integer>(i + 1));
        if (!lua_isnil(L, -1)) {
            pixels[i] = parse_lua_ui_color(L, -1);
        }
        lua_pop(L, 1);
    }
    if (bridge->pixel_image) {
        bridge->pixel_image(bridge->user, label, width, height, pixels.data(), scale);
    }
    return 0;
}

DynamicUiImage* resolve_dynamic_image_arg(lua_State* L, int idx) {
    if (auto* ud = static_cast<LuaUiImageHandle*>(luaL_testudata(L, idx, kUiImageMetatable))) {
        auto it = g_host.dynamic_images.find(ud->handle);
        return (it != g_host.dynamic_images.end()) ? &it->second : nullptr;
    }
    if (lua_isstring(L, idx)) {
        const std::string key = g_host.active_lua_mod_id_utf8 + ":" + lua_tostring(L, idx);
        auto kit = g_host.dynamic_image_keys.find(key);
        if (kit == g_host.dynamic_image_keys.end()) return nullptr;
        auto it = g_host.dynamic_images.find(kit->second);
        return (it != g_host.dynamic_images.end()) ? &it->second : nullptr;
    }
    return nullptr;
}

int lua_ui_text_box(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = lua_isstring(L, 1) ? lua_tostring(L, 1) : nullptr;
    size_t len = 0;
    const char* raw = luaL_checklstring(L, 2, &len);
    size_t max_len = 512;
    float height = 0.0f;
    bool multiline = false;
    bool read_only = false;
    std::string placeholder;
    if (lua_isinteger(L, 3)) {
        max_len = static_cast<size_t>(std::clamp<lua_Integer>(lua_tointeger(L, 3), 1, 2048));
    } else if (lua_istable(L, 3)) {
        lua_getfield(L, 3, "max_len");
        if (lua_isinteger(L, -1)) {
            max_len = static_cast<size_t>(std::clamp<lua_Integer>(lua_tointeger(L, -1), 1, 2048));
        }
        lua_pop(L, 1);
        lua_getfield(L, 3, "height");
        if (lua_isnumber(L, -1)) height = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 3, "multiline");
        if (lua_isboolean(L, -1)) multiline = (lua_toboolean(L, -1) != 0);
        lua_pop(L, 1);
        lua_getfield(L, 3, "read_only");
        if (lua_isboolean(L, -1)) read_only = (lua_toboolean(L, -1) != 0);
        lua_pop(L, 1);
        lua_getfield(L, 3, "placeholder");
        if (lua_isstring(L, -1)) placeholder = lua_tostring(L, -1);
        lua_pop(L, 1);
    }
    std::string value(raw, std::min(len, max_len));
    const std::string key = g_host.active_draw.panel_key + "##textbox." +
        std::to_string(++g_host.active_draw.widget_seq) + "." + (label ? label : "");
    int flags = 0;
    if (bridge->text_box) {
        flags = bridge->text_box(bridge->user, key.c_str(), label, value, max_len, height,
                                 multiline, read_only, placeholder.empty() ? nullptr : placeholder.c_str());
    } else if (bridge->input_text && !multiline && !read_only) {
        flags = bridge->input_text(bridge->user, key.c_str(), label, value, max_len);
    }
    lua_pushlstring(L, value.data(), value.size());
    lua_pushboolean(L, (flags & 1) != 0 ? 1 : 0);
    lua_pushboolean(L, (flags & 2) != 0 ? 1 : 0);
    return 3;
}

int lua_ui_combobox(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* label = lua_isstring(L, 1) ? lua_tostring(L, 1) : nullptr;
    luaL_checktype(L, 2, LUA_TTABLE);
    const int selected_1 = static_cast<int>(luaL_optinteger(L, 3, 1));
    float max_height = 156.0f;
    bool searchable = false;
    std::string placeholder;
    if (lua_istable(L, 4)) {
        lua_getfield(L, 4, "max_height");
        if (lua_isnumber(L, -1)) max_height = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 4, "searchable");
        if (lua_isboolean(L, -1)) searchable = (lua_toboolean(L, -1) != 0);
        lua_pop(L, 1);
        lua_getfield(L, 4, "placeholder");
        if (lua_isstring(L, -1)) placeholder = lua_tostring(L, -1);
        lua_pop(L, 1);
    }
    const int n = static_cast<int>(std::min<lua_Integer>(lua_rawlen(L, 2), 256));
    std::vector<std::string> item_storage;
    std::vector<std::string> right_storage;
    std::vector<const char*> item_ptrs;
    std::vector<const char*> right_ptrs;
    item_storage.reserve(static_cast<size_t>(n));
    right_storage.reserve(static_cast<size_t>(n));
    item_ptrs.reserve(static_cast<size_t>(n));
    right_ptrs.reserve(static_cast<size_t>(n));
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 2, i);
        std::string txt;
        std::string rtxt;
        if (lua_isstring(L, -1)) {
            txt = lua_tostring(L, -1);
        } else if (lua_istable(L, -1)) {
            lua_getfield(L, -1, "label");
            if (lua_isstring(L, -1)) txt = lua_tostring(L, -1);
            lua_pop(L, 1);
            lua_getfield(L, -1, "right");
            if (lua_isstring(L, -1)) rtxt = lua_tostring(L, -1);
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        item_storage.push_back(std::move(txt));
        right_storage.push_back(std::move(rtxt));
    }
    for (int i = 0; i < n; ++i) {
        item_ptrs.push_back(item_storage[static_cast<size_t>(i)].c_str());
        right_ptrs.push_back(right_storage[static_cast<size_t>(i)].empty()
            ? nullptr : right_storage[static_cast<size_t>(i)].c_str());
    }
    const int clamped_0 = (n > 0) ? std::clamp(selected_1 - 1, 0, n - 1) : -1;
    const std::string key = g_host.active_draw.panel_key + "##combo." +
        std::to_string(++g_host.active_draw.widget_seq) + "." + (label ? label : "");
    int picked_0 = -1;
    if (bridge->combobox && n > 0) {
        picked_0 = bridge->combobox(bridge->user, key.c_str(), label,
                                    item_ptrs.data(), right_ptrs.data(), n, clamped_0,
                                    max_height, searchable,
                                    placeholder.empty() ? nullptr : placeholder.c_str());
    }
    if (picked_0 >= 0 && picked_0 < n && picked_0 != clamped_0) {
        lua_pushinteger(L, picked_0 + 1);
        lua_pushboolean(L, 1);
    } else {
        lua_pushinteger(L, n > 0 ? (clamped_0 + 1) : 0);
        lua_pushboolean(L, 0);
    }
    return 2;
}

int lua_ui_begin_tab_view(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* id = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    const int active_1 = static_cast<int>(luaL_optinteger(L, 3, 1));
    const int n = static_cast<int>(std::min<lua_Integer>(lua_rawlen(L, 2), 24));
    if (n <= 0) {
        return luaL_error(L, "ui.begin_tab_view expects a non-empty tabs table");
    }
    std::vector<std::string> labels;
    std::vector<std::string> badges;
    std::vector<const char*> label_ptrs;
    std::vector<const char*> badge_ptrs;
    labels.reserve(static_cast<size_t>(n));
    badges.reserve(static_cast<size_t>(n));
    label_ptrs.reserve(static_cast<size_t>(n));
    badge_ptrs.reserve(static_cast<size_t>(n));
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 2, i);
        std::string lbl;
        std::string bdg;
        if (lua_isstring(L, -1)) {
            lbl = lua_tostring(L, -1);
        } else if (lua_istable(L, -1)) {
            lua_getfield(L, -1, "label");
            if (lua_isstring(L, -1)) lbl = lua_tostring(L, -1);
            lua_pop(L, 1);
            lua_getfield(L, -1, "badge");
            if (lua_isstring(L, -1)) bdg = lua_tostring(L, -1);
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        labels.push_back(std::move(lbl));
        badges.push_back(std::move(bdg));
    }
    for (int i = 0; i < n; ++i) {
        label_ptrs.push_back(labels[static_cast<size_t>(i)].c_str());
        badge_ptrs.push_back(badges[static_cast<size_t>(i)].empty()
            ? nullptr : badges[static_cast<size_t>(i)].c_str());
    }
    const int clamped_0 = std::clamp(active_1 - 1, 0, n - 1);
    int out_0 = clamped_0;
    const std::string key = g_host.active_draw.panel_key + "##tabview." + id;
    if (bridge->begin_tab_view && g_host.active_draw.tab_view_depth < 2) {
        out_0 = bridge->begin_tab_view(bridge->user, key.c_str(),
                                       label_ptrs.data(), badge_ptrs.data(), n, clamped_0);
        out_0 = std::clamp(out_0, 0, n - 1);
        ++g_host.active_draw.tab_view_depth;
    }
    lua_pushinteger(L, out_0 + 1);
    lua_pushboolean(L, out_0 != clamped_0 ? 1 : 0);
    return 2;
}

int lua_ui_end_tab_view(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    if (g_host.active_draw.tab_view_depth > 0) {
        --g_host.active_draw.tab_view_depth;
        if (bridge->end_tab_view) bridge->end_tab_view(bridge->user);
    }
    return 0;
}

int lua_ui_image(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    DynamicUiImage* img = resolve_dynamic_image_arg(L, 1);
    if (!img || img->width <= 0 || img->height <= 0 || img->pixels.empty()) {
        lua_pushboolean(L, 0);
        lua_pushnumber(L, 0.0);
        lua_pushnumber(L, 0.0);
        lua_pushboolean(L, 0);
        return 4;
    }
    std::string label;
    float display_w = 0.0f;
    float display_h = 0.0f;
    std::vector<UiCanvasCmd> overlays;
    if (lua_istable(L, 2)) {
        lua_getfield(L, 2, "label");
        if (lua_isstring(L, -1)) label = lua_tostring(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 2, "width");
        if (lua_isnumber(L, -1)) display_w = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 2, "height");
        if (lua_isnumber(L, -1)) display_h = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 2, "overlays");
        if (lua_istable(L, -1)) {
            parse_lua_canvas_cmds(L, -1, overlays);
        }
        lua_pop(L, 1);
    }
    float rx = 0.0f, ry = 0.0f;
    bool hovered = false;
    bool clicked = false;
    const std::string key = g_host.active_draw.panel_key + "##img." + img->key;
    if (bridge->dynamic_image) {
        clicked = bridge->dynamic_image(bridge->user, key.c_str(),
                                        label.empty() ? nullptr : label.c_str(),
                                        img->width, img->height, img->pixels.data(),
                                        display_w, display_h,
                                        overlays.empty() ? nullptr : overlays.data(), overlays.size(),
                                        &rx, &ry, &hovered);
    } else if (bridge->pixel_image) {
        const float scale = (display_w > 0.0f && img->width > 0) ? (display_w / static_cast<float>(img->width)) : 0.0f;
        bridge->pixel_image(bridge->user, label.empty() ? nullptr : label.c_str(),
                            img->width, img->height, img->pixels.data(), scale);
    }
    lua_pushboolean(L, clicked ? 1 : 0);
    lua_pushnumber(L, rx);
    lua_pushnumber(L, ry);
    lua_pushboolean(L, hovered ? 1 : 0);
    return 4;
}

int lua_ui_spacer(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const float height = lua_isnumber(L, 1) ? std::clamp(static_cast<float>(lua_tonumber(L, 1)), 0.0f, 128.0f) : 6.0f;
    if (bridge->spacer) bridge->spacer(bridge->user, height);
    return 0;
}

int lua_ui_map_circle(lua_State* L) {
    const UiDrawBridge* bridge = require_active_ui_bridge(L);
    const char* id = luaL_checkstring(L, 1);

    UiMapCircleOpts opts{};
    VehicleSnapshot actor{};
    if (world_hud_get_active_vehicle(actor) || world_hud_get_local_player(actor)) {
        if (std::isfinite(actor.pos_x) && std::isfinite(actor.pos_z)) {
            opts.has_center = true;
            opts.center_x = static_cast<float>(actor.pos_x);
            opts.center_z = static_cast<float>(actor.pos_z);
        }
        const double dlen = std::hypot(actor.dir_x, actor.dir_z);
        if (dlen > 1e-4) {
            opts.has_player_yaw = true;
            opts.player_yaw_rad = static_cast<float>(std::atan2(actor.dir_x, -actor.dir_z));
            opts.map_heading_rad = opts.player_yaw_rad;
        }
    }
    CameraSnapshot cam{};
    if (world_hud_get_camera(cam) && cam.valid) {
        const double clen = std::hypot(cam.dir_x, cam.dir_z);
        if (clen > 1e-4) {
            opts.map_heading_rad = static_cast<float>(std::atan2(cam.dir_x, -cam.dir_z));
        }
    }

    if (lua_istable(L, 2)) {
        lua_getfield(L, 2, "radius");
        if (lua_isnumber(L, -1)) opts.radius = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);

        lua_getfield(L, 2, "zoom_meters");
        if (lua_isnumber(L, -1)) {
            opts.zoom_meters = static_cast<float>(lua_tonumber(L, -1));
        } else {
            lua_pop(L, 1);
            lua_getfield(L, 2, "zoom");
            if (lua_isnumber(L, -1)) opts.zoom_meters = static_cast<float>(lua_tonumber(L, -1));
        }
        lua_pop(L, 1);

        lua_getfield(L, 2, "center_x");
        const bool has_cx = lua_isnumber(L, -1) != 0;
        const float cx = has_cx ? static_cast<float>(lua_tonumber(L, -1)) : 0.0f;
        lua_pop(L, 1);
        lua_getfield(L, 2, "center_z");
        const bool has_cz = lua_isnumber(L, -1) != 0;
        const float cz = has_cz ? static_cast<float>(lua_tonumber(L, -1)) : 0.0f;
        lua_pop(L, 1);
        if (has_cx && has_cz && std::isfinite(cx) && std::isfinite(cz)) {
            opts.has_center = true;
            opts.center_x = cx;
            opts.center_z = cz;
        }

        lua_getfield(L, 2, "player_yaw");
        if (lua_isnumber(L, -1) && std::isfinite(lua_tonumber(L, -1))) {
            opts.has_player_yaw = true;
            opts.player_yaw_rad = static_cast<float>(lua_tonumber(L, -1));
        }
        lua_pop(L, 1);

        lua_getfield(L, 2, "heading");
        if (lua_isnumber(L, -1) && std::isfinite(lua_tonumber(L, -1))) {
            opts.map_heading_rad = static_cast<float>(lua_tonumber(L, -1));
        }
        lua_pop(L, 1);

        lua_getfield(L, 2, "rotate");
        if (lua_isboolean(L, -1)) {
            opts.rotate_with_heading = lua_toboolean(L, -1) != 0;
        } else {
            lua_pop(L, 1);
            lua_getfield(L, 2, "rotate_with_heading");
            if (lua_isboolean(L, -1)) opts.rotate_with_heading = lua_toboolean(L, -1) != 0;
        }
        lua_pop(L, 1);

        lua_getfield(L, 2, "opacity");
        if (lua_isnumber(L, -1) && std::isfinite(lua_tonumber(L, -1))) {
            opts.opacity = static_cast<float>(lua_tonumber(L, -1));
        }
        lua_pop(L, 1);

        lua_getfield(L, 2, "source");
        if (lua_isstring(L, -1)) {
            const char* src = lua_tostring(L, -1);
            if (src) {
                if (std::strcmp(src, "site_map") == 0) {
                    opts.prefer_site_map = true;
                    opts.fallback_to_minimap = false;
                } else if (std::strcmp(src, "minimap") == 0) {
                    opts.prefer_site_map = false;
                    opts.fallback_to_minimap = true;
                } else if (std::strcmp(src, "radar") == 0 || std::strcmp(src, "none") == 0) {
                    opts.prefer_site_map = false;
                    opts.fallback_to_minimap = false;
                } else {
                    opts.prefer_site_map = true;
                    opts.fallback_to_minimap = true;
                }
            }
        }
        lua_pop(L, 1);

        lua_getfield(L, 2, "show_north");
        if (lua_isboolean(L, -1)) opts.show_north = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);

        lua_getfield(L, 2, "show_compass");
        if (lua_isboolean(L, -1)) opts.show_compass = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);

        lua_getfield(L, 2, "top_label");
        if (lua_isstring(L, -1)) {
            const char* raw_lbl = lua_tostring(L, -1);
            opts.top_label = trim_ws(raw_lbl ? raw_lbl : "");
            if (opts.top_label.size() > 32) opts.top_label.resize(32);
        }
        lua_pop(L, 1);

        lua_getfield(L, 2, "show_player");
        if (lua_isboolean(L, -1)) {
            opts.show_player_arrow = lua_toboolean(L, -1) != 0;
        } else {
            lua_pop(L, 1);
            lua_getfield(L, 2, "show_player_arrow");
            if (lua_isboolean(L, -1)) opts.show_player_arrow = lua_toboolean(L, -1) != 0;
        }
        lua_pop(L, 1);

        lua_getfield(L, 2, "show_markers");
        if (lua_isboolean(L, -1)) opts.show_markers = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);

        lua_getfield(L, 2, "show_vehicles");
        if (lua_isboolean(L, -1)) opts.show_vehicles = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);

        lua_getfield(L, 2, "border_color");
        if (!lua_isnil(L, -1)) opts.border_rgba = parse_lua_ui_color(L, -1);
        lua_pop(L, 1);

        lua_getfield(L, 2, "bg_color");
        if (!lua_isnil(L, -1)) {
            opts.bg_rgba = parse_lua_ui_color(L, -1);
            opts.has_bg_rgba = true;
        }
        lua_pop(L, 1);

        lua_getfield(L, 2, "player_color");
        if (!lua_isnil(L, -1)) opts.player_rgba = parse_lua_ui_color(L, -1);
        lua_pop(L, 1);

        lua_getfield(L, 2, "vehicle_color");
        if (!lua_isnil(L, -1)) opts.vehicle_rgba = parse_lua_ui_color(L, -1);
        lua_pop(L, 1);
    }

    const char* source_used = "none";
    float rx = 0.0f, ry = 0.0f;
    bool hovered = false;
    bool clicked = false;
    if (bridge->map_circle) {
        std::vector<MapMarkerEntry> markers;
        if (opts.show_markers) {
            markers.reserve(g_host.map_markers.size());
            for (const auto& marker : g_host.map_markers) {
                markers.push_back({marker.key, marker.label, marker.x, marker.z, marker.rgba});
            }
        }
        const std::string key = next_widget_id_label(id);
        clicked = bridge->map_circle(bridge->user, key.c_str(), opts,
                                     markers.empty() ? nullptr : markers.data(), markers.size(),
                                     &source_used, &rx, &ry, &hovered);
    }
    lua_pushboolean(L, clicked ? 1 : 0);
    lua_createtable(L, 0, 4);
    lua_pushstring(L, source_used ? source_used : "none");
    lua_setfield(L, -2, "source");
    lua_pushboolean(L, hovered ? 1 : 0);
    lua_setfield(L, -2, "hovered");
    lua_pushnumber(L, rx);
    lua_setfield(L, -2, "x");
    lua_pushnumber(L, ry);
    lua_setfield(L, -2, "y");
    return 2;
}

void push_scoped_ui_table(lua_State* L) {
    lua_newtable(L);
    lua_pushcfunction(L, &lua_ui_text);          lua_setfield(L, -2, "text");
    lua_pushcfunction(L, &lua_ui_header);        lua_setfield(L, -2, "header");
    lua_pushcfunction(L, &lua_ui_button);        lua_setfield(L, -2, "button");
    lua_pushcfunction(L, &lua_ui_small_button);  lua_setfield(L, -2, "small_button");
    lua_pushcfunction(L, &lua_ui_checkbox);      lua_setfield(L, -2, "checkbox");
    lua_pushcfunction(L, &lua_ui_toggle);        lua_setfield(L, -2, "toggle");
    lua_pushcfunction(L, &lua_ui_slider);        lua_setfield(L, -2, "slider");
    lua_pushcfunction(L, &lua_ui_slider_int);    lua_setfield(L, -2, "slider_int");
    lua_pushcfunction(L, &lua_ui_stepper);       lua_setfield(L, -2, "stepper");
    lua_pushcfunction(L, &lua_ui_tabs);          lua_setfield(L, -2, "tabs");
    lua_pushcfunction(L, &lua_ui_begin_tab_view);lua_setfield(L, -2, "begin_tab_view");
    lua_pushcfunction(L, &lua_ui_end_tab_view);  lua_setfield(L, -2, "end_tab_view");
    lua_pushcfunction(L, &lua_ui_combo);         lua_setfield(L, -2, "combo");
    lua_pushcfunction(L, &lua_ui_combobox);      lua_setfield(L, -2, "combobox");
    lua_pushcfunction(L, &lua_ui_selectable);    lua_setfield(L, -2, "selectable");
    lua_pushcfunction(L, &lua_ui_listbox);       lua_setfield(L, -2, "listbox");
    lua_pushcfunction(L, &lua_ui_multi_select);  lua_setfield(L, -2, "multi_select");
    lua_pushcfunction(L, &lua_ui_segmented);     lua_setfield(L, -2, "segmented");
    lua_pushcfunction(L, &lua_ui_drag_number);   lua_setfield(L, -2, "drag_number");
    lua_pushcfunction(L, &lua_ui_input_text);    lua_setfield(L, -2, "input_text");
    lua_pushcfunction(L, &lua_ui_text_box);      lua_setfield(L, -2, "text_box");
    lua_pushcfunction(L, &lua_ui_text_box);      lua_setfield(L, -2, "textbox");
    lua_pushcfunction(L, &lua_ui_keybind);       lua_setfield(L, -2, "keybind");
    lua_pushcfunction(L, &lua_ui_table);         lua_setfield(L, -2, "table");
    lua_pushcfunction(L, &lua_ui_begin_card);    lua_setfield(L, -2, "begin_card");
    lua_pushcfunction(L, &lua_ui_end_card);      lua_setfield(L, -2, "end_card");
    lua_pushcfunction(L, &lua_ui_begin_columns); lua_setfield(L, -2, "begin_columns");
    lua_pushcfunction(L, &lua_ui_next_column);   lua_setfield(L, -2, "next_column");
    lua_pushcfunction(L, &lua_ui_end_columns);   lua_setfield(L, -2, "end_columns");
    lua_pushcfunction(L, &lua_ui_plot_lines);    lua_setfield(L, -2, "plot_lines");
    lua_pushcfunction(L, &lua_ui_plot_bars);     lua_setfield(L, -2, "plot_bars");
    lua_pushcfunction(L, &lua_ui_canvas);        lua_setfield(L, -2, "canvas");
    lua_pushcfunction(L, &lua_ui_pixel_image);   lua_setfield(L, -2, "pixel_image");
    lua_pushcfunction(L, &lua_ui_image);         lua_setfield(L, -2, "image");
    lua_pushcfunction(L, &lua_ui_map_circle);    lua_setfield(L, -2, "map_circle");
    lua_pushcfunction(L, &lua_ui_presets);       lua_setfield(L, -2, "presets");
    lua_pushcfunction(L, &lua_ui_row);           lua_setfield(L, -2, "row");
    lua_pushcfunction(L, &lua_ui_badge);         lua_setfield(L, -2, "badge");
    lua_pushcfunction(L, &lua_ui_banner);        lua_setfield(L, -2, "banner");
    lua_pushcfunction(L, &lua_ui_section);       lua_setfield(L, -2, "section");
    lua_pushcfunction(L, &lua_ui_begin_scroll);  lua_setfield(L, -2, "begin_scroll");
    lua_pushcfunction(L, &lua_ui_end_scroll);    lua_setfield(L, -2, "end_scroll");
    lua_pushcfunction(L, &lua_ui_color_swatch);  lua_setfield(L, -2, "color_swatch");
    lua_pushcfunction(L, &lua_ui_color_picker);  lua_setfield(L, -2, "color_picker");
    lua_pushcfunction(L, &lua_ui_progress);      lua_setfield(L, -2, "progress");
    lua_pushcfunction(L, &lua_ui_separator);     lua_setfield(L, -2, "separator");
    lua_pushcfunction(L, &lua_ui_same_line);     lua_setfield(L, -2, "same_line");
    lua_pushcfunction(L, &lua_ui_spacer);        lua_setfield(L, -2, "spacer");
    lua_pushcfunction(L, &lua_ui_is_hovered);    lua_setfield(L, -2, "is_hovered");
    lua_pushcfunction(L, &lua_ui_tooltip);       lua_setfield(L, -2, "tooltip");
}

bool parse_panel_hotkey(const std::string& raw, PanelHotkey& out, std::string& err_out);

GameState effective_game_state_locked(bool in_menu) {
    if (g_host.game_state != GameState::Unknown) {
        if (in_menu) return GameState::Menu;
        return g_host.game_state;
    }
    return in_menu ? GameState::Menu : GameState::Gameplay;
}

bool panel_allowed_in_state(PanelShowIn show_in, GameState state) {
    switch (show_in) {
    case PanelShowIn::Gameplay: return state == GameState::Gameplay || state == GameState::Pause;
    case PanelShowIn::Menu:     return state == GameState::Menu;
    case PanelShowIn::Loading:  return state == GameState::Loading;
    case PanelShowIn::All:      return true;
    }
    return state == GameState::Gameplay || state == GameState::Pause;
}

bool parse_show_in(const std::string& raw, PanelShowIn& out) {
    const std::string lower = ascii_lower(trim_ws(raw));
    if (lower == "gameplay" || lower == "game") {
        out = PanelShowIn::Gameplay;
        return true;
    }
    if (lower == "menu") {
        out = PanelShowIn::Menu;
        return true;
    }
    if (lower == "loading") {
        out = PanelShowIn::Loading;
        return true;
    }
    if (lower == "all" || lower == "both") {
        out = PanelShowIn::All;
        return true;
    }
    return false;
}

const char* game_state_name(GameState st) {
    switch (st) {
    case GameState::Menu:     return "menu";
    case GameState::Gameplay: return "gameplay";
    case GameState::Pause:    return "pause";
    case GameState::Loading:  return "loading";
    case GameState::Unknown:  return "menu";
    }
    return "menu";
}

bool parse_lifecycle_event(const std::string& raw, LifecycleEventType& out) {
    const std::string lower = ascii_lower(trim_ws(raw));
    if (lower == "menu_enter")    { out = LifecycleEventType::MenuEnter;    return true; }
    if (lower == "game_enter")    { out = LifecycleEventType::GameEnter;    return true; }
    if (lower == "loading_enter") { out = LifecycleEventType::LoadingEnter; return true; }
    if (lower == "loading_exit")  { out = LifecycleEventType::LoadingExit;  return true; }
    if (lower == "pause_enter")   { out = LifecycleEventType::PauseEnter;   return true; }
    if (lower == "pause_exit")    { out = LifecycleEventType::PauseExit;    return true; }
    if (lower == "state_change")  { out = LifecycleEventType::StateChange;  return true; }
    if (lower == "focus_lost")    { out = LifecycleEventType::FocusLost;    return true; }
    if (lower == "focus_gained")  { out = LifecycleEventType::FocusGained;  return true; }
    if (lower == "map_loaded")    { out = LifecycleEventType::MapLoaded;    return true; }
    if (lower == "map_unloading") { out = LifecycleEventType::MapUnloading; return true; }
    if (lower == "map_unloaded")  { out = LifecycleEventType::MapUnloaded;  return true; }
    return false;
}

void set_current_mod_utf8_locked(lua_State* L, const std::wstring& mod_id, const std::wstring& mod_name,
                                 const std::string& id_utf8, const std::string& name_utf8);

bool parse_anchor(const std::string& raw, UiAnchor& out) {
    const std::string lower = ascii_lower(trim_ws(raw));
    if (lower.empty() || lower == "none") { out = UiAnchor::None; return true; }
    if (lower == "top_left" || lower == "tl") { out = UiAnchor::TopLeft; return true; }
    if (lower == "top_center" || lower == "tc" || lower == "top") { out = UiAnchor::TopCenter; return true; }
    if (lower == "top_right" || lower == "tr") { out = UiAnchor::TopRight; return true; }
    if (lower == "bottom_left" || lower == "bl") { out = UiAnchor::BottomLeft; return true; }
    if (lower == "bottom_center" || lower == "bc" || lower == "bottom") { out = UiAnchor::BottomCenter; return true; }
    if (lower == "bottom_right" || lower == "br") { out = UiAnchor::BottomRight; return true; }
    return false;
}

bool valid_custom_event_name(const std::string& name) {
    if (name.empty() || name.size() > 64) return false;
    for (unsigned char ch : name) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || ch == '_' || ch == '.' || ch == ':' || ch == '-';
        if (!ok) return false;
    }
    return true;
}

void update_active_counts_locked() {
    unsigned int active_frames = 0;
    for (const RegisteredFrameHook& h : g_host.frame_hooks) {
        if (!h.removed && !h.disabled) ++active_frames;
    }
    g_frame_hook_count.store(active_frames, std::memory_order_release);

    unsigned int active_ticks = 0;
    for (const RegisteredTickHook& h : g_host.tick_hooks) {
        if (!h.removed && !h.disabled) ++active_ticks;
    }
    g_tick_hook_count.store(active_ticks, std::memory_order_release);

    unsigned int active_hotkeys = 0;
    for (const RegisteredScriptHotkey& h : g_host.script_hotkeys) {
        if (!h.removed && !h.disabled && h.hotkey.vk != 0) ++active_hotkeys;
    }
    g_script_hotkey_count.store(active_hotkeys, std::memory_order_release);

    unsigned int toolbar_items = 0;
    for (const RegisteredUiPanel& p : g_host.ui_panels) {
        if (!p.toolbar_label.empty()) ++toolbar_items;
    }
    for (const RegisteredToolbarButton& b : g_host.toolbar_buttons) {
        if (!b.removed && !b.disabled) ++toolbar_items;
    }
    g_toolbar_count.store(toolbar_items, std::memory_order_release);

    uint32_t hidden_mask = 0;
    for (const RegisteredHudHide& h : g_host.hud_hidden) {
        if (h.slot >= 0 && h.slot < 32) hidden_mask |= (1u << h.slot);
    }
    uint32_t pos_mask = 0;
    for (const RegisteredHudPos& p : g_host.hud_pos) {
        if (p.slot >= 0 && p.slot < 32 && p.pos.active) pos_mask |= (1u << p.slot);
    }
    uint32_t extend_mask = 0;
    for (const RegisteredHudCallback& cb : g_host.hud_extends) {
        if (!cb.removed && !cb.disabled && cb.slot >= 0 && cb.slot < 32) extend_mask |= (1u << cb.slot);
    }
    uint32_t replace_mask = 0;
    for (const RegisteredHudCallback& cb : g_host.hud_replaces) {
        if (!cb.removed && !cb.disabled && cb.slot >= 0 && cb.slot < 32) replace_mask |= (1u << cb.slot);
    }
    g_hud_hidden_mask.store(hidden_mask, std::memory_order_release);
    g_hud_pos_mask.store(pos_mask, std::memory_order_release);
    g_hud_extend_mask.store(extend_mask, std::memory_order_release);
    g_hud_replace_mask.store(replace_mask, std::memory_order_release);
    g_map_marker_count.store(static_cast<unsigned int>(g_host.map_markers.size()), std::memory_order_release);
}

void compact_removed_locked() {
    if (g_host.dispatch_depth > 0 || !g_host.needs_compaction) return;
    g_host.needs_compaction = false;
    auto erase_removed = [](auto& vec) {
        vec.erase(std::remove_if(vec.begin(), vec.end(),
                                 [](const auto& item) { return item.removed; }),
                  vec.end());
    };
    erase_removed(g_host.frame_hooks);
    erase_removed(g_host.tick_hooks);
    erase_removed(g_host.event_hooks);
    erase_removed(g_host.custom_event_hooks);
    erase_removed(g_host.timers);
    erase_removed(g_host.script_hotkeys);
    erase_removed(g_host.toolbar_buttons);
    erase_removed(g_host.hud_extends);
    erase_removed(g_host.hud_replaces);
    update_active_counts_locked();
}

void decrement_mod_counter(std::unordered_map<std::wstring, size_t>& map, const std::wstring& mod_id) {
    auto it = map.find(mod_id);
    if (it != map.end() && it->second > 0) --it->second;
}

bool remove_handle_locked(lua_State* L, uint64_t handle, const std::wstring& owner_mod_id) {
    if (handle == 0) return false;
    auto try_remove = [&](auto& vec, std::unordered_map<std::wstring, size_t>& counter_map) -> bool {
        for (auto& item : vec) {
            if (!item.removed && item.handle == handle && item.mod_id == owner_mod_id) {
                item.removed = true;
                if (L && item.callback_ref != LUA_NOREF) {
                    luaL_unref(L, LUA_REGISTRYINDEX, item.callback_ref);
                    item.callback_ref = LUA_NOREF;
                }
                decrement_mod_counter(counter_map, owner_mod_id);
                g_host.needs_compaction = true;
                update_active_counts_locked();
                compact_removed_locked();
                return true;
            }
        }
        return false;
    };
    if (try_remove(g_host.frame_hooks, g_host.frame_hooks_per_mod)) return true;
    if (try_remove(g_host.tick_hooks, g_host.tick_hooks_per_mod)) return true;
    if (try_remove(g_host.event_hooks, g_host.event_hooks_per_mod)) return true;
    if (try_remove(g_host.custom_event_hooks, g_host.custom_event_hooks_per_mod)) return true;
    if (try_remove(g_host.timers, g_host.timers_per_mod)) return true;
    if (try_remove(g_host.script_hotkeys, g_host.script_hotkeys_per_mod)) return true;
    if (try_remove(g_host.toolbar_buttons, g_host.toolbar_buttons_per_mod)) return true;
    if (try_remove(g_host.hud_extends, g_host.hud_extends_per_mod)) return true;
    if (try_remove(g_host.hud_replaces, g_host.hud_replaces_per_mod)) return true;
    return false;
}

int lua_dt_events_on_frame(lua_State* L) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    size_t& count = g_host.frame_hooks_per_mod[g_host.current_mod_id];
    if (count >= kMaxFrameHooksPerMod) {
        return luaL_error(L, "mod exceeded maximum on_frame hook limit");
    }
    lua_pushvalue(L, 1);
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    std::string id_utf8;
    std::string name_utf8;
    wide_to_utf8(g_host.current_mod_id, id_utf8);
    wide_to_utf8(g_host.current_mod_name, name_utf8);
    const uint64_t handle = g_host.next_handle++;
    g_host.frame_hooks.push_back({
        handle,
        g_host.current_mod_id, g_host.current_mod_name,
        std::move(id_utf8), std::move(name_utf8),
        ref, 0, false, false
    });
    ++count;
    update_active_counts_locked();
    lua_pushinteger(L, static_cast<lua_Integer>(handle));
    return 1;
}

int lua_dt_events_on_tick(lua_State* L) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    size_t& count = g_host.tick_hooks_per_mod[g_host.current_mod_id];
    if (count >= kMaxTickHooksPerMod) {
        return luaL_error(L, "mod exceeded maximum on_tick hook limit");
    }
    lua_pushvalue(L, 1);
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    std::string id_utf8;
    std::string name_utf8;
    wide_to_utf8(g_host.current_mod_id, id_utf8);
    wide_to_utf8(g_host.current_mod_name, name_utf8);
    const uint64_t handle = g_host.next_handle++;
    g_host.tick_hooks.push_back({
        handle,
        g_host.current_mod_id, g_host.current_mod_name,
        std::move(id_utf8), std::move(name_utf8),
        ref, 0, false, false
    });
    ++count;
    update_active_counts_locked();
    lua_pushinteger(L, static_cast<lua_Integer>(handle));
    return 1;
}

int lua_dt_events_on(lua_State* L) {
    const char* raw_event = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    const std::string ev_trimmed = trim_ws(raw_event ? raw_event : "");
    std::string id_utf8;
    std::string name_utf8;
    wide_to_utf8(g_host.current_mod_id, id_utf8);
    wide_to_utf8(g_host.current_mod_name, name_utf8);

    LifecycleEventType ev_type{};
    if (parse_lifecycle_event(ev_trimmed, ev_type)) {
        size_t& count = g_host.event_hooks_per_mod[g_host.current_mod_id];
        if (count >= kMaxEventHooksPerMod) {
            return luaL_error(L, "mod exceeded maximum event listener limit");
        }
        lua_pushvalue(L, 2);
        const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
        const uint64_t handle = g_host.next_handle++;
        g_host.event_hooks.push_back({
            handle, ev_type,
            g_host.current_mod_id, g_host.current_mod_name,
            std::move(id_utf8), std::move(name_utf8),
            ref, 0, false, false
        });
        ++count;
        lua_pushinteger(L, static_cast<lua_Integer>(handle));
        return 1;
    }

    if (!valid_custom_event_name(ev_trimmed)) {
        return luaL_error(L, "invalid event name '%s' (use letters, digits, '_', '.', ':', '-')", ev_trimmed.c_str());
    }
    size_t& count = g_host.custom_event_hooks_per_mod[g_host.current_mod_id];
    if (count >= kMaxCustomEventHooksPerMod) {
        return luaL_error(L, "mod exceeded maximum custom event listener limit");
    }
    lua_pushvalue(L, 2);
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    const uint64_t handle = g_host.next_handle++;
    g_host.custom_event_hooks.push_back({
        handle, ascii_lower(ev_trimmed),
        g_host.current_mod_id, g_host.current_mod_name,
        std::move(id_utf8), std::move(name_utf8),
        ref, 0, false, false
    });
    ++count;
    lua_pushinteger(L, static_cast<lua_Integer>(handle));
    return 1;
}

int lua_dt_events_emit(lua_State* L) {
    const char* raw_event = luaL_checkstring(L, 1);
    const std::string ev_trimmed = trim_ws(raw_event ? raw_event : "");
    LifecycleEventType reserved{};
    if (parse_lifecycle_event(ev_trimmed, reserved)) {
        return luaL_error(L, "cannot emit reserved lifecycle event '%s'", ev_trimmed.c_str());
    }
    if (!valid_custom_event_name(ev_trimmed)) {
        return luaL_error(L, "invalid custom event name '%s'", ev_trimmed.c_str());
    }
    if (g_host.emit_depth >= kMaxEmitDepth) {
        return luaL_error(L, "custom event recursion limit exceeded (%d)", static_cast<int>(kMaxEmitDepth));
    }

    const bool has_payload = (lua_gettop(L) >= 2 && !lua_isnil(L, 2));
    JsonValue payload = JsonValue::make_null();
    if (has_payload) {
        std::string payload_err;
        if (!json_from_lua(L, 2, payload, payload_err)) {
            return luaL_error(L, "invalid event payload: %s", payload_err.c_str());
        }
    }

    const std::string target_lower = ascii_lower(ev_trimmed);
    const std::wstring saved_mod_id = g_host.current_mod_id;
    const std::wstring saved_mod_name = g_host.current_mod_name;
    std::string saved_id_utf8;
    std::string saved_name_utf8;
    wide_to_utf8(saved_mod_id, saved_id_utf8);
    wide_to_utf8(saved_mod_name, saved_name_utf8);

    ++g_host.emit_depth;
    ++g_host.dispatch_depth;
    int delivered = 0;
    const size_t initial_count = g_host.custom_event_hooks.size();
    for (size_t i = 0; i < initial_count; ++i) {
        if (g_host.custom_event_hooks[i].removed || g_host.custom_event_hooks[i].disabled ||
            g_host.custom_event_hooks[i].event_lower != target_lower ||
            g_host.custom_event_hooks[i].callback_ref == LUA_NOREF) {
            continue;
        }
        set_current_mod_utf8_locked(L, g_host.custom_event_hooks[i].mod_id, g_host.custom_event_hooks[i].mod_name,
                                    g_host.custom_event_hooks[i].mod_id_utf8, g_host.custom_event_hooks[i].mod_name_utf8);
        lua_rawgeti(L, LUA_REGISTRYINDEX, g_host.custom_event_hooks[i].callback_ref);
        int nargs = 0;
        if (has_payload) {
            json_push_lua(L, payload);
            nargs = 1;
        }
        lua_sethook(L, &instruction_limit_hook, LUA_MASKCOUNT, kMaxLuaInstructionsPerFrame);
        const int status = lua_pcall(L, nargs, 0, 0);
        lua_sethook(L, nullptr, 0, 0);

        if (status != LUA_OK) {
            const char* err = lua_tostring(L, -1);
            std::string err_text = err ? err : "Lua custom event error";
            lua_pop(L, 1);
            RegisteredCustomEventHook& hook = g_host.custom_event_hooks[i];
            ++hook.consecutive_errors;
            const std::string full_err = hook.mod_name_utf8 + " (event " + target_lower + "): " + err_text;
            record_script_error_locked(full_err);
            emit_lua_log("ERROR", hook.mod_id_utf8, "Custom event '" + target_lower + "' failed: " + err_text);
            if (hook.consecutive_errors >= kMaxConsecutiveCallbackErrors) {
                hook.disabled = true;
                emit_lua_log("ERROR", hook.mod_id_utf8,
                             "Disabled listener for '" + target_lower + "' after " +
                             std::to_string(hook.consecutive_errors) + " consecutive errors");
            }
        } else {
            g_host.custom_event_hooks[i].consecutive_errors = 0;
            ++delivered;
        }
    }
    if (g_host.dispatch_depth > 0) --g_host.dispatch_depth;
    if (g_host.emit_depth > 0) --g_host.emit_depth;
    set_current_mod_utf8_locked(L, saved_mod_id, saved_mod_name, saved_id_utf8, saved_name_utf8);
    compact_removed_locked();

    lua_pushinteger(L, delivered);
    return 1;
}

int lua_dt_storage_get(lua_State* L) {
    const char* key = luaL_checkstring(L, 1);
    JsonValue val;
    if (key && mod_storage_get(g_host.current_mod_id, key, val)) {
        json_push_lua(L, val);
        return 1;
    }
    if (lua_gettop(L) >= 2) {
        lua_pushvalue(L, 2);
        return 1;
    }
    lua_pushnil(L);
    return 1;
}

int lua_dt_storage_set(lua_State* L) {
    const char* key = luaL_checkstring(L, 1);
    JsonValue val = JsonValue::make_null();
    std::string err;
    if (lua_gettop(L) >= 2 && !lua_isnil(L, 2)) {
        if (!json_from_lua(L, 2, val, err)) {
            return luaL_error(L, "dt.storage.set invalid value: %s", err.c_str());
        }
    }
    if (!mod_storage_set(g_host.current_mod_id, key ? key : "", val, err)) {
        std::string id_utf8;
        wide_to_utf8(g_host.current_mod_id, id_utf8);
        emit_lua_log("WARN", id_utf8, "dt.storage.set failed: " + err);
        lua_pushboolean(L, 0);
        return 1;
    }
    lua_pushboolean(L, 1);
    return 1;
}

int lua_dt_storage_delete(lua_State* L) {
    const char* key = luaL_checkstring(L, 1);
    const bool removed = key && mod_storage_delete(g_host.current_mod_id, key);
    lua_pushboolean(L, removed ? 1 : 0);
    return 1;
}

int lua_dt_storage_clear(lua_State* L) {
    (void)L;
    mod_storage_clear(g_host.current_mod_id);
    return 0;
}

int lua_dt_storage_save(lua_State* L) {
    std::string err;
    const bool ok = mod_storage_save(g_host.current_mod_id, err);
    if (!ok) {
        std::string id_utf8;
        wide_to_utf8(g_host.current_mod_id, id_utf8);
        emit_lua_log("WARN", id_utf8, "dt.storage.save failed: " + err);
    }
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

// --- dt.config (Declarative Mod Config API + Gear UI in MODS panel) ---

std::wstring lowercase_mod_key(const std::wstring& mod_id) {
    std::wstring out = mod_id;
    for (wchar_t& ch : out) {
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    return out;
}

std::string config_storage_key(const std::string& field_key) {
    return "__cfg." + field_key;
}

void push_config_field_value(lua_State* L, const ModConfigField& f) {
    switch (f.type) {
    case ModConfigFieldType::Bool:
        lua_pushboolean(L, f.val_bool ? 1 : 0);
        break;
    case ModConfigFieldType::Int:
        lua_pushinteger(L, static_cast<lua_Integer>(std::llround(f.val_num)));
        break;
    case ModConfigFieldType::Float:
        lua_pushnumber(L, f.val_num);
        break;
    case ModConfigFieldType::String:
    case ModConfigFieldType::Keybind:
        lua_pushlstring(L, f.val_str.data(), f.val_str.size());
        break;
    case ModConfigFieldType::Choice:
        if (f.val_choice >= 0 && f.val_choice < static_cast<int>(f.options.size())) {
            const std::string& opt = f.options[static_cast<size_t>(f.val_choice)];
            lua_pushlstring(L, opt.data(), opt.size());
        } else {
            lua_pushstring(L, "");
        }
        break;
    case ModConfigFieldType::Color:
        lua_createtable(L, 3, 0);
        lua_pushnumber(L, f.val_rgb[0]); lua_rawseti(L, -2, 1);
        lua_pushnumber(L, f.val_rgb[1]); lua_rawseti(L, -2, 2);
        lua_pushnumber(L, f.val_rgb[2]); lua_rawseti(L, -2, 3);
        break;
    }
}

void save_config_field_to_storage(const std::wstring& mod_id, const ModConfigField& f) {
    JsonValue jv = JsonValue::make_null();
    switch (f.type) {
    case ModConfigFieldType::Bool:
        jv = JsonValue::make_bool(f.val_bool);
        break;
    case ModConfigFieldType::Int:
        jv = JsonValue::make_number(std::round(f.val_num));
        break;
    case ModConfigFieldType::Float:
        jv = JsonValue::make_number(f.val_num);
        break;
    case ModConfigFieldType::String:
    case ModConfigFieldType::Keybind:
        jv = JsonValue::make_string(f.val_str);
        break;
    case ModConfigFieldType::Choice:
        if (f.val_choice >= 0 && f.val_choice < static_cast<int>(f.options.size())) {
            jv = JsonValue::make_string(f.options[static_cast<size_t>(f.val_choice)]);
        } else {
            jv = JsonValue::make_string("");
        }
        break;
    case ModConfigFieldType::Color: {
        jv = JsonValue::make_array();
        jv.arr_val.push_back(JsonValue::make_number(f.val_rgb[0]));
        jv.arr_val.push_back(JsonValue::make_number(f.val_rgb[1]));
        jv.arr_val.push_back(JsonValue::make_number(f.val_rgb[2]));
        break;
    }
    }
    std::string err;
    mod_storage_set(mod_id, config_storage_key(f.key), jv, err);
    mod_storage_save(mod_id, err);
}

void load_config_field_from_storage(const std::wstring& mod_id, ModConfigField& f) {
    JsonValue jv;
    if (!mod_storage_get(mod_id, config_storage_key(f.key), jv)) return;
    switch (f.type) {
    case ModConfigFieldType::Bool:
        if (jv.type == JsonValue::Type::Bool) f.val_bool = jv.bool_val;
        break;
    case ModConfigFieldType::Int:
        if (jv.type == JsonValue::Type::Number && std::isfinite(jv.num_val)) {
            f.val_num = std::round(std::clamp(jv.num_val, f.min_num, f.max_num));
        }
        break;
    case ModConfigFieldType::Float:
        if (jv.type == JsonValue::Type::Number && std::isfinite(jv.num_val)) {
            f.val_num = std::clamp(jv.num_val, f.min_num, f.max_num);
        }
        break;
    case ModConfigFieldType::String:
    case ModConfigFieldType::Keybind:
        if (jv.type == JsonValue::Type::String) {
            f.val_str = jv.str_val.substr(0, 256);
        }
        break;
    case ModConfigFieldType::Choice:
        if (jv.type == JsonValue::Type::String) {
            for (size_t i = 0; i < f.options.size(); ++i) {
                if (f.options[i] == jv.str_val) { f.val_choice = static_cast<int>(i); break; }
            }
        }
        break;
    case ModConfigFieldType::Color:
        if (jv.type == JsonValue::Type::Array && jv.arr_val.size() >= 3 &&
            jv.arr_val[0].type == JsonValue::Type::Number &&
            jv.arr_val[1].type == JsonValue::Type::Number &&
            jv.arr_val[2].type == JsonValue::Type::Number) {
            for (int c = 0; c < 3; ++c) {
                f.val_rgb[c] = std::clamp(static_cast<float>(jv.arr_val[c].num_val), 0.0f, 1.0f);
            }
        }
        break;
    }
}

void notify_config_change_locked(lua_State* L, const RegisteredModConfig& cfg, const ModConfigField& f) {
    if (!L || cfg.on_change_ref == LUA_NOREF) return;
    const std::wstring prev_id = g_host.current_mod_id;
    const std::wstring prev_name = g_host.current_mod_name;
    const std::string prev_id_u8 = g_host.active_lua_mod_id_utf8;
    const std::string prev_name_u8 = g_host.active_lua_mod_name_utf8;
    set_current_mod_utf8_locked(L, cfg.mod_id, cfg.mod_name, cfg.mod_id_utf8, cfg.mod_name_utf8);
    lua_rawgeti(L, LUA_REGISTRYINDEX, cfg.on_change_ref);
    lua_pushlstring(L, f.key.data(), f.key.size());
    push_config_field_value(L, f);
    lua_sethook(L, &instruction_limit_hook, LUA_MASKCOUNT, kMaxLuaInstructionsPerFrame);
    const int st = lua_pcall(L, 2, 0, 0);
    lua_sethook(L, nullptr, 0, 0);
    if (st != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        emit_lua_log("ERROR", cfg.mod_id_utf8, std::string("dt.config on_change failed: ") + (err ? err : "error"));
        lua_pop(L, 1);
    }
    set_current_mod_utf8_locked(L, prev_id, prev_name, prev_id_u8, prev_name_u8);
}

bool assign_config_field_from_lua(lua_State* L, int idx, ModConfigField& f) {
    switch (f.type) {
    case ModConfigFieldType::Bool:
        if (!lua_isboolean(L, idx)) return false;
        f.val_bool = (lua_toboolean(L, idx) != 0);
        return true;
    case ModConfigFieldType::Int: {
        if (!lua_isnumber(L, idx)) return false;
        const double v = lua_tonumber(L, idx);
        if (!std::isfinite(v)) return false;
        f.val_num = std::round(std::clamp(v, f.min_num, f.max_num));
        return true;
    }
    case ModConfigFieldType::Float: {
        if (!lua_isnumber(L, idx)) return false;
        const double v = lua_tonumber(L, idx);
        if (!std::isfinite(v)) return false;
        f.val_num = std::clamp(v, f.min_num, f.max_num);
        return true;
    }
    case ModConfigFieldType::String:
    case ModConfigFieldType::Keybind: {
        if (!lua_isstring(L, idx)) return false;
        size_t len = 0;
        const char* s = lua_tolstring(L, idx, &len);
        f.val_str.assign(s, std::min<size_t>(len, 256));
        return true;
    }
    case ModConfigFieldType::Choice: {
        if (lua_isstring(L, idx)) {
            const char* s = lua_tostring(L, idx);
            for (size_t i = 0; i < f.options.size(); ++i) {
                if (f.options[i] == s) { f.val_choice = static_cast<int>(i); return true; }
            }
            return false;
        }
        if (lua_isinteger(L, idx)) {
            const int i1 = static_cast<int>(lua_tointeger(L, idx));
            if (i1 >= 1 && i1 <= static_cast<int>(f.options.size())) {
                f.val_choice = i1 - 1;
                return true;
            }
        }
        return false;
    }
    case ModConfigFieldType::Color: {
        if (!lua_istable(L, idx)) return false;
        float rgb[3]{0.0f, 0.0f, 0.0f};
        for (int c = 0; c < 3; ++c) {
            lua_rawgeti(L, idx, c + 1);
            const bool ok = lua_isnumber(L, -1);
            const double v = ok ? lua_tonumber(L, -1) : 0.0;
            lua_pop(L, 1);
            if (!ok || !std::isfinite(v)) return false;
            rgb[c] = std::clamp(static_cast<float>(v), 0.0f, 1.0f);
        }
        for (int c = 0; c < 3; ++c) f.val_rgb[c] = rgb[c];
        return true;
    }
    }
    return false;
}

int lua_dt_config_register(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    if (!lua_isnoneornil(L, 2)) luaL_checktype(L, 2, LUA_TFUNCTION);

    const std::wstring mod_key = lowercase_mod_key(g_host.current_mod_id);
    if (mod_key.empty()) return luaL_error(L, "dt.config.register requires an active mod context");

    auto old_it = g_host.mod_configs.find(mod_key);
    if (old_it != g_host.mod_configs.end() && old_it->second.on_change_ref != LUA_NOREF) {
        luaL_unref(L, LUA_REGISTRYINDEX, old_it->second.on_change_ref);
    }

    RegisteredModConfig cfg{};
    cfg.mod_id = g_host.current_mod_id;
    cfg.mod_name = g_host.current_mod_name;
    cfg.mod_id_utf8 = g_host.active_lua_mod_id_utf8;
    cfg.mod_name_utf8 = g_host.active_lua_mod_name_utf8;
    if (lua_isfunction(L, 2)) {
        lua_pushvalue(L, 2);
        cfg.on_change_ref = luaL_ref(L, LUA_REGISTRYINDEX);
    }

    const int n = static_cast<int>(std::min<lua_Integer>(lua_rawlen(L, 1), static_cast<lua_Integer>(kMaxModConfigFields)));
    std::unordered_map<std::string, bool> seen_keys;
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 1, i);
        if (!lua_istable(L, -1)) { lua_pop(L, 1); continue; }
        ModConfigField f{};
        lua_getfield(L, -1, "key");
        if (lua_isstring(L, -1)) f.key = lua_tostring(L, -1);
        lua_pop(L, 1);
        if (f.key.empty() || f.key.size() > 64 || seen_keys.count(f.key)) {
            lua_pop(L, 1);
            continue;
        }
        seen_keys[f.key] = true;

        lua_getfield(L, -1, "label");
        f.label = lua_isstring(L, -1) ? lua_tostring(L, -1) : f.key;
        lua_pop(L, 1);
        lua_getfield(L, -1, "description");
        if (lua_isstring(L, -1)) f.description = lua_tostring(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, -1, "section");
        if (lua_isstring(L, -1)) f.section = lua_tostring(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, -1, "unit");
        if (lua_isstring(L, -1)) f.unit = lua_tostring(L, -1);
        lua_pop(L, 1);

        std::string type_s = "bool";
        lua_getfield(L, -1, "type");
        if (lua_isstring(L, -1)) type_s = lua_tostring(L, -1);
        lua_pop(L, 1);
        if (type_s == "int" || type_s == "integer") f.type = ModConfigFieldType::Int;
        else if (type_s == "float" || type_s == "number") f.type = ModConfigFieldType::Float;
        else if (type_s == "string" || type_s == "text") f.type = ModConfigFieldType::String;
        else if (type_s == "choice" || type_s == "enum") f.type = ModConfigFieldType::Choice;
        else if (type_s == "color") f.type = ModConfigFieldType::Color;
        else if (type_s == "keybind") f.type = ModConfigFieldType::Keybind;
        else f.type = ModConfigFieldType::Bool;

        lua_getfield(L, -1, "min");
        if (lua_isnumber(L, -1)) f.min_num = lua_tonumber(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, -1, "max");
        if (lua_isnumber(L, -1)) f.max_num = lua_tonumber(L, -1);
        lua_pop(L, 1);
        if (f.max_num < f.min_num) std::swap(f.min_num, f.max_num);
        lua_getfield(L, -1, "step");
        if (lua_isnumber(L, -1) && lua_tonumber(L, -1) > 0.0) f.step_num = lua_tonumber(L, -1);
        lua_pop(L, 1);

        if (f.type == ModConfigFieldType::Choice) {
            lua_getfield(L, -1, "options");
            if (lua_istable(L, -1)) {
                const int on = static_cast<int>(std::min<lua_Integer>(lua_rawlen(L, -1), 64));
                for (int oi = 1; oi <= on; ++oi) {
                    lua_rawgeti(L, -1, oi);
                    if (lua_isstring(L, -1)) f.options.emplace_back(lua_tostring(L, -1));
                    lua_pop(L, 1);
                }
            }
            lua_pop(L, 1);
            if (f.options.empty()) { lua_pop(L, 1); continue; }
        }

        lua_getfield(L, -1, "default");
        if (!lua_isnil(L, -1)) {
            assign_config_field_from_lua(L, -1, f);
        }
        lua_pop(L, 1);
        f.def_bool = f.val_bool;
        f.def_num = f.val_num;
        f.def_str = f.val_str;
        f.def_choice = f.val_choice;
        for (int c = 0; c < 3; ++c) f.def_rgb[c] = f.val_rgb[c];

        load_config_field_from_storage(cfg.mod_id, f);
        cfg.fields.push_back(std::move(f));
        lua_pop(L, 1);
    }

    lua_createtable(L, 0, static_cast<int>(cfg.fields.size()));
    for (const auto& f : cfg.fields) {
        push_config_field_value(L, f);
        lua_setfield(L, -2, f.key.c_str());
    }
    g_host.mod_configs[mod_key] = std::move(cfg);
    return 1;
}

int lua_dt_config_get(lua_State* L) {
    const char* key = luaL_checkstring(L, 1);
    auto it = g_host.mod_configs.find(lowercase_mod_key(g_host.current_mod_id));
    if (it != g_host.mod_configs.end()) {
        for (const auto& f : it->second.fields) {
            if (f.key == key) {
                push_config_field_value(L, f);
                return 1;
            }
        }
    }
    lua_pushnil(L);
    return 1;
}

int lua_dt_config_set(lua_State* L) {
    const char* key = luaL_checkstring(L, 1);
    auto it = g_host.mod_configs.find(lowercase_mod_key(g_host.current_mod_id));
    if (it == g_host.mod_configs.end()) {
        lua_pushboolean(L, 0);
        return 1;
    }
    for (auto& f : it->second.fields) {
        if (f.key == key) {
            if (!assign_config_field_from_lua(L, 2, f)) {
                lua_pushboolean(L, 0);
                return 1;
            }
            save_config_field_to_storage(it->second.mod_id, f);
            notify_config_change_locked(L, it->second, f);
            lua_pushboolean(L, 1);
            return 1;
        }
    }
    lua_pushboolean(L, 0);
    return 1;
}

int lua_dt_config_all(lua_State* L) {
    lua_newtable(L);
    auto it = g_host.mod_configs.find(lowercase_mod_key(g_host.current_mod_id));
    if (it != g_host.mod_configs.end()) {
        for (const auto& f : it->second.fields) {
            push_config_field_value(L, f);
            lua_setfield(L, -2, f.key.c_str());
        }
    }
    return 1;
}

int lua_dt_config_reset(lua_State* L) {
    const char* target_key = lua_isstring(L, 1) ? lua_tostring(L, 1) : nullptr;
    auto it = g_host.mod_configs.find(lowercase_mod_key(g_host.current_mod_id));
    if (it == g_host.mod_configs.end()) {
        lua_pushboolean(L, 0);
        return 1;
    }
    bool any = false;
    for (auto& f : it->second.fields) {
        if (target_key && f.key != target_key) continue;
        f.val_bool = f.def_bool;
        f.val_num = f.def_num;
        f.val_str = f.def_str;
        f.val_choice = f.def_choice;
        for (int c = 0; c < 3; ++c) f.val_rgb[c] = f.def_rgb[c];
        save_config_field_to_storage(it->second.mod_id, f);
        notify_config_change_locked(L, it->second, f);
        any = true;
    }
    lua_pushboolean(L, any ? 1 : 0);
    return 1;
}

int lua_dt_config_on_change(lua_State* L) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    auto it = g_host.mod_configs.find(lowercase_mod_key(g_host.current_mod_id));
    if (it == g_host.mod_configs.end()) {
        return luaL_error(L, "Call dt.config.register before dt.config.on_change");
    }
    if (it->second.on_change_ref != LUA_NOREF) {
        luaL_unref(L, LUA_REGISTRYINDEX, it->second.on_change_ref);
    }
    lua_pushvalue(L, 1);
    it->second.on_change_ref = luaL_ref(L, LUA_REGISTRYINDEX);
    return 0;
}

int lua_dt_notify(lua_State* L) {
    const char* raw_msg = luaL_checkstring(L, 1);
    std::string msg = trim_ws(raw_msg ? raw_msg : "");
    if (msg.empty()) {
        lua_pushboolean(L, 0);
        return 1;
    }
    if (msg.size() > 200) {
        msg.resize(197);
        msg += "...";
    }
    uint8_t kind = 0;  // info
    if (lua_isstring(L, 2)) {
        const std::string k = ascii_lower(trim_ws(lua_tostring(L, 2)));
        if (k == "ok" || k == "success") kind = 1;
        else if (k == "warn" || k == "warning") kind = 2;
        else if (k == "error" || k == "err") kind = 3;
    }
    float duration = 3.5f;
    if (lua_isnumber(L, 3)) {
        const double d = static_cast<double>(lua_tonumber(L, 3));
        if (std::isfinite(d)) duration = std::clamp(static_cast<float>(d), 0.5f, 15.0f);
    }

    // Per-mod rate limit (burst 6, refill 2/s) to prevent accidental on_frame toast spam.
    ToastRateBucket& bucket = g_host.toast_rates[g_host.current_mod_id];
    const double now = g_host.session_time_sec;
    if (now > bucket.last_time_sec) {
        bucket.tokens = std::min(6.0, bucket.tokens + (now - bucket.last_time_sec) * 2.0);
        bucket.last_time_sec = now;
    }
    if (bucket.tokens < 1.0) {
        lua_pushboolean(L, 0);
        return 1;
    }
    bucket.tokens -= 1.0;

    if (g_host.toasts.size() >= kMaxActiveToasts) {
        g_host.toasts.pop_front();
    }
    g_host.toasts.push_back({std::move(msg), kind, duration, duration});
    g_toast_count.store(static_cast<unsigned int>(g_host.toasts.size()), std::memory_order_release);
    lua_pushboolean(L, 1);
    return 1;
}

int lua_dt_events_off(lua_State* L) {
    if (!lua_isinteger(L, 1)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const lua_Integer raw_id = lua_tointeger(L, 1);
    if (raw_id <= 0) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const bool ok = remove_handle_locked(L, static_cast<uint64_t>(raw_id), g_host.current_mod_id);
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int register_timer_impl(lua_State* L, bool repeating) {
    const double raw_sec = luaL_checknumber(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    if (!std::isfinite(raw_sec) || raw_sec < 0.0) {
        return luaL_error(L, "timer interval must be a non-negative finite number");
    }
    const double interval = repeating ? std::clamp(raw_sec, 0.01, 86400.0) : std::clamp(raw_sec, 0.0, 86400.0);
    bool sim_time = false;
    if (lua_istable(L, 3)) {
        lua_getfield(L, 3, "sim");
        if (lua_isboolean(L, -1)) sim_time = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
    }

    size_t& count = g_host.timers_per_mod[g_host.current_mod_id];
    if (count >= kMaxTimersPerMod) {
        return luaL_error(L, "mod exceeded maximum timer limit");
    }
    lua_pushvalue(L, 2);
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    std::string id_utf8;
    std::string name_utf8;
    wide_to_utf8(g_host.current_mod_id, id_utf8);
    wide_to_utf8(g_host.current_mod_name, name_utf8);
    const uint64_t handle = g_host.next_handle++;
    g_host.timers.push_back({
        handle,
        g_host.current_mod_id, g_host.current_mod_name,
        std::move(id_utf8), std::move(name_utf8),
        interval, interval, repeating, sim_time,
        ref, 0, false, false
    });
    ++count;
    lua_pushinteger(L, static_cast<lua_Integer>(handle));
    return 1;
}

int lua_dt_events_after(lua_State* L) { return register_timer_impl(L, false); }
int lua_dt_events_every(lua_State* L) { return register_timer_impl(L, true); }

int lua_dt_events_state(lua_State* L) {
    const GameState st = g_host.game_state != GameState::Unknown
        ? g_host.game_state
        : (g_last_frame_in_menu.load(std::memory_order_acquire) ? GameState::Menu : GameState::Gameplay);
    lua_pushstring(L, game_state_name(st));
    return 1;
}

int lua_dt_time_now(lua_State* L) {
    lua_pushnumber(L, g_host.session_time_sec);
    return 1;
}

int lua_dt_time_sim(lua_State* L) {
    lua_pushnumber(L, g_host.sim_time_sec);
    return 1;
}

int lua_dt_input_on_hotkey(lua_State* L) {
    const char* combo = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    PanelShowIn when = PanelShowIn::Gameplay;
    std::string id_utf8;
    std::string name_utf8;
    wide_to_utf8(g_host.current_mod_id, id_utf8);
    wide_to_utf8(g_host.current_mod_name, name_utf8);

    if (lua_istable(L, 3)) {
        lua_getfield(L, 3, "when");
        if (lua_isstring(L, -1)) {
            const char* raw_when = lua_tostring(L, -1);
            if (!parse_show_in(raw_when ? raw_when : "", when)) {
                emit_lua_log("WARN", id_utf8, "Unknown hotkey 'when' value; defaulting to 'gameplay'");
                when = PanelShowIn::Gameplay;
            }
        }
        lua_pop(L, 1);
    }

    PanelHotkey hk{};
    std::string hk_err;
    if (!parse_panel_hotkey(combo ? combo : "", hk, hk_err) || hk.vk == 0) {
        emit_lua_log("WARN", id_utf8, "Ignoring hotkey registration: " +
                     (hk_err.empty() ? std::string("empty hotkey") : hk_err));
        lua_pushnil(L);
        return 1;
    }

    size_t& count = g_host.script_hotkeys_per_mod[g_host.current_mod_id];
    if (count >= kMaxScriptHotkeysPerMod) {
        return luaL_error(L, "mod exceeded maximum hotkey limit");
    }

    for (const RegisteredUiPanel& p : g_host.ui_panels) {
        if (p.hotkey.vk == hk.vk && p.hotkey.modifiers == hk.modifiers) {
            emit_lua_log("WARN", id_utf8, "Hotkey '" + hk.label + "' conflicts with panel '" +
                         p.title + "' (" + p.mod_id_utf8 + ")");
            break;
        }
    }
    for (const RegisteredScriptHotkey& other : g_host.script_hotkeys) {
        if (!other.removed && other.hotkey.vk == hk.vk && other.hotkey.modifiers == hk.modifiers) {
            emit_lua_log("WARN", id_utf8, "Hotkey '" + hk.label + "' conflicts with hotkey from '" +
                         other.mod_id_utf8 + "'");
            break;
        }
    }

    lua_pushvalue(L, 2);
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    const uint64_t handle = g_host.next_handle++;
    g_host.script_hotkeys.push_back({
        handle,
        g_host.current_mod_id, g_host.current_mod_name,
        std::move(id_utf8), std::move(name_utf8),
        std::move(hk), when, ref, 0, false, false
    });
    ++count;
    update_active_counts_locked();
    lua_pushinteger(L, static_cast<lua_Integer>(handle));
    return 1;
}

int lua_dt_input_off_hotkey(lua_State* L) {
    return lua_dt_events_off(L);
}

int lua_dt_input_is_down(lua_State* L) {
    if (!lua_isstring(L, 1) || !g_input_api_active.load(std::memory_order_acquire)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    size_t len = 0;
    const char* raw = lua_tolstring(L, 1, &len);
    if (!raw || len == 0 || len > 128) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const std::string key = ascii_lower(std::string(raw, len));
    bool down = false;
    {
        std::lock_guard<std::mutex> guard(g_input_mutex);
        if (!g_input_state.captured) {
            const auto it = g_input_state.name_to_index.find(key);
            if (it != g_input_state.name_to_index.end() && it->second < g_input_state.curr_down.size()) {
                down = g_input_state.curr_down[it->second] != 0;
            }
        }
    }
    lua_pushboolean(L, down ? 1 : 0);
    return 1;
}

int lua_dt_input_just_pressed(lua_State* L) {
    if (!lua_isstring(L, 1) || !g_input_api_active.load(std::memory_order_acquire)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    size_t len = 0;
    const char* raw = lua_tolstring(L, 1, &len);
    if (!raw || len == 0 || len > 128) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const std::string key = ascii_lower(std::string(raw, len));
    bool pressed = false;
    {
        std::lock_guard<std::mutex> guard(g_input_mutex);
        if (!g_input_state.captured) {
            const auto it = g_input_state.name_to_index.find(key);
            if (it != g_input_state.name_to_index.end()) {
                const auto& edge_vec = tl_in_tick_dispatch
                    ? g_input_state.tick_just_pressed
                    : g_input_state.frame_just_pressed;
                if (it->second < edge_vec.size()) {
                    pressed = edge_vec[it->second] != 0;
                }
            }
        }
    }
    lua_pushboolean(L, pressed ? 1 : 0);
    return 1;
}

int lua_dt_input_axis(lua_State* L) {
    if (!lua_isstring(L, 1) || !g_input_api_active.load(std::memory_order_acquire)) {
        lua_pushnumber(L, 0.0);
        return 1;
    }
    size_t len = 0;
    const char* raw = lua_tolstring(L, 1, &len);
    if (!raw || len == 0 || len > 128) {
        lua_pushnumber(L, 0.0);
        return 1;
    }
    const std::string key = ascii_lower(std::string(raw, len));
    float value = 0.0f;
    {
        std::lock_guard<std::mutex> guard(g_input_mutex);
        if (!g_input_state.captured) {
            const auto it = g_input_state.name_to_index.find(key);
            if (it != g_input_state.name_to_index.end() && it->second < g_input_state.curr_axis.size()) {
                value = g_input_state.curr_axis[it->second];
            }
        }
    }
    lua_pushnumber(L, static_cast<double>(value));
    return 1;
}

int lua_dt_input_is_captured(lua_State* L) {
    bool captured = true;
    if (g_input_api_active.load(std::memory_order_acquire)) {
        std::lock_guard<std::mutex> guard(g_input_mutex);
        captured = g_input_state.captured;
    }
    lua_pushboolean(L, captured ? 1 : 0);
    return 1;
}

std::string make_panel_key(const std::wstring& mod_id, const char* panel_id) {
    std::string mod_utf8;
    wide_to_utf8(mod_id, mod_utf8);
    return ascii_lower(mod_utf8 + ":" + (panel_id ? panel_id : ""));
}

bool parse_panel_hotkey(const std::string& raw, PanelHotkey& out, std::string& err_out) {
    out = PanelHotkey{};
    err_out.clear();
    const std::string trimmed = trim_ws(raw);
    if (trimmed.empty()) return true;  // Empty string = no hotkey

    uint8_t mods = 0;
    uint16_t vk = 0;
    std::string key_label;

    size_t pos = 0;
    while (pos <= trimmed.size()) {
        size_t plus = trimmed.find('+', pos);
        if (plus == std::string::npos) plus = trimmed.size();
        const std::string raw_tok = trim_ws(trimmed.substr(pos, plus - pos));
        pos = plus + 1;
        if (raw_tok.empty()) {
            err_out = "empty key token in hotkey '" + trimmed + "'";
            return false;
        }
        std::string up = raw_tok;
        std::transform(up.begin(), up.end(), up.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });

        if (up == "CTRL" || up == "CONTROL") {
            mods |= kHotkeyModCtrl;
            continue;
        }
        if (up == "ALT") {
            mods |= kHotkeyModAlt;
            continue;
        }
        if (up == "SHIFT") {
            mods |= kHotkeyModShift;
            continue;
        }

        if (vk != 0) {
            err_out = "multiple keys in hotkey '" + trimmed + "'";
            return false;
        }

        if (up.size() == 1 && up[0] >= 'A' && up[0] <= 'Z') {
            vk = static_cast<uint16_t>(up[0]);
            key_label = up;
        } else if (up.size() == 1 && up[0] >= '0' && up[0] <= '9') {
            vk = static_cast<uint16_t>(up[0]);
            key_label = up;
        } else if (up.size() >= 2 && up[0] == 'F') {
            int fnum = 0;
            bool digits = true;
            for (size_t i = 1; i < up.size(); ++i) {
                if (up[i] < '0' || up[i] > '9') { digits = false; break; }
                fnum = fnum * 10 + (up[i] - '0');
            }
            if (digits && fnum >= 1 && fnum <= 12) {
                vk = static_cast<uint16_t>(VK_F1 + (fnum - 1));
                key_label = "F" + std::to_string(fnum);
            }
        } else if (up.size() == 7 && up.compare(0, 6, "NUMPAD") == 0 && up[6] >= '0' && up[6] <= '9') {
            vk = static_cast<uint16_t>(VK_NUMPAD0 + (up[6] - '0'));
            key_label = std::string("Numpad") + up[6];
        } else if (up == "TAB") {
            vk = VK_TAB; key_label = "Tab";
        } else if (up == "INSERT" || up == "INS") {
            vk = VK_INSERT; key_label = "Insert";
        } else if (up == "DELETE" || up == "DEL") {
            vk = VK_DELETE; key_label = "Delete";
        } else if (up == "HOME") {
            vk = VK_HOME; key_label = "Home";
        } else if (up == "END") {
            vk = VK_END; key_label = "End";
        } else if (up == "PAGEUP" || up == "PGUP") {
            vk = VK_PRIOR; key_label = "PageUp";
        } else if (up == "PAGEDOWN" || up == "PGDN") {
            vk = VK_NEXT; key_label = "PageDown";
        } else if (up == "GRAVE" || up == "OEM_3" || up == "`" || up == "~") {
            vk = VK_OEM_3; key_label = "`";
        } else if (up == "MINUS" || up == "-") {
            vk = VK_OEM_MINUS; key_label = "-";
        } else if (up == "EQUALS" || up == "=") {
            vk = VK_OEM_PLUS; key_label = "=";
        } else if (up == "LBRACKET" || up == "[") {
            vk = VK_OEM_4; key_label = "[";
        } else if (up == "RBRACKET" || up == "]") {
            vk = VK_OEM_6; key_label = "]";
        }

        if (vk == 0) {
            err_out = "unsupported key '" + raw_tok + "' in hotkey '" + trimmed + "'";
            return false;
        }
    }

    if (vk == 0) {
        err_out = "hotkey '" + trimmed + "' has modifiers but no key";
        return false;
    }

    // Reserve ModLoader's built-in global shortcuts.
    if (mods == kHotkeyModCtrl && (vk == VK_F11 || vk == VK_F12)) {
        err_out = "hotkey '" + trimmed + "' is reserved by ModLoader (Ctrl+F11 / Ctrl+F12)";
        return false;
    }

    std::string canonical;
    if (mods & kHotkeyModCtrl) canonical += "Ctrl+";
    if (mods & kHotkeyModAlt) canonical += "Alt+";
    if (mods & kHotkeyModShift) canonical += "Shift+";
    canonical += key_label;

    out.vk = vk;
    out.modifiers = mods;
    out.label = std::move(canonical);
    out.prev_down = false;
    return true;
}

void update_panel_hotkey_count_locked() {
    unsigned int with_hotkey = 0;
    for (const RegisteredUiPanel& p : g_host.ui_panels) {
        if (p.hotkey.vk != 0) ++with_hotkey;
    }
    g_panel_hotkey_count.store(with_hotkey, std::memory_order_release);
}

bool any_auto_cursor_panel_open_locked() {
    if (!g_ui_visible_atomic.load(std::memory_order_acquire)) return false;
    for (const RegisteredUiPanel& p : g_host.ui_panels) {
        if (!p.disabled && !p.hud && p.auto_cursor && p.open &&
            (p.show_in == PanelShowIn::Gameplay || p.show_in == PanelShowIn::All)) {
            return true;
        }
    }
    return false;
}

void on_panel_open_changed_locked(const RegisteredUiPanel& panel, bool was_open, bool is_open, bool in_menu) {
    if (panel.hud || !panel.auto_cursor || was_open == is_open) return;
    if (!g_cursor_hook_active.load(std::memory_order_acquire)) return;
    const GameState state = effective_game_state_locked(in_menu);
    if (is_open) {
        if (!in_menu && state != GameState::Loading &&
            panel_allowed_in_state(panel.show_in, state) &&
            g_ui_visible_atomic.load(std::memory_order_acquire)) {
            g_ui_cursor_mode.store(true, std::memory_order_release);
        }
    } else {
        if (!any_auto_cursor_panel_open_locked()) {
            g_ui_cursor_mode.store(false, std::memory_order_release);
        }
    }
}

bool toggle_panel_by_hotkey_locked(RegisteredUiPanel& panel, bool in_menu) {
    const GameState state = effective_game_state_locked(in_menu);
    if (!panel_allowed_in_state(panel.show_in, state)) return false;
    const bool ui_visible = g_ui_visible_atomic.load(std::memory_order_acquire);
    if (!ui_visible) {
        g_ui_visible_atomic.store(true, std::memory_order_release);
        panel.open = true;
        panel.disabled = false;
        panel.consecutive_errors = 0;
        on_panel_open_changed_locked(panel, false, true, in_menu);
        return true;
    }
    const bool was_open = panel.open;
    panel.open = !was_open;
    if (panel.open) {
        panel.disabled = false;
        panel.consecutive_errors = 0;
    }
    on_panel_open_changed_locked(panel, was_open, panel.open, in_menu);
    return true;
}

int lua_dt_ui_panel(lua_State* L) {
    const char* panel_id = luaL_checkstring(L, 1);
    const char* title = luaL_checkstring(L, 2);
    luaL_checktype(L, 3, LUA_TFUNCTION);
    if (!*panel_id || std::strlen(panel_id) > 64 || !*title || std::strlen(title) > 96) {
        return luaL_error(L, "invalid panel id or title");
    }
    const std::string key = make_panel_key(g_host.current_mod_id, panel_id);

    float x = 24.0f + static_cast<float>(g_host.ui_panels.size() % 4) * 36.0f;
    float y = 24.0f + static_cast<float>(g_host.ui_panels.size() % 4) * 36.0f;
    bool has_explicit_x = false;
    bool has_explicit_y = false;
    float offset_x = 0.0f;
    float offset_y = 0.0f;
    bool has_offset_x = false;
    bool has_offset_y = false;
    float width = 320.0f;
    bool has_width = false;
    bool hud = false;
    bool frameless = false;
    bool open = true;
    bool auto_cursor = false;
    PanelShowIn show_in = PanelShowIn::Gameplay;
    UiAnchor anchor = UiAnchor::None;
    std::string toolbar_label;
    PanelHotkey hotkey{};

    std::string id_utf8;
    std::string name_utf8;
    wide_to_utf8(g_host.current_mod_id, id_utf8);
    wide_to_utf8(g_host.current_mod_name, name_utf8);

    if (lua_istable(L, 4)) {
        lua_getfield(L, 4, "x");
        if (lua_isnumber(L, -1)) { x = std::clamp(static_cast<float>(lua_tonumber(L, -1)), 0.0f, 3840.0f); has_explicit_x = true; }
        lua_pop(L, 1);
        lua_getfield(L, 4, "y");
        if (lua_isnumber(L, -1)) { y = std::clamp(static_cast<float>(lua_tonumber(L, -1)), 0.0f, 2160.0f); has_explicit_y = true; }
        lua_pop(L, 1);
        lua_getfield(L, 4, "offset_x");
        if (lua_isnumber(L, -1)) { offset_x = std::clamp(static_cast<float>(lua_tonumber(L, -1)), -2000.0f, 2000.0f); has_offset_x = true; }
        lua_pop(L, 1);
        lua_getfield(L, 4, "offset_y");
        if (lua_isnumber(L, -1)) { offset_y = std::clamp(static_cast<float>(lua_tonumber(L, -1)), -2000.0f, 2000.0f); has_offset_y = true; }
        lua_pop(L, 1);
        lua_getfield(L, 4, "anchor");
        if (lua_isstring(L, -1)) {
            const char* raw_anchor = lua_tostring(L, -1);
            if (!parse_anchor(raw_anchor ? raw_anchor : "", anchor)) {
                emit_lua_log("WARN", id_utf8, "Panel '" + std::string(panel_id) +
                             "' has unknown anchor value; using manual x/y");
                anchor = UiAnchor::None;
            }
        }
        lua_pop(L, 1);
        lua_getfield(L, 4, "width");
        if (lua_isnumber(L, -1)) {
            width = static_cast<float>(lua_tonumber(L, -1));
            has_width = true;
        }
        lua_pop(L, 1);
        lua_getfield(L, 4, "hud");
        if (lua_isboolean(L, -1)) hud = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
        lua_getfield(L, 4, "frameless");
        if (lua_isboolean(L, -1)) frameless = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
        lua_getfield(L, 4, "open");
        if (lua_isboolean(L, -1)) open = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
        lua_getfield(L, 4, "auto_cursor");
        if (lua_isboolean(L, -1)) auto_cursor = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
        lua_getfield(L, 4, "show_in");
        if (lua_isstring(L, -1)) {
            const char* raw_show = lua_tostring(L, -1);
            if (!parse_show_in(raw_show ? raw_show : "", show_in)) {
                emit_lua_log("WARN", id_utf8, "Panel '" + std::string(panel_id) +
                             "' has unknown show_in value; defaulting to 'gameplay'");
                show_in = PanelShowIn::Gameplay;
            }
        }
        lua_pop(L, 1);
        lua_getfield(L, 4, "toolbar");
        if (lua_isboolean(L, -1) && lua_toboolean(L, -1) != 0) {
            toolbar_label = title;
        } else if (lua_isstring(L, -1)) {
            const char* raw_tb = lua_tostring(L, -1);
            toolbar_label = trim_ws(raw_tb ? raw_tb : "");
        } else if (lua_istable(L, -1)) {
            lua_getfield(L, -1, "label");
            if (lua_isstring(L, -1)) {
                const char* raw_tb = lua_tostring(L, -1);
                toolbar_label = trim_ws(raw_tb ? raw_tb : "");
            } else {
                toolbar_label = title;
            }
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        if (toolbar_label.size() > 32) toolbar_label.resize(32);
        lua_getfield(L, 4, "hotkey");
        if (lua_isstring(L, -1)) {
            const char* raw_hk = lua_tostring(L, -1);
            std::string hk_err;
            if (!parse_panel_hotkey(raw_hk ? raw_hk : "", hotkey, hk_err)) {
                emit_lua_log("WARN", id_utf8, "Ignoring panel '" + std::string(panel_id) + "' " + hk_err);
                hotkey = PanelHotkey{};
            }
        }
        lua_pop(L, 1);
    }
    if (anchor != UiAnchor::None) {
        // Default 16 px inward margin from anchored screen edge unless caller specified offset_x/offset_y.
        if (has_offset_x) {
            x = offset_x;
        } else if (!has_explicit_x) {
            if (anchor == UiAnchor::TopLeft || anchor == UiAnchor::BottomLeft) x = 16.0f;
            else if (anchor == UiAnchor::TopRight || anchor == UiAnchor::BottomRight) x = -16.0f;
            else x = 0.0f;
        }
        if (has_offset_y) {
            y = offset_y;
        } else if (!has_explicit_y) {
            if (anchor == UiAnchor::TopLeft || anchor == UiAnchor::TopCenter || anchor == UiAnchor::TopRight) y = 16.0f;
            else y = -16.0f;
        }
    }
    if (hud) {
        auto_cursor = false;
    } else {
        frameless = false;
    }
    if (has_width) {
        width = std::clamp(width, (hud && frameless) ? 80.0f : 180.0f, 900.0f);
    }

    if (hotkey.vk != 0) {
        for (const RegisteredUiPanel& other : g_host.ui_panels) {
            if (other.key != key && other.hotkey.vk == hotkey.vk &&
                other.hotkey.modifiers == hotkey.modifiers) {
                emit_lua_log("WARN", id_utf8,
                             "Panel '" + std::string(panel_id) + "' hotkey '" + hotkey.label +
                             "' conflicts with panel '" + other.title + "' (" + other.mod_id_utf8 + ")");
                break;
            }
        }
    }

    lua_pushvalue(L, 3);
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);

    for (RegisteredUiPanel& existing : g_host.ui_panels) {
        if (existing.key == key) {
            if (existing.callback_ref != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, existing.callback_ref);
            existing.title = title;
            existing.x = x;
            existing.y = y;
            existing.width = width;
            existing.hud = hud;
            existing.frameless = frameless;
            existing.open = open;
            existing.auto_cursor = auto_cursor;
            existing.show_in = show_in;
            existing.anchor = anchor;
            existing.toolbar_label = std::move(toolbar_label);
            existing.hotkey = std::move(hotkey);
            existing.callback_ref = ref;
            existing.consecutive_errors = 0;
            existing.disabled = false;
            update_panel_hotkey_count_locked();
            update_active_counts_locked();
            return 0;
        }
    }

    size_t& count = g_host.panels_per_mod[g_host.current_mod_id];
    if (count >= kMaxPanelsPerMod) {
        luaL_unref(L, LUA_REGISTRYINDEX, ref);
        return luaL_error(L, "mod exceeded maximum UI panel limit");
    }
    g_host.ui_panels.push_back({
        g_host.current_mod_id, g_host.current_mod_name,
        std::move(id_utf8), std::move(name_utf8),
        key, panel_id, title,
        x, y, width, hud, frameless, open, auto_cursor, show_in, anchor, std::move(toolbar_label), std::move(hotkey),
        ref, 0, false
    });
    ++count;
    g_panel_count.store(static_cast<unsigned int>(g_host.ui_panels.size()), std::memory_order_release);
    update_panel_hotkey_count_locked();
    update_active_counts_locked();
    return 0;
}

int lua_dt_ui_toolbar_button(lua_State* L) {
    const char* btn_id = luaL_checkstring(L, 1);
    const char* raw_label = luaL_checkstring(L, 2);
    luaL_checktype(L, 3, LUA_TFUNCTION);
    std::string label = trim_ws(raw_label ? raw_label : "");
    if (!*btn_id || std::strlen(btn_id) > 64 || label.empty()) {
        return luaL_error(L, "invalid toolbar button id or label");
    }
    if (label.size() > 32) label.resize(32);

    PanelShowIn show_in = PanelShowIn::Gameplay;
    if (lua_istable(L, 4)) {
        lua_getfield(L, 4, "show_in");
        if (lua_isstring(L, -1)) {
            const char* raw_show = lua_tostring(L, -1);
            PanelShowIn parsed{};
            if (parse_show_in(raw_show ? raw_show : "", parsed)) {
                show_in = parsed;
            }
        }
        lua_pop(L, 1);
    }

    const std::string key = std::string("btn:") + make_panel_key(g_host.current_mod_id, btn_id);
    lua_pushvalue(L, 3);
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);

    for (RegisteredToolbarButton& existing : g_host.toolbar_buttons) {
        if (!existing.removed && existing.key == key) {
            if (existing.callback_ref != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, existing.callback_ref);
            existing.label = std::move(label);
            existing.show_in = show_in;
            existing.callback_ref = ref;
            existing.consecutive_errors = 0;
            existing.disabled = false;
            update_active_counts_locked();
            lua_pushinteger(L, static_cast<lua_Integer>(existing.handle));
            return 1;
        }
    }

    size_t& count = g_host.toolbar_buttons_per_mod[g_host.current_mod_id];
    if (count >= kMaxToolbarButtonsPerMod) {
        luaL_unref(L, LUA_REGISTRYINDEX, ref);
        return luaL_error(L, "mod exceeded maximum toolbar button limit");
    }
    std::string id_utf8;
    std::string name_utf8;
    wide_to_utf8(g_host.current_mod_id, id_utf8);
    wide_to_utf8(g_host.current_mod_name, name_utf8);
    const uint64_t handle = g_host.next_handle++;
    g_host.toolbar_buttons.push_back({
        handle,
        g_host.current_mod_id, g_host.current_mod_name,
        std::move(id_utf8), std::move(name_utf8),
        key, std::move(label), show_in,
        ref, 0, false, false
    });
    ++count;
    update_active_counts_locked();
    lua_pushinteger(L, static_cast<lua_Integer>(handle));
    return 1;
}

int lua_dt_ui_remove_toolbar_button(lua_State* L) {
    if (lua_type(L, 1) == LUA_TSTRING) {
        const char* btn_id = lua_tostring(L, 1);
        if (!btn_id || !*btn_id) {
            lua_pushboolean(L, 0);
            return 1;
        }
        const std::string key = std::string("btn:") + make_panel_key(g_host.current_mod_id, btn_id);
        uint64_t handle = 0;
        for (const RegisteredToolbarButton& btn : g_host.toolbar_buttons) {
            if (!btn.removed && btn.key == key && btn.mod_id == g_host.current_mod_id) {
                handle = btn.handle;
                break;
            }
        }
        const bool ok = (handle != 0) && remove_handle_locked(L, handle, g_host.current_mod_id);
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }
    return lua_dt_events_off(L);
}

int lua_dt_ui_set_open(lua_State* L) {
    const char* panel_id = luaL_checkstring(L, 1);
    const bool open = lua_toboolean(L, 2) != 0;
    const std::string key = make_panel_key(g_host.current_mod_id, panel_id);
    for (RegisteredUiPanel& panel : g_host.ui_panels) {
        if (panel.key == key) {
            const bool was_open = panel.open;
            panel.open = open;
            on_panel_open_changed_locked(panel, was_open, open,
                                         g_last_frame_in_menu.load(std::memory_order_acquire));
            lua_pushboolean(L, 1);
            return 1;
        }
    }
    lua_pushboolean(L, 0);
    return 1;
}

int lua_dt_ui_is_open(lua_State* L) {
    const char* panel_id = luaL_checkstring(L, 1);
    const std::string key = make_panel_key(g_host.current_mod_id, panel_id);
    for (const RegisteredUiPanel& panel : g_host.ui_panels) {
        if (panel.key == key) {
            lua_pushboolean(L, panel.open ? 1 : 0);
            return 1;
        }
    }
    lua_pushboolean(L, 0);
    return 1;
}

int lua_dt_ui_is_visible(lua_State* L) {
    lua_pushboolean(L, g_ui_visible_atomic.load(std::memory_order_acquire) ? 1 : 0);
    return 1;
}

int lua_dt_ui_set_visible(lua_State* L) {
    const bool visible = lua_toboolean(L, 1) != 0;
    g_ui_visible_atomic.store(visible, std::memory_order_release);
    if (!visible) {
        g_ui_cursor_mode.store(false, std::memory_order_release);
    }
    return 0;
}

int lua_dt_ui_is_cursor_mode(lua_State* L) {
    const bool active = g_cursor_hook_active.load(std::memory_order_acquire) &&
                        g_ui_cursor_mode.load(std::memory_order_acquire);
    lua_pushboolean(L, active ? 1 : 0);
    return 1;
}

int lua_dt_ui_set_cursor_mode(lua_State* L) {
    if (g_cursor_hook_active.load(std::memory_order_acquire)) {
        g_ui_cursor_mode.store(lua_toboolean(L, 1) != 0, std::memory_order_release);
    }
    return 0;
}

int lua_dt_ui_screen_size(lua_State* L) {
    lua_pushnumber(L, g_host.last_viewport_w);
    lua_pushnumber(L, g_host.last_viewport_h);
    return 2;
}

DynamicUiImage* check_ui_image_ud(lua_State* L, int idx) {
    auto* ud = static_cast<LuaUiImageHandle*>(luaL_checkudata(L, idx, kUiImageMetatable));
    auto it = g_host.dynamic_images.find(ud->handle);
    if (it == g_host.dynamic_images.end()) {
        luaL_error(L, "DtUiImage has been destroyed");
        return nullptr;
    }
    return &it->second;
}

int lua_ui_image_size(lua_State* L) {
    auto* ud = static_cast<LuaUiImageHandle*>(luaL_checkudata(L, 1, kUiImageMetatable));
    auto it = g_host.dynamic_images.find(ud->handle);
    if (it == g_host.dynamic_images.end()) {
        lua_pushinteger(L, 0);
        lua_pushinteger(L, 0);
        return 2;
    }
    lua_pushinteger(L, it->second.width);
    lua_pushinteger(L, it->second.height);
    return 2;
}

int lua_ui_image_clear(lua_State* L) {
    DynamicUiImage* img = check_ui_image_ud(L, 1);
    const uint32_t col = lua_isnoneornil(L, 2) ? 0u : parse_lua_ui_color(L, 2);
    std::fill(img->pixels.begin(), img->pixels.end(), col);
    return 0;
}

int lua_ui_image_set_pixel(lua_State* L) {
    DynamicUiImage* img = check_ui_image_ud(L, 1);
    const int x = static_cast<int>(luaL_checkinteger(L, 2));
    const int y = static_cast<int>(luaL_checkinteger(L, 3));
    const uint32_t col = parse_lua_ui_color(L, 4);
    if (x >= 0 && x < img->width && y >= 0 && y < img->height) {
        img->pixels[static_cast<size_t>(y) * static_cast<size_t>(img->width) + static_cast<size_t>(x)] = col;
    }
    return 0;
}

int lua_ui_image_fill_rect(lua_State* L) {
    DynamicUiImage* img = check_ui_image_ud(L, 1);
    const int rx = static_cast<int>(luaL_checkinteger(L, 2));
    const int ry = static_cast<int>(luaL_checkinteger(L, 3));
    const int rw = static_cast<int>(luaL_checkinteger(L, 4));
    const int rh = static_cast<int>(luaL_checkinteger(L, 5));
    const uint32_t col = parse_lua_ui_color(L, 6);
    if (rw <= 0 || rh <= 0) return 0;
    const int x0 = std::max(0, rx);
    const int y0 = std::max(0, ry);
    const int x1 = std::min(img->width, rx + rw);
    const int y1 = std::min(img->height, ry + rh);
    for (int y = y0; y < y1; ++y) {
        uint32_t* row = img->pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(img->width);
        for (int x = x0; x < x1; ++x) row[x] = col;
    }
    return 0;
}

int lua_ui_image_draw_line(lua_State* L) {
    DynamicUiImage* img = check_ui_image_ud(L, 1);
    int x0 = static_cast<int>(luaL_checkinteger(L, 2));
    int y0 = static_cast<int>(luaL_checkinteger(L, 3));
    const int x1 = static_cast<int>(luaL_checkinteger(L, 4));
    const int y1 = static_cast<int>(luaL_checkinteger(L, 5));
    const uint32_t col = parse_lua_ui_color(L, 6);
    const int dx = std::abs(x1 - x0);
    const int dy = -std::abs(y1 - y0);
    const int sx = (x0 < x1) ? 1 : -1;
    const int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    for (int step = 0; step < 512; ++step) {
        if (x0 >= 0 && x0 < img->width && y0 >= 0 && y0 < img->height) {
            img->pixels[static_cast<size_t>(y0) * static_cast<size_t>(img->width) + static_cast<size_t>(x0)] = col;
        }
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
    return 0;
}

int lua_ui_image_draw_circle(lua_State* L) {
    DynamicUiImage* img = check_ui_image_ud(L, 1);
    const int cx = static_cast<int>(luaL_checkinteger(L, 2));
    const int cy = static_cast<int>(luaL_checkinteger(L, 3));
    const int r = std::clamp<int>(static_cast<int>(luaL_checkinteger(L, 4)), 0, kMaxDynamicUiImageDim);
    const uint32_t col = parse_lua_ui_color(L, 5);
    const bool filled = lua_isnoneornil(L, 6) ? true : (lua_toboolean(L, 6) != 0);
    const int r2 = r * r;
    const int inner2 = std::max(0, (r - 1) * (r - 1));
    const int y0 = std::max(0, cy - r);
    const int y1 = std::min(img->height - 1, cy + r);
    const int x0 = std::max(0, cx - r);
    const int x1 = std::min(img->width - 1, cx + r);
    for (int y = y0; y <= y1; ++y) {
        const int dy = y - cy;
        for (int x = x0; x <= x1; ++x) {
            const int dx = x - cx;
            const int d2 = dx * dx + dy * dy;
            if (d2 <= r2 && (filled || d2 >= inner2)) {
                img->pixels[static_cast<size_t>(y) * static_cast<size_t>(img->width) + static_cast<size_t>(x)] = col;
            }
        }
    }
    return 0;
}

int lua_ui_image_blit_heightmap(lua_State* L) {
    DynamicUiImage* img = check_ui_image_ud(L, 1);
    const double min_x = luaL_checknumber(L, 2);
    const double min_z = luaL_checknumber(L, 3);
    const double max_x = luaL_checknumber(L, 4);
    const double max_z = luaL_checknumber(L, 5);
    if (!std::isfinite(min_x) || !std::isfinite(min_z) || !std::isfinite(max_x) || !std::isfinite(max_z) ||
        max_x <= min_x || max_z <= min_z) {
        return luaL_error(L, "blit_heightmap expects finite bounds with max_x > min_x and max_z > min_z");
    }
    bool has_min_y = false, has_max_y = false, has_water_y = false;
    float fixed_min_y = 0.0f, fixed_max_y = 0.0f, water_y = 0.0f;
    bool contours = true;
    float contour_step = 4.0f;
    if (lua_istable(L, 6)) {
        lua_getfield(L, 6, "min_y");
        if (lua_isnumber(L, -1)) { has_min_y = true; fixed_min_y = static_cast<float>(lua_tonumber(L, -1)); }
        lua_pop(L, 1);
        lua_getfield(L, 6, "max_y");
        if (lua_isnumber(L, -1)) { has_max_y = true; fixed_max_y = static_cast<float>(lua_tonumber(L, -1)); }
        lua_pop(L, 1);
        lua_getfield(L, 6, "water_y");
        if (lua_isnumber(L, -1)) { has_water_y = true; water_y = static_cast<float>(lua_tonumber(L, -1)); }
        lua_pop(L, 1);
        lua_getfield(L, 6, "contours");
        if (lua_isboolean(L, -1)) contours = (lua_toboolean(L, -1) != 0);
        lua_pop(L, 1);
        lua_getfield(L, 6, "contour_step");
        if (lua_isnumber(L, -1)) contour_step = std::clamp(static_cast<float>(lua_tonumber(L, -1)), 0.5f, 100.0f);
        lua_pop(L, 1);
    }
    const int w = img->width;
    const int h = img->height;
    const size_t total = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::vector<float> heights(total, 0.0f);
    std::vector<uint8_t> valid(total, 0u);
    float min_h = 1.0e9f;
    float max_h = -1.0e9f;
    size_t valid_count = 0;
    for (int py = 0; py < h; ++py) {
        const float tz = (h > 1) ? (static_cast<float>(py) / static_cast<float>(h - 1)) : 0.5f;
        const float wz = static_cast<float>(min_z + (max_z - min_z) * static_cast<double>(tz));
        for (int px = 0; px < w; ++px) {
            const float tx = (w > 1) ? (static_cast<float>(px) / static_cast<float>(w - 1)) : 0.5f;
            const float wx = static_cast<float>(min_x + (max_x - min_x) * static_cast<double>(tx));
            float y_val = 0.0f;
            if (world_hud_query_height_at(wx, wz, y_val) && std::isfinite(y_val)) {
                const size_t idx = static_cast<size_t>(py) * static_cast<size_t>(w) + static_cast<size_t>(px);
                heights[idx] = y_val;
                valid[idx] = 1u;
                if (y_val < min_h) min_h = y_val;
                if (y_val > max_h) max_h = y_val;
                ++valid_count;
            }
        }
    }
    if (valid_count == 0) {
        lua_pushboolean(L, 0);
        lua_pushnumber(L, 0.0);
        lua_pushnumber(L, 0.0);
        return 3;
    }
    const float lo = has_min_y ? fixed_min_y : min_h;
    const float hi = has_max_y ? fixed_max_y : max_h;
    const float span = std::max(1.0f, hi - lo);
    const float cell_world = std::max(0.5f, static_cast<float>((max_x - min_x) / std::max(1, w - 1)));
    for (int py = 0; py < h; ++py) {
        for (int px = 0; px < w; ++px) {
            const size_t idx = static_cast<size_t>(py) * static_cast<size_t>(w) + static_cast<size_t>(px);
            if (!valid[idx]) {
                img->pixels[idx] = rgba_col32(28, 34, 42);
                continue;
            }
            const float yv = heights[idx];
            const float t = std::clamp((yv - lo) / span, 0.0f, 1.0f);
            // Directional NW hillshading from neighbors
            const int xl = std::max(0, px - 1);
            const int xr = std::min(w - 1, px + 1);
            const int yu = std::max(0, py - 1);
            const int yd = std::min(h - 1, py + 1);
            const size_t il = static_cast<size_t>(py) * static_cast<size_t>(w) + static_cast<size_t>(xl);
            const size_t ir = static_cast<size_t>(py) * static_cast<size_t>(w) + static_cast<size_t>(xr);
            const size_t iu = static_cast<size_t>(yu) * static_cast<size_t>(w) + static_cast<size_t>(px);
            const size_t id = static_cast<size_t>(yd) * static_cast<size_t>(w) + static_cast<size_t>(px);
            const float hl = valid[il] ? heights[il] : yv;
            const float hr = valid[ir] ? heights[ir] : yv;
            const float hu = valid[iu] ? heights[iu] : yv;
            const float hd = valid[id] ? heights[id] : yv;
            const float dx = (hr - hl) / (2.0f * cell_world);
            const float dz = (hd - hu) / (2.0f * cell_world);
            const float shade = std::clamp(1.0f - (dx * 0.45f + dz * 0.45f), 0.70f, 1.24f);

            float r = 0.0f, g = 0.0f, b = 0.0f;
            if (has_water_y && yv < water_y) {
                r = 56.0f; g = 104.0f; b = 138.0f;
            } else if (t < 0.35f) {
                const float k = t / 0.35f;
                r = 68.0f + k * 42.0f;
                g = 94.0f + k * 34.0f;
                b = 64.0f + k * 14.0f;
            } else if (t < 0.72f) {
                const float k = (t - 0.35f) / 0.37f;
                r = 110.0f + k * 66.0f;
                g = 128.0f + k * 24.0f;
                b = 78.0f + k * 16.0f;
            } else {
                const float k = (t - 0.72f) / 0.28f;
                r = 176.0f + k * 48.0f;
                g = 152.0f + k * 56.0f;
                b = 94.0f + k * 82.0f;
            }
            r *= shade; g *= shade; b *= shade;
            if (contours && contour_step > 0.0f) {
                const int band = static_cast<int>(std::floor(yv / contour_step));
                const int band_r = static_cast<int>(std::floor(hr / contour_step));
                const int band_d = static_cast<int>(std::floor(hd / contour_step));
                if (band != band_r || band != band_d) {
                    r *= 0.80f; g *= 0.80f; b *= 0.80f;
                }
            }
            img->pixels[idx] = rgba_col32(
                static_cast<uint8_t>(std::clamp(r, 0.0f, 255.0f)),
                static_cast<uint8_t>(std::clamp(g, 0.0f, 255.0f)),
                static_cast<uint8_t>(std::clamp(b, 0.0f, 255.0f)));
        }
    }
    lua_pushboolean(L, 1);
    lua_pushnumber(L, min_h);
    lua_pushnumber(L, max_h);
    return 3;
}

int lua_ui_image_destroy(lua_State* L) {
    auto* ud = static_cast<LuaUiImageHandle*>(luaL_checkudata(L, 1, kUiImageMetatable));
    auto it = g_host.dynamic_images.find(ud->handle);
    if (it != g_host.dynamic_images.end()) {
        g_host.dynamic_image_keys.erase(it->second.key);
        auto cnt = g_host.dynamic_images_per_mod.find(it->second.mod_id);
        if (cnt != g_host.dynamic_images_per_mod.end() && cnt->second > 0) --cnt->second;
        g_host.dynamic_images.erase(it);
    }
    ud->handle = 0;
    return 0;
}

int lua_dt_ui_create_image(lua_State* L) {
    const char* raw_id = luaL_checkstring(L, 1);
    const int width = static_cast<int>(luaL_checkinteger(L, 2));
    const int height = static_cast<int>(luaL_checkinteger(L, 3));
    if (!raw_id || !*raw_id) {
        return luaL_error(L, "dt.ui.create_image expects a non-empty string id");
    }
    if (width < 1 || width > kMaxDynamicUiImageDim || height < 1 || height > kMaxDynamicUiImageDim) {
        return luaL_error(L, "dt.ui.create_image expects width and height between 1 and 128");
    }
    const std::string key = g_host.active_lua_mod_id_utf8 + ":" + raw_id;
    uint64_t handle = 0;
    auto kit = g_host.dynamic_image_keys.find(key);
    if (kit != g_host.dynamic_image_keys.end()) {
        handle = kit->second;
        DynamicUiImage& existing = g_host.dynamic_images[handle];
        existing.width = width;
        existing.height = height;
        existing.pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height), rgba_col32(28, 34, 42));
    } else {
        size_t& count = g_host.dynamic_images_per_mod[g_host.current_mod_id];
        if (count >= kMaxDynamicUiImagesPerMod) {
            return luaL_error(L, "dt.ui.create_image limit exceeded (max 16 images per mod)");
        }
        handle = g_host.next_handle++;
        DynamicUiImage img{};
        img.handle = handle;
        img.mod_id = g_host.current_mod_id;
        img.key = key;
        img.width = width;
        img.height = height;
        img.pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height), rgba_col32(28, 34, 42));
        g_host.dynamic_images.emplace(handle, std::move(img));
        g_host.dynamic_image_keys[key] = handle;
        ++count;
    }
    auto* ud = static_cast<LuaUiImageHandle*>(lua_newuserdata(L, sizeof(LuaUiImageHandle)));
    ud->handle = handle;
    luaL_getmetatable(L, kUiImageMetatable);
    lua_setmetatable(L, -2);
    return 1;
}

int lua_dt_ui_get_image(lua_State* L) {
    const char* raw_id = luaL_checkstring(L, 1);
    const std::string key = g_host.active_lua_mod_id_utf8 + ":" + raw_id;
    auto kit = g_host.dynamic_image_keys.find(key);
    if (kit == g_host.dynamic_image_keys.end() ||
        g_host.dynamic_images.find(kit->second) == g_host.dynamic_images.end()) {
        lua_pushnil(L);
        return 1;
    }
    auto* ud = static_cast<LuaUiImageHandle*>(lua_newuserdata(L, sizeof(LuaUiImageHandle)));
    ud->handle = kit->second;
    luaL_getmetatable(L, kUiImageMetatable);
    lua_setmetatable(L, -2);
    return 1;
}

// --- dt.world / dt.camera / dt.map / dt.hud bindings (v0.8.8) ---

bool finite_float(double value) {
    constexpr double limit = std::numeric_limits<float>::max();
    return std::isfinite(value) && value >= -limit && value <= limit;
}

void set_number_field(lua_State* L, const char* key, double value) {
    lua_pushnumber(L, value);
    lua_setfield(L, -2, key);
}

void push_vec3_table(lua_State* L, double x, double y, double z) {
    lua_createtable(L, 0, 3);
    set_number_field(L, "x", x);
    set_number_field(L, "y", y);
    set_number_field(L, "z", z);
}

int lua_dt_world_time(lua_State* L) {
    WorldTimeSnapshot snap{};
    if (!world_hud_get_time(snap) || !snap.valid) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 3);
    lua_pushinteger(L, static_cast<lua_Integer>(snap.tick));
    lua_setfield(L, -2, "tick");
    set_number_field(L, "seconds", snap.seconds);
    set_number_field(L, "dt", snap.dt);
    return 1;
}

int lua_dt_world_height_at(lua_State* L) {
    const double x = luaL_checknumber(L, 1);
    const double z = luaL_checknumber(L, 2);
    float h = 0.0f;
    if (!finite_float(x) || !finite_float(z) ||
        !world_hud_query_height_at(static_cast<float>(x), static_cast<float>(z), h)) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushnumber(L, h);
    return 1;
}

int lua_dt_world_weather(lua_State* L) {
    WorldWeatherSnapshot snap{};
    if (!world_hud_get_weather(snap) || !snap.valid) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 8);
    set_number_field(L, "temp_c", snap.temp_c);
    set_number_field(L, "rain_mm_h", snap.rain_mm_h);
    set_number_field(L, "snow_m_h", snap.snow_m_h);
    lua_pushboolean(L, snap.rain_mm_h > 0.01f ? 1 : 0);
    lua_setfield(L, -2, "raining");
    lua_pushboolean(L, snap.snow_m_h > 0.0001f ? 1 : 0);
    lua_setfield(L, -2, "snowing");
    lua_pushboolean(L, snap.cycle ? 1 : 0);
    lua_setfield(L, -2, "cycle");
    lua_pushboolean(L, snap.precipitation ? 1 : 0);
    lua_setfield(L, -2, "precipitation");
    lua_pushboolean(L, snap.overridden ? 1 : 0);
    lua_setfield(L, -2, "overridden");
    return 1;
}

bool read_optional_num_field(lua_State* L, int tbl_idx, const char* key, bool& has_out, float& val_out) {
    lua_getfield(L, tbl_idx, key);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        return true;
    }
    if (!lua_isnumber(L, -1)) {
        lua_pop(L, 1);
        return false;
    }
    const double n = lua_tonumber(L, -1);
    lua_pop(L, 1);
    if (!std::isfinite(n)) return false;
    has_out = true;
    val_out = static_cast<float>(n);
    return true;
}

bool read_optional_bool_field(lua_State* L, int tbl_idx, const char* key, bool& has_out, bool& val_out) {
    lua_getfield(L, tbl_idx, key);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        return true;
    }
    if (!lua_isboolean(L, -1)) {
        lua_pop(L, 1);
        return false;
    }
    has_out = true;
    val_out = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    return true;
}

int lua_dt_world_set_weather(lua_State* L) {
    if (lua_isnoneornil(L, 1)) {
        const std::wstring mod_id = g_host.current_mod_id.empty() ? L"lua" : g_host.current_mod_id;
        world_hud_clear_weather_override(mod_id);
        lua_pushboolean(L, 1);
        return 1;
    }
    luaL_checktype(L, 1, LUA_TTABLE);
    WorldWeatherOverride ov{};
    if (!read_optional_num_field(L, 1, "temp_c", ov.has_temp, ov.temp_c) ||
        !read_optional_num_field(L, 1, "rain_mm_h", ov.has_rain, ov.rain_mm_h) ||
        !read_optional_num_field(L, 1, "snow_m_h", ov.has_snow, ov.snow_m_h) ||
        !read_optional_bool_field(L, 1, "cycle", ov.has_cycle, ov.cycle) ||
        !read_optional_bool_field(L, 1, "precipitation", ov.has_precipitation, ov.precipitation)) {
        return luaL_error(L, "dt.world.set_weather: invalid field type or non-finite number");
    }
    if (!ov.has_temp && !ov.has_rain && !ov.has_snow && !ov.has_cycle && !ov.has_precipitation) {
        return luaL_error(L, "dt.world.set_weather: table must set at least one weather field");
    }
    // Automatically pause the weather cycle timer when manually overriding values, unless caller set cycle explicitly.
    if ((ov.has_temp || ov.has_rain || ov.has_snow) && !ov.has_cycle) {
        ov.has_cycle = true;
        ov.cycle = false;
    }
    // Keep precipitation phase consistent when caller sets rain_mm_h or snow_m_h explicitly.
    if ((ov.has_rain || ov.has_snow) && !ov.has_precipitation) {
        ov.has_precipitation = true;
        ov.precipitation = (ov.has_rain && ov.rain_mm_h > 0.01f) || (ov.has_snow && ov.snow_m_h > 0.0001f);
    }
    const std::wstring mod_id = g_host.current_mod_id.empty() ? L"lua" : g_host.current_mod_id;
    if (!world_hud_set_weather_override(mod_id, ov)) {
        lua_pushboolean(L, 0);
        lua_pushliteral(L, "weather_control unavailable on this build");
        return 2;
    }
    lua_pushboolean(L, 1);
    return 1;
}

int lua_dt_world_clear_weather(lua_State* L) {
    const std::wstring mod_id = g_host.current_mod_id.empty() ? L"lua" : g_host.current_mod_id;
    lua_pushboolean(L, world_hud_clear_weather_override(mod_id) ? 1 : 0);
    return 1;
}

int lua_dt_world_env(lua_State* L) {
    WorldEnvSnapshot env{};
    if (!world_hud_get_env(env) || !env.valid) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 10);
    set_number_field(L, "sun_hour", env.sun_hour);
    set_number_field(L, "sun_azimuth_deg", env.sun_azimuth_deg);
    set_number_field(L, "sun_latitude_deg", env.sun_latitude_deg);
    set_number_field(L, "day_minutes", env.day_minutes);
    set_number_field(L, "cloud_coverage", env.cloud_coverage);
    set_number_field(L, "cloud_height", env.cloud_height);
    set_number_field(L, "cloud_shadow", env.cloud_shadow);
    set_number_field(L, "night_stars", env.night_stars);
    set_number_field(L, "night_cycle_minutes", env.night_cycle_minutes);
    lua_pushboolean(L, env.overridden ? 1 : 0);
    lua_setfield(L, -2, "overridden");
    return 1;
}

int lua_dt_world_set_env(lua_State* L) {
    if (lua_isnoneornil(L, 1)) {
        const std::wstring mod_id = g_host.current_mod_id.empty() ? L"lua" : g_host.current_mod_id;
        world_hud_clear_env_override(mod_id);
        lua_pushboolean(L, 1);
        return 1;
    }
    luaL_checktype(L, 1, LUA_TTABLE);
    WorldEnvOverride ov{};
    if (!read_optional_num_field(L, 1, "sun_hour", ov.has_sun_hour, ov.sun_hour) ||
        !read_optional_num_field(L, 1, "sun_azimuth_deg", ov.has_sun_azimuth_deg, ov.sun_azimuth_deg) ||
        !read_optional_num_field(L, 1, "sun_latitude_deg", ov.has_sun_latitude_deg, ov.sun_latitude_deg) ||
        !read_optional_num_field(L, 1, "day_minutes", ov.has_day_minutes, ov.day_minutes) ||
        !read_optional_num_field(L, 1, "cloud_coverage", ov.has_cloud_coverage, ov.cloud_coverage) ||
        !read_optional_num_field(L, 1, "cloud_height", ov.has_cloud_height, ov.cloud_height) ||
        !read_optional_num_field(L, 1, "cloud_shadow", ov.has_cloud_shadow, ov.cloud_shadow) ||
        !read_optional_num_field(L, 1, "night_stars", ov.has_night_stars, ov.night_stars) ||
        !read_optional_num_field(L, 1, "night_cycle_minutes", ov.has_night_cycle_minutes, ov.night_cycle_minutes)) {
        return luaL_error(L, "dt.world.set_env: invalid field type or non-finite number");
    }
    if (!ov.has_sun_hour && !ov.has_sun_azimuth_deg && !ov.has_sun_latitude_deg &&
        !ov.has_day_minutes && !ov.has_cloud_coverage && !ov.has_cloud_height &&
        !ov.has_cloud_shadow && !ov.has_night_stars && !ov.has_night_cycle_minutes) {
        return luaL_error(L, "dt.world.set_env: table must set at least one environment field");
    }
    const std::wstring mod_id = g_host.current_mod_id.empty() ? L"lua" : g_host.current_mod_id;
    if (!world_hud_set_env_override(mod_id, ov)) {
        lua_pushboolean(L, 0);
        lua_pushliteral(L, "env_control unavailable on this build");
        return 2;
    }
    lua_pushboolean(L, 1);
    return 1;
}

int lua_dt_world_clear_env(lua_State* L) {
    const std::wstring mod_id = g_host.current_mod_id.empty() ? L"lua" : g_host.current_mod_id;
    lua_pushboolean(L, world_hud_clear_env_override(mod_id) ? 1 : 0);
    return 1;
}

const char* camera_mode_name(int32_t code) {
    if (code == 0) return "chase";
    if (code == 1) return "cab";
    if (code < 0) return "unknown";
    return "free";
}

int lua_dt_camera_get(lua_State* L) {
    CameraSnapshot cam{};
    if (!world_hud_get_camera(cam) || !cam.valid) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 8);
    push_vec3_table(L, cam.eye_x, cam.eye_y, cam.eye_z);
    lua_setfield(L, -2, "pos");
    push_vec3_table(L, cam.dir_x, cam.dir_y, cam.dir_z);
    lua_setfield(L, -2, "dir");
    set_number_field(L, "fov", cam.fov_deg);
    set_number_field(L, "yaw", cam.yaw);
    set_number_field(L, "pitch", cam.pitch);
    set_number_field(L, "roll", cam.roll);
    set_number_field(L, "near", cam.z_near);
    lua_pushstring(L, camera_mode_name(cam.mode_code));
    lua_setfield(L, -2, "mode");
    return 1;
}

int lua_dt_map_is_open(lua_State* L) {
    lua_pushboolean(L, world_hud_is_map_open() ? 1 : 0);
    return 1;
}

int lua_dt_map_minimap_visible(lua_State* L) {
    lua_pushboolean(L, world_hud_is_minimap_visible() ? 1 : 0);
    return 1;
}

void push_map_bounds_table(lua_State* L, const MapBoundsSnapshot& b) {
    lua_createtable(L, 0, 7);
    set_number_field(L, "min_x", b.min_x);
    set_number_field(L, "min_z", b.min_z);
    set_number_field(L, "max_x", b.max_x);
    set_number_field(L, "max_z", b.max_z);
    set_number_field(L, "size_x", b.size_x);
    set_number_field(L, "size_z", b.size_z);
    set_number_field(L, "cell_size", b.cell_size);
}

void push_map_current_table(lua_State* L, const MapCurrentSnapshot& m) {
    lua_createtable(L, 0, 5);
    lua_pushlstring(L, m.id.data(), m.id.size());
    lua_setfield(L, -2, "id");
    lua_pushlstring(L, m.name.data(), m.name.size());
    lua_setfield(L, -2, "name");
    if (!m.resource.empty()) {
        lua_pushlstring(L, m.resource.data(), m.resource.size());
        lua_setfield(L, -2, "resource");
    }
    lua_pushboolean(L, m.loaded ? 1 : 0);
    lua_setfield(L, -2, "loaded");
    if (m.bounds.valid) {
        push_map_bounds_table(L, m.bounds);
        lua_setfield(L, -2, "bounds");
    }
}

int lua_dt_map_bounds(lua_State* L) {
    MapBoundsSnapshot b{};
    if (!world_hud_get_map_bounds(b) || !b.valid) {
        lua_pushnil(L);
        return 1;
    }
    push_map_bounds_table(L, b);
    return 1;
}

int lua_dt_map_current(lua_State* L) {
    MapCurrentSnapshot m{};
    if (!world_hud_get_map_current(m) || !m.valid) {
        lua_pushnil(L);
        return 1;
    }
    push_map_current_table(L, m);
    return 1;
}

int lua_dt_map_textures(lua_State* L) {
    MapTexturesSnapshot snap{};
    world_hud_get_map_textures(snap);
    const auto push_slot = [&](const MapTextureSlotSnapshot& s) {
        lua_createtable(L, 0, 2);
        lua_pushboolean(L, s.available ? 1 : 0);
        lua_setfield(L, -2, "available");
        lua_pushinteger(L, static_cast<lua_Integer>(s.captured_frame));
        lua_setfield(L, -2, "captured_frame");
    };
    lua_createtable(L, 0, 3);
    push_slot(snap.site_map);
    lua_setfield(L, -2, "site_map");
    push_slot(snap.minimap);
    lua_setfield(L, -2, "minimap");
    lua_pushboolean(L, g_map_circle_textured_active.load(std::memory_order_acquire) ? 1 : 0);
    lua_setfield(L, -2, "textured_circle");
    return 1;
}

int lua_dt_map_markers(lua_State* L) {
    // Caller already holds g_script_mutex via script_host_load_source / tick / frame / UI callbacks.
    lua_createtable(L, static_cast<int>(g_host.map_markers.size()), 0);
    int idx = 0;
    for (const auto& m : g_host.map_markers) {
        lua_createtable(L, 0, 5);
        lua_pushlstring(L, m.key.data(), m.key.size());
        lua_setfield(L, -2, "id");
        lua_pushlstring(L, m.label.data(), m.label.size());
        lua_setfield(L, -2, "label");
        lua_pushnumber(L, m.x);
        lua_setfield(L, -2, "x");
        lua_pushnumber(L, m.z);
        lua_setfield(L, -2, "z");
        lua_pushinteger(L, static_cast<lua_Integer>(m.rgba));
        lua_setfield(L, -2, "color");
        lua_rawseti(L, -2, ++idx);
    }
    return 1;
}

void push_vehicle_table(lua_State* L, const VehicleSnapshot& v) {
    lua_createtable(L, 0, 16);
    lua_pushinteger(L, static_cast<lua_Integer>(v.id));
    lua_setfield(L, -2, "id");
    lua_pushinteger(L, static_cast<lua_Integer>(v.slot));
    lua_setfield(L, -2, "slot");
    lua_pushlstring(L, v.name.data(), v.name.size());
    lua_setfield(L, -2, "name");
    lua_pushboolean(L, v.active ? 1 : 0);
    lua_setfield(L, -2, "active");
    if (v.seat_count >= 0) {
        lua_pushinteger(L, static_cast<lua_Integer>(v.seat_count));
        lua_setfield(L, -2, "seats");
        lua_pushboolean(L, v.seat_count > 0 ? 1 : 0);
        lua_setfield(L, -2, "drivable");
    }
    push_vec3_table(L, v.pos_x, v.pos_y, v.pos_z);
    lua_setfield(L, -2, "pos");
    push_vec3_table(L, v.dir_x, v.dir_y, v.dir_z);
    lua_setfield(L, -2, "dir");
    if (v.has_physics) {
        lua_createtable(L, 0, 7);
        set_number_field(L, "stock_engine_torque", v.stock_engine_torque);
        set_number_field(L, "stock_engine_max_rpm", v.stock_engine_max_rpm);
        set_number_field(L, "idle_rpm", v.idle_rpm);
        set_number_field(L, "engine_torque", v.engine_torque);
        set_number_field(L, "engine_max_rpm", v.engine_max_rpm);
        if (v.has_gear_ratios) set_number_field(L, "gear_ratio_scale", v.gear_ratio_scale);
        if (std::isfinite(v.drive_force)) set_number_field(L, "drive_force", v.drive_force);
        lua_setfield(L, -2, "physics");
    }
    if (v.has_traction) {
        lua_createtable(L, 0, 5);
        set_number_field(L, "stock_rimpull", v.stock_rimpull);
        set_number_field(L, "rimpull", v.rimpull);
        set_number_field(L, "stock_engine_power", v.stock_engine_power);
        set_number_field(L, "engine_power", v.engine_power);
        if (std::isfinite(v.drive_force)) set_number_field(L, "drive_force", v.drive_force);
        lua_setfield(L, -2, "traction");
    }
    set_number_field(L, "yaw", v.yaw);
    push_vec3_table(L, v.vel_x, v.vel_y, v.vel_z);
    lua_setfield(L, -2, "vel");
    set_number_field(L, "speed", v.speed);
    set_number_field(L, "speed_kmh", v.speed_kmh);
    if (v.rpm >= 0.0f) set_number_field(L, "rpm", v.rpm);
    if (v.rpm_max > 0.0f) set_number_field(L, "rpm_max", v.rpm_max);
    if (v.has_drive_info || v.has_top_speed) {
        if (v.top_speed > 0.0f) set_number_field(L, "top_speed", v.top_speed);
        if (v.has_top_speed && v.stock_top_speed > 0.0f) set_number_field(L, "stock_top_speed", v.stock_top_speed);
        if (v.range_count > 0) {
            lua_pushinteger(L, static_cast<lua_Integer>(v.range_count));
            lua_setfield(L, -2, "range_count");
            if (v.range > 0) {
                lua_pushinteger(L, static_cast<lua_Integer>(v.range));
                lua_setfield(L, -2, "range");
            }
        }
    }
}

int lua_dt_vehicle_list(lua_State* L) {
    if (!g_vehicle_api_active.load(std::memory_order_acquire)) {
        lua_newtable(L);
        return 1;
    }
    const std::vector<VehicleSnapshot> vehicles = world_hud_get_vehicles();
    lua_createtable(L, static_cast<int>(vehicles.size()), 0);
    for (size_t i = 0; i < vehicles.size(); ++i) {
        push_vehicle_table(L, vehicles[i]);
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

int lua_dt_vehicle_active(lua_State* L) {
    VehicleSnapshot active{};
    if (!g_vehicle_api_active.load(std::memory_order_acquire) ||
        !world_hud_get_active_vehicle(active)) {
        lua_pushnil(L);
        return 1;
    }
    push_vehicle_table(L, active);
    return 1;
}

int lua_dt_vehicle_get(lua_State* L) {
    const lua_Integer raw_id = luaL_checkinteger(L, 1);
    VehicleSnapshot snap{};
    if (raw_id <= 0 || raw_id > 0xFFFFFFFFLL ||
        !g_vehicle_api_active.load(std::memory_order_acquire) ||
        !world_hud_get_vehicle_by_id(static_cast<uint32_t>(raw_id), snap)) {
        lua_pushnil(L);
        return 1;
    }
    push_vehicle_table(L, snap);
    return 1;
}

int lua_dt_vehicle_count(lua_State* L) {
    const size_t count = g_vehicle_api_active.load(std::memory_order_acquire)
        ? world_hud_vehicle_count() : 0;
    lua_pushinteger(L, static_cast<lua_Integer>(count));
    return 1;
}

int lua_dt_vehicle_set(lua_State* L) {
    const lua_Integer id = luaL_checkinteger(L, 1);
    luaL_argcheck(L, id > 0 && id <= 0xFFFFFFFFLL, 1, "invalid vehicle id");
    size_t property_size = 0;
    const char* property = luaL_checklstring(L, 2, &property_size);
    const std::string_view name(property, property_size);
    const char* error = nullptr;
    if (name == "range") {
        lua_Integer range = 0;
        if (!lua_isnoneornil(L, 3)) {
            range = luaL_checkinteger(L, 3);
            luaL_argcheck(L, range > 0 && range <= 32, 3, "range must be an integer from 1 to 32");
        }
        error = world_hud_set_vehicle_range(g_host.current_mod_id, static_cast<uint32_t>(id),
                                            static_cast<int32_t>(range));
    } else {
        VehiclePhysicsProperty setting = VehiclePhysicsProperty::EngineTorque;
        if (name == "engine_max_rpm") setting = VehiclePhysicsProperty::EngineMaxRpm;
        else if (name == "gear_ratio_scale") setting = VehiclePhysicsProperty::GearRatioScale;
        else if (name == "rimpull") setting = VehiclePhysicsProperty::Rimpull;
        else if (name == "engine_power") setting = VehiclePhysicsProperty::EnginePower;
        else if (name == "top_speed") setting = VehiclePhysicsProperty::TopSpeed;
        else luaL_argcheck(L, name == "engine_torque", 2, "unsupported vehicle property");
        double value = 0.0;
        if (!lua_isnoneornil(L, 3)) {
            value = luaL_checknumber(L, 3);
            luaL_argcheck(L, std::isfinite(value) && value >= 0.0001 && value <= 1.0e8, 3,
                          "physics value must be finite and positive");
        }
        error = world_hud_set_vehicle_physics(g_host.current_mod_id, static_cast<uint32_t>(id),
                                               setting, static_cast<float>(value));
    }
    lua_pushboolean(L, error == nullptr);
    if (error) {
        lua_pushstring(L, error);
        return 2;
    }
    return 1;
}

int push_vehicle_request(lua_State* L, std::string class_name, uint32_t vehicle_id,
                         VehicleSpawnPlacement placement = {}) {
    uint32_t request_id = 0;
    const char* error = world_hud_queue_vehicle_command(g_host.current_mod_id, std::move(class_name),
                                                       vehicle_id, placement, request_id);
    if (error) {
        lua_pushnil(L);
        lua_pushstring(L, error);
        return 2;
    }
    lua_pushinteger(L, request_id);
    return 1;
}

int lua_dt_vehicle_spawn(lua_State* L) {
    size_t size = 0;
    const char* name = luaL_checklstring(L, 1, &size);
    luaL_argcheck(L, size >= 1 && size <= 32, 1, "invalid machine class name");
    VehicleSpawnPlacement placement{};
    if (lua_type(L, 2) == LUA_TSTRING) {
        size_t mode_size = 0;
        const char* mode = lua_tolstring(L, 2, &mode_size);
        luaL_argcheck(L, std::string_view(mode, mode_size) == "in_front", 2, "expected 'in_front' or { x, z }");
        placement.mode = VehicleSpawnPlacement::Mode::InFront;
    } else if (!lua_isnoneornil(L, 2)) {
        luaL_checktype(L, 2, LUA_TTABLE);
        bool has_x = false;
        bool has_z = false;
        luaL_argcheck(L, read_optional_num_field(L, 2, "x", has_x, placement.x) && has_x &&
            read_optional_num_field(L, 2, "z", has_z, placement.z) && has_z &&
            std::isfinite(placement.x) && std::isfinite(placement.z), 2, "expected finite x and z coordinates");
        placement.mode = VehicleSpawnPlacement::Mode::Coordinates;
    }
    return push_vehicle_request(L, std::string(name, size), 0, placement);
}

int lua_dt_vehicle_remove(lua_State* L) {
    const lua_Integer id = luaL_checkinteger(L, 1);
    luaL_argcheck(L, id > 0 && id <= 0xFFFFFFFFLL, 1, "invalid vehicle id");
    return push_vehicle_request(L, {}, static_cast<uint32_t>(id));
}

int lua_dt_vehicle_spawn_options(lua_State* L) {
    const auto options = world_hud_vehicle_spawn_options();
    lua_createtable(L, static_cast<int>(options.size()), 0);
    for (size_t i = 0; i < options.size(); ++i) {
        lua_createtable(L, 0, 3);
        lua_pushstring(L, options[i].class_name);
        lua_setfield(L, -2, "class");
        lua_pushboolean(L, options[i].delivery);
        lua_setfield(L, -2, "delivery");
        lua_pushboolean(L, options[i].placement);
        lua_setfield(L, -2, "placement");
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

int lua_dt_vehicle_result(lua_State* L) {
    const lua_Integer request = luaL_checkinteger(L, 1);
    luaL_argcheck(L, request > 0 && request <= 0xFFFFFFFFLL, 1, "invalid request id");
    uint32_t vehicle_id = 0;
    const char* error = nullptr;
    const char* status = world_hud_take_vehicle_result(g_host.current_mod_id, static_cast<uint32_t>(request),
                                                      vehicle_id, error);
    lua_pushstring(L, status);
    if (!status || (!error && vehicle_id == 0)) return 1;
    if (error) lua_pushstring(L, error);
    else lua_pushinteger(L, vehicle_id);
    return 2;
}

void push_entity_table(lua_State* L, const VehicleSnapshot& snapshot) {
    push_vehicle_table(L, snapshot);
    const char* kind = snapshot.name == "walker" ? "player" :
                       snapshot.name == "forward_station" ? "station" : "machine";
    lua_pushstring(L, kind);
    lua_setfield(L, -2, "kind");
}

int lua_dt_player_current(lua_State* L) {
    VehicleSnapshot snapshot;
    if (g_host.game_state == GameState::Menu || g_host.game_state == GameState::Loading ||
        !world_hud_get_local_player(snapshot)) {
        lua_pushnil(L);
        return 1;
    }
    push_vehicle_table(L, snapshot);
    lua_pushstring(L, snapshot.active ? "seated" : "on_foot");
    lua_setfield(L, -2, "mode");
    return 1;
}

int lua_dt_vehicle_teleport(lua_State* L) {
    const lua_Integer raw_id = lua_type(L, 1) == LUA_TNUMBER ? lua_tointeger(L, 1) : 0;
    float x = 0.0f, z = 0.0f, yaw = 0.0f;
    bool has_x = false, has_z = false, has_yaw = false;
    bool valid_args = raw_id > 0;
    if (valid_args && lua_istable(L, 2)) {
        valid_args = read_optional_num_field(L, 2, "x", has_x, x) && has_x && std::isfinite(x) &&
            read_optional_num_field(L, 2, "z", has_z, z) && has_z && std::isfinite(z) &&
            read_optional_num_field(L, 2, "yaw", has_yaw, yaw) && (!has_yaw || std::isfinite(yaw));
    } else if (valid_args && lua_isnumber(L, 2) && lua_isnumber(L, 3)) {
        x = static_cast<float>(lua_tonumber(L, 2));
        z = static_cast<float>(lua_tonumber(L, 3));
        valid_args = std::isfinite(x) && std::isfinite(z);
        if (valid_args && lua_isnumber(L, 4)) {
            has_yaw = true;
            yaw = static_cast<float>(lua_tonumber(L, 4));
            valid_args = std::isfinite(yaw);
        }
    } else {
        valid_args = false;
    }

    const char* reason = nullptr;
    const char* detail = nullptr;
    if (raw_id <= 0) {
        reason = "vehicle_not_found";
    } else if (!valid_args) {
        reason = "invalid_position";
    } else if (!world_hud_vehicle_teleport_available()) {
        reason = "unsupported_build";
    } else if (!tl_in_tick_dispatch || g_host.game_state != GameState::Gameplay) {
        reason = "tick_required";
    } else {
        reason = world_hud_teleport_vehicle(static_cast<uint32_t>(raw_id), x, z, has_yaw, yaw, detail);
    }

    lua_pushboolean(L, reason == nullptr);
    if (!reason) return 1;
    lua_pushstring(L, reason);
    if (detail) {
        lua_pushstring(L, detail);
        return 3;
    }
    return 2;
}

int lua_dt_vehicle_enter(lua_State* L) {
    const lua_Integer raw_id = lua_type(L, 1) == LUA_TNUMBER ? lua_tointeger(L, 1) : 0;
    int32_t seat_idx = 0;
    if (lua_isnumber(L, 2)) {
        seat_idx = static_cast<int32_t>(lua_tointeger(L, 2));
        if (seat_idx < 0 || seat_idx > 15) {
            lua_pushboolean(L, 0);
            lua_pushstring(L, "invalid_seat");
            return 2;
        }
    }
    const bool instant_camera = lua_isnoneornil(L, 3) ? true : (lua_toboolean(L, 3) != 0);
    const char* reason = nullptr;
    if (raw_id <= 0) {
        reason = "vehicle_not_found";
    } else if (!world_hud_vehicle_seat_available()) {
        reason = "unsupported_build";
    } else if (g_host.game_state != GameState::Gameplay) {
        reason = "local_gameplay_required";
    } else {
        reason = world_hud_enter_vehicle(static_cast<uint32_t>(raw_id), seat_idx, instant_camera);
    }
    lua_pushboolean(L, reason == nullptr);
    if (!reason) return 1;
    lua_pushstring(L, reason);
    return 2;
}

int lua_dt_vehicle_exit(lua_State* L) {
    const char* reason = nullptr;
    if (!world_hud_vehicle_seat_available()) {
        reason = "unsupported_build";
    } else if (g_host.game_state != GameState::Gameplay) {
        reason = "local_gameplay_required";
    } else {
        reason = world_hud_exit_vehicle();
    }
    lua_pushboolean(L, reason == nullptr);
    if (!reason) return 1;
    lua_pushstring(L, reason);
    return 2;
}

int lua_dt_player_teleport(lua_State* L) {
    float x = 0.0f, z = 0.0f, yaw = 0.0f;
    bool has_x = false, has_z = false, has_yaw = false;
    bool with_vehicle = true;
    bool valid_args = false;
    if (lua_istable(L, 1)) {
        valid_args = read_optional_num_field(L, 1, "x", has_x, x) && has_x && std::isfinite(x) &&
            read_optional_num_field(L, 1, "z", has_z, z) && has_z && std::isfinite(z) &&
            read_optional_num_field(L, 1, "yaw", has_yaw, yaw) && (!has_yaw || std::isfinite(yaw));
        lua_getfield(L, 1, "with_vehicle");
        if (lua_isboolean(L, -1)) with_vehicle = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
    } else if (lua_isnumber(L, 1) && lua_isnumber(L, 2)) {
        x = static_cast<float>(lua_tonumber(L, 1));
        z = static_cast<float>(lua_tonumber(L, 2));
        valid_args = std::isfinite(x) && std::isfinite(z);
        if (valid_args && lua_istable(L, 3)) {
            valid_args = read_optional_num_field(L, 3, "yaw", has_yaw, yaw) && (!has_yaw || std::isfinite(yaw));
            lua_getfield(L, 3, "with_vehicle");
            if (lua_isboolean(L, -1)) with_vehicle = lua_toboolean(L, -1) != 0;
            lua_pop(L, 1);
        } else if (valid_args && lua_isnumber(L, 3)) {
            has_yaw = true;
            yaw = static_cast<float>(lua_tonumber(L, 3));
            valid_args = std::isfinite(yaw);
        }
    }

    const char* reason = nullptr;
    const char* detail = nullptr;
    if (!valid_args) {
        reason = "invalid_position";
    } else if (!world_hud_player_teleport_available()) {
        reason = "unsupported_build";
    } else if (!tl_in_tick_dispatch || g_host.game_state != GameState::Gameplay) {
        reason = "tick_required";
    } else {
        reason = world_hud_teleport_local_player(x, z, has_yaw, yaw, with_vehicle, detail);
    }

    lua_pushboolean(L, reason == nullptr);
    if (!reason) return 1;
    lua_pushstring(L, reason);
    if (detail) {
        lua_pushstring(L, detail);
        return 3;
    }
    return 2;
}

int lua_dt_player_fly(lua_State* L) {
    PlayerFlySnapshot snap{};
    if (g_host.game_state == GameState::Menu || g_host.game_state == GameState::Loading ||
        !world_hud_get_player_fly(snap)) {
        lua_pushnil(L);
        return 1;
    }
    lua_newtable(L);
    lua_pushboolean(L, snap.active ? 1 : 0);
    lua_setfield(L, -2, "active");
    lua_pushboolean(L, snap.noclip ? 1 : 0);
    lua_setfield(L, -2, "noclip");
    lua_pushnumber(L, snap.speed);
    lua_setfield(L, -2, "speed");
    push_vec3_table(L, snap.pos_x, snap.pos_y, snap.pos_z);
    lua_setfield(L, -2, "pos");
    return 1;
}

int lua_dt_player_set_fly(lua_State* L) {
    if (!lua_isboolean(L, 1)) {
        lua_pushboolean(L, 0);
        lua_pushstring(L, "invalid_enabled");
        return 2;
    }
    const bool enabled = lua_toboolean(L, 1) != 0;
    bool has_noclip = false, noclip = true;
    bool has_speed = false;
    float speed = 18.0f;
    if (lua_istable(L, 2)) {
        lua_getfield(L, 2, "noclip");
        if (lua_isboolean(L, -1)) {
            has_noclip = true;
            noclip = lua_toboolean(L, -1) != 0;
        }
        lua_pop(L, 1);
        if (!read_optional_num_field(L, 2, "speed", has_speed, speed)) {
            lua_pushboolean(L, 0);
            lua_pushstring(L, "invalid_speed");
            return 2;
        }
    }
    const char* err = nullptr;
    if (g_host.game_state == GameState::Menu || g_host.game_state == GameState::Loading) {
        err = "local_gameplay_required";
    } else {
        err = world_hud_set_player_fly(enabled, has_noclip, noclip, has_speed, speed);
    }
    lua_pushboolean(L, err == nullptr ? 1 : 0);
    if (!err) return 1;
    lua_pushstring(L, err);
    return 2;
}

int lua_dt_economy_balance(lua_State* L) {
    double balance = 0.0;
    if (g_host.game_state == GameState::Menu || g_host.game_state == GameState::Loading ||
        !world_hud_get_balance(balance)) {
        lua_pushnil(L);
    } else {
        lua_pushnumber(L, balance);
    }
    return 1;
}

int lua_dt_economy_stats(lua_State* L) {
    EconomyStatsSnapshot stats{};
    if (g_host.game_state == GameState::Menu || g_host.game_state == GameState::Loading ||
        !world_hud_get_economy_stats(stats)) {
        lua_pushnil(L);
        return 1;
    }
    lua_newtable(L);
    lua_pushnumber(L, stats.balance);
    lua_setfield(L, -2, "balance");
    lua_pushnumber(L, stats.starting_balance);
    lua_setfield(L, -2, "starting_balance");
    lua_pushnumber(L, stats.total_sales);
    lua_setfield(L, -2, "total_sales");
    lua_pushnumber(L, stats.recovery_paid);
    lua_setfield(L, -2, "recovery_paid");
    lua_pushnumber(L, stats.net_change);
    lua_setfield(L, -2, "net_change");
    return 1;
}

template <bool Absolute, bool Spend = false>
int lua_dt_economy_change(lua_State* L) {
    const double amount = lua_type(L, 1) == LUA_TNUMBER ? lua_tonumber(L, 1) : -1.0;
    const char* error = nullptr;
    double balance = 0.0;
    if (!std::isfinite(amount) || (Absolute ? amount < 0.0 : amount <= 0.0)) {
        error = "invalid_amount";
    } else if (!world_hud_local_context_available()) {
        error = "unsupported_build";
    } else if (!tl_in_tick_dispatch || g_host.game_state != GameState::Gameplay) {
        error = "tick_required";
    } else {
        error = world_hud_change_balance(Spend ? -amount : amount, Absolute, balance);
    }
    if (error) {
        lua_pushnil(L);
        lua_pushstring(L, error);
        return 2;
    }
    lua_pushnumber(L, balance);
    return 1;
}

int lua_dt_entity_list(lua_State* L) {
    if (!world_hud_vehicle_lifecycle_available()) {
        lua_newtable(L);
        return 1;
    }
    const auto snapshots = world_hud_get_vehicles();
    lua_createtable(L, static_cast<int>(snapshots.size()), 0);
    for (size_t i = 0; i < snapshots.size(); ++i) {
        push_entity_table(L, snapshots[i]);
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

int lua_dt_entity_get(lua_State* L) {
    const lua_Integer id = luaL_checkinteger(L, 1);
    VehicleSnapshot snapshot{};
    if (id <= 0 || id > 0xFFFFFFFFLL || !world_hud_vehicle_lifecycle_available() ||
        !world_hud_get_vehicle_by_id(static_cast<uint32_t>(id), snapshot)) {
        lua_pushnil(L);
    } else {
        push_entity_table(L, snapshot);
    }
    return 1;
}

int lua_dt_entity_count(lua_State* L) {
    lua_pushinteger(L, static_cast<lua_Integer>(
        world_hud_vehicle_lifecycle_available() ? world_hud_vehicle_count() : 0));
    return 1;
}

void push_game_feature_table(lua_State* L, const GameFeatureSnapshot& f) {
    lua_createtable(L, 0, 7);
    lua_pushlstring(L, f.id.data(), f.id.size());
    lua_setfield(L, -2, "id");
    lua_pushlstring(L, f.label.data(), f.label.size());
    lua_setfield(L, -2, "label");
    lua_pushboolean(L, f.enabled ? 1 : 0);
    lua_setfield(L, -2, "enabled");
    lua_pushboolean(L, f.default_enabled ? 1 : 0);
    lua_setfield(L, -2, "default_enabled");
    lua_pushboolean(L, f.overridden ? 1 : 0);
    lua_setfield(L, -2, "overridden");
    lua_pushboolean(L, f.reversible ? 1 : 0);
    lua_setfield(L, -2, "reversible");
    lua_pushliteral(L, "session");
    lua_setfield(L, -2, "scope");
}

int lua_dt_game_session(lua_State* L) {
    const GameSessionSnapshot session = world_hud_local_context_available() &&
        g_host.game_state != GameState::Menu && g_host.game_state != GameState::Loading
        ? world_hud_game_session() : GameSessionSnapshot{};
    if (!session.mode) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, session.role ? 3 : 2);
    lua_pushstring(L, session.mode);
    lua_setfield(L, -2, "mode");
    lua_pushboolean(L, std::strcmp(session.mode, "local") == 0);
    lua_setfield(L, -2, "local_mutations");
    if (session.role) {
        lua_pushstring(L, session.role);
        lua_setfield(L, -2, "role");
    }
    return 1;
}

int lua_dt_game_features(lua_State* L) {
    if (!g_game_features_active.load(std::memory_order_acquire)) {
        lua_newtable(L);
        return 1;
    }
    const std::vector<GameFeatureSnapshot> items = world_hud_list_game_features();
    lua_createtable(L, static_cast<int>(items.size()), 0);
    for (size_t i = 0; i < items.size(); ++i) {
        push_game_feature_table(L, items[i]);
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

int lua_dt_game_feature(lua_State* L) {
    const char* raw_id = luaL_checkstring(L, 1);
    GameFeatureSnapshot snap{};
    if (!raw_id || !g_game_features_active.load(std::memory_order_acquire) ||
        !world_hud_get_game_feature(raw_id, snap)) {
        lua_pushnil(L);
        return 1;
    }
    push_game_feature_table(L, snap);
    return 1;
}

int lua_dt_game_set_feature_enabled(lua_State* L) {
    const char* raw_id = luaL_checkstring(L, 1);
    if (!raw_id || !world_hud_is_known_game_feature(raw_id)) {
        return luaL_error(L, "dt.game.set_feature_enabled: unknown or non-allowlisted feature '%s'",
                          raw_id ? raw_id : "");
    }
    if (!lua_isnoneornil(L, 3)) {
        const char* scope = luaL_checkstring(L, 3);
        if (!scope || ascii_lower(trim_ws(scope)) != "session") {
            return luaL_error(L, "dt.game.set_feature_enabled: unsupported scope '%s' (only 'session' is allowed)",
                              scope ? scope : "");
        }
    }
    if (!g_game_features_active.load(std::memory_order_acquire)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    if (lua_isnoneornil(L, 2)) {
        const bool cleared = world_hud_clear_game_feature_override(g_host.current_mod_id, raw_id);
        lua_pushboolean(L, cleared ? 1 : 0);
        return 1;
    }
    luaL_checktype(L, 2, LUA_TBOOLEAN);
    const bool enabled = lua_toboolean(L, 2) != 0;
    const bool ok = world_hud_set_game_feature_override(g_host.current_mod_id, raw_id, enabled);
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int lua_dt_game_clear_feature(lua_State* L) {
    if (lua_isnoneornil(L, 1)) {
        const bool cleared = g_game_features_active.load(std::memory_order_acquire) &&
            world_hud_clear_game_feature_overrides(g_host.current_mod_id);
        lua_pushboolean(L, cleared);
        return 1;
    }
    const char* raw_id = luaL_checkstring(L, 1);
    if (!raw_id || !world_hud_is_known_game_feature(raw_id)) {
        return luaL_error(L, "dt.game.clear_feature: unknown or non-allowlisted feature '%s'",
                          raw_id ? raw_id : "");
    }
    if (!g_game_features_active.load(std::memory_order_acquire)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const bool cleared = world_hud_clear_game_feature_override(g_host.current_mod_id, raw_id);
    lua_pushboolean(L, cleared ? 1 : 0);
    return 1;
}

bool valid_marker_id(const char* id, size_t len) {
    if (!id || len == 0 || len > 64) return false;
    for (size_t i = 0; i < len; ++i) {
        const unsigned char ch = static_cast<unsigned char>(id[i]);
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || ch == '_' || ch == '.' || ch == ':' || ch == '-';
        if (!ok) return false;
    }
    return true;
}

std::string current_mod_scoped_key(const std::string& id) {
    std::string mod_utf8;
    wide_to_utf8(g_host.current_mod_id, mod_utf8);
    return ascii_lower(mod_utf8) + ":" + id;
}

int lua_dt_map_set_marker(lua_State* L) {
    size_t id_len = 0;
    const char* id = luaL_checklstring(L, 1, &id_len);
    luaL_checktype(L, 2, LUA_TTABLE);
    if (!valid_marker_id(id, id_len)) {
        return luaL_error(L, "dt.map.set_marker: id must be 1-64 chars of [A-Za-z0-9_.:-]");
    }
    lua_getfield(L, 2, "x");
    lua_getfield(L, 2, "z");
    if (!lua_isnumber(L, -2) || !lua_isnumber(L, -1)) {
        return luaL_error(L, "dt.map.set_marker: opts.x and opts.z must be numbers (world meters)");
    }
    const double x = lua_tonumber(L, -2);
    const double z = lua_tonumber(L, -1);
    lua_pop(L, 2);
    if (!finite_float(x) || !finite_float(z)) {
        return luaL_error(L, "dt.map.set_marker: opts.x and opts.z must be finite world coordinates");
    }
    if (!g_map_api_active.load(std::memory_order_acquire)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    std::string label;
    lua_getfield(L, 2, "label");
    if (lua_isstring(L, -1)) {
        size_t len = 0;
        const char* s = lua_tolstring(L, -1, &len);
        label.assign(s, std::min<size_t>(len, 48));
    }
    lua_pop(L, 1);
    lua_getfield(L, 2, "color");
    const uint32_t rgba = lua_isnoneornil(L, -1) ? rgba_col32(232, 76, 36) : parse_lua_ui_color(L, lua_gettop(L));
    lua_pop(L, 1);

    const std::string key = current_mod_scoped_key(id);
    for (RegisteredMapMarker& m : g_host.map_markers) {
        if (m.mod_id == g_host.current_mod_id && m.id == id) {
            m.label = std::move(label);
            m.x = static_cast<float>(x);
            m.z = static_cast<float>(z);
            m.rgba = rgba;
            lua_pushboolean(L, 1);
            return 1;
        }
    }
    size_t& count = g_host.map_markers_per_mod[g_host.current_mod_id];
    if (count >= kMaxMapMarkersPerMod) {
        return luaL_error(L, "mod exceeded maximum map marker limit (64)");
    }
    RegisteredMapMarker marker{};
    marker.mod_id = g_host.current_mod_id;
    marker.key = key;
    marker.id.assign(id, id_len);
    marker.label = std::move(label);
    marker.x = static_cast<float>(x);
    marker.z = static_cast<float>(z);
    marker.rgba = rgba;
    g_host.map_markers.push_back(std::move(marker));
    ++count;
    update_active_counts_locked();
    lua_pushboolean(L, 1);
    return 1;
}

int lua_dt_map_remove_marker(lua_State* L) {
    size_t id_len = 0;
    const char* id = luaL_checklstring(L, 1, &id_len);
    if (!valid_marker_id(id, id_len)) {
        return luaL_error(L, "dt.map.remove_marker: invalid marker id");
    }
    for (auto it = g_host.map_markers.begin(); it != g_host.map_markers.end(); ++it) {
        if (it->mod_id == g_host.current_mod_id && it->id == id) {
            g_host.map_markers.erase(it);
            decrement_mod_counter(g_host.map_markers_per_mod, g_host.current_mod_id);
            update_active_counts_locked();
            lua_pushboolean(L, 1);
            return 1;
        }
    }
    lua_pushboolean(L, 0);
    return 1;
}

int lua_dt_map_clear_markers(lua_State* L) {
    const std::wstring owner = g_host.current_mod_id;
    const size_t before = g_host.map_markers.size();
    g_host.map_markers.erase(
        std::remove_if(g_host.map_markers.begin(), g_host.map_markers.end(),
                       [&owner](const RegisteredMapMarker& m) { return m.mod_id == owner; }),
        g_host.map_markers.end());
    const size_t removed = before - g_host.map_markers.size();
    g_host.map_markers_per_mod[owner] = 0;
    update_active_counts_locked();
    lua_pushinteger(L, static_cast<lua_Integer>(removed));
    return 1;
}

int check_hud_slot(lua_State* L, int idx) {
    const char* name = luaL_checkstring(L, idx);
    const int slot = world_hud_slot_index(name ? name : "");
    if (slot < 0) {
        luaL_error(L, "unknown native HUD element '%s' (see dt.hud.list())", name ? name : "");
        return -1;
    }
    return slot;
}

int push_hud_names(lua_State* L, const std::vector<std::string>& slots) {
    lua_createtable(L, static_cast<int>(slots.size()), 0);
    for (size_t i = 0; i < slots.size(); ++i) {
        lua_pushlstring(L, slots[i].data(), slots[i].size());
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

int lua_dt_paint_add(lua_State* L) {
    size_t length = 0;
    const char* id = luaL_checklstring(L, 1, &length);
    const double rgb[]{luaL_checknumber(L, 2), luaL_checknumber(L, 3), luaL_checknumber(L, 4)};
    const char* error = nullptr;
    if (!paint_shop_available()) {
        error = "unsupported";
    } else if (!g_host.loading_script) {
        error = "initialization_only";
    } else if (length == 0 || length > 32) {
        error = "invalid_id";
    } else {
        error = paint_shop_add(g_host.active_lua_mod_id_utf8 + "." + std::string(id, length), rgb);
    }
    lua_pushboolean(L, error == nullptr);
    if (error) lua_pushstring(L, error);
    return error ? 2 : 1;
}

int lua_dt_paint_model_parts(lua_State* L) {
    lua_newtable(L);
    if (!world_hud_vehicle_model_paint_available()) return 1;

    lua_Integer model_index = 1;
    for (size_t first = 0; first < std::size(kVehiclePaintAreas);) {
        const auto model = kVehiclePaintAreas[first].model;
        size_t end = first + 1;
        while (end < std::size(kVehiclePaintAreas) && kVehiclePaintAreas[end].model == model) ++end;

        lua_createtable(L, 0, 2);
        lua_pushlstring(L, model.data(), model.size());
        lua_setfield(L, -2, "model");
        lua_createtable(L, static_cast<int>(end - first), 0);
        for (size_t i = first; i < end; ++i) {
            const auto part = kVehiclePaintAreas[i].part;
            lua_pushlstring(L, part.data(), part.size());
            lua_rawseti(L, -2, static_cast<lua_Integer>(i - first + 1));
        }
        lua_setfield(L, -2, "parts");
        lua_rawseti(L, -2, model_index++);
        first = end;
    }
    return 1;
}

int lua_dt_paint_set_model_part(lua_State* L) {
    size_t model_size = 0, part_size = 0;
    const char* model = luaL_checklstring(L, 1, &model_size);
    const char* part = luaL_checklstring(L, 2, &part_size);
    if (!lua_isnoneornil(L, 6)) luaL_checktype(L, 6, LUA_TBOOLEAN);
    const bool save_in_profile = lua_toboolean(L, 6) != 0;
    std::array<float, 3> rgb{};
    const char* error = nullptr;
    for (size_t i = 0; i < rgb.size(); ++i) {
        const double channel = luaL_checknumber(L, static_cast<int>(i + 3));
        if (!std::isfinite(channel) || channel < 0.0 || channel > 1.0) error = "invalid_color";
        else rgb[i] = static_cast<float>(channel);
    }
    if (!error) {
        if (!world_hud_vehicle_model_paint_available()) error = "unsupported_build";
        else if (!tl_in_tick_dispatch || g_host.game_state != GameState::Gameplay) error = "tick_required";
        else error = world_hud_set_vehicle_model_paint({model, model_size}, {part, part_size}, rgb, save_in_profile);
    }
    lua_pushboolean(L, error == nullptr);
    if (error) lua_pushstring(L, error);
    return error ? 2 : 1;
}

int lua_dt_hud_list(lua_State* L) {
    return push_hud_names(L, world_hud_list_slots());
}

int lua_dt_hud_windows(lua_State* L) {
    return push_hud_names(L, world_hud_list_drawn_windows());
}

int lua_dt_hud_set_visible(lua_State* L) {
    const int slot = check_hud_slot(L, 1);
    luaL_checktype(L, 2, LUA_TBOOLEAN);
    if (!world_hud_slot_active(slot)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const bool visible = lua_toboolean(L, 2) != 0;
    const std::wstring owner = g_host.current_mod_id;
    g_host.hud_hidden.erase(
        std::remove_if(g_host.hud_hidden.begin(), g_host.hud_hidden.end(),
                       [&](const RegisteredHudHide& h) { return h.slot == slot && h.mod_id == owner; }),
        g_host.hud_hidden.end());
    if (!visible) {
        g_host.hud_hidden.push_back({owner, slot});
    }
    update_active_counts_locked();
    lua_pushboolean(L, world_hud_slot_active(slot) ? 1 : 0);
    return 1;
}

int lua_dt_hud_is_visible(lua_State* L) {
    const int slot = check_hud_slot(L, 1);
    lua_pushboolean(L, world_hud_slot_active(slot) && script_host_hud_is_visible(slot));
    return 1;
}

int lua_dt_hud_set_pos(lua_State* L) {
    const int slot = check_hud_slot(L, 1);
    if (!world_hud_slot_active(slot) || !world_hud_slot_has_window(slot)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    NativeHudPosOverride ov{};
    if (!lua_isnoneornil(L, 2)) {
        luaL_checktype(L, 2, LUA_TTABLE);
        ov.active = true;
        ov.anchor = UiAnchor::TopLeft;
        lua_getfield(L, 2, "anchor");
        if (lua_isstring(L, -1)) {
            UiAnchor parsed = UiAnchor::TopLeft;
            if (!parse_anchor(lua_tostring(L, -1), parsed)) {
                return luaL_error(L, "dt.hud.set_pos: invalid anchor '%s'", lua_tostring(L, -1));
            }
            ov.anchor = parsed == UiAnchor::None ? UiAnchor::TopLeft : parsed;
        }
        lua_pop(L, 1);
        auto read_axis = [L](const char* primary, const char* alias) -> double {
            lua_getfield(L, 2, primary);
            if (!lua_isnil(L, -1)) {
                if (!lua_isnumber(L, -1)) {
                    lua_pop(L, 1);
                    luaL_error(L, "dt.hud.set_pos: %s must be a number", primary);
                }
                const double v = lua_tonumber(L, -1);
                lua_pop(L, 1);
                return v;
            }
            lua_pop(L, 1);
            lua_getfield(L, 2, alias);
            if (!lua_isnil(L, -1)) {
                if (!lua_isnumber(L, -1)) {
                    lua_pop(L, 1);
                    luaL_error(L, "dt.hud.set_pos: %s must be a number", alias);
                }
                const double v = lua_tonumber(L, -1);
                lua_pop(L, 1);
                return v;
            }
            lua_pop(L, 1);
            return 0.0;
        };
        const double x = read_axis("x", "offset_x");
        const double y = read_axis("y", "offset_y");
        if (!std::isfinite(x) || !std::isfinite(y)) {
            return luaL_error(L, "dt.hud.set_pos: x/offset_x and y/offset_y must be finite");
        }
        ov.x = static_cast<float>(std::clamp(x, -16384.0, 16384.0));
        ov.y = static_cast<float>(std::clamp(y, -16384.0, 16384.0));
    }
    const auto& owner = g_host.current_mod_id;
    g_host.hud_pos.erase(
        std::remove_if(g_host.hud_pos.begin(), g_host.hud_pos.end(),
                       [&](const RegisteredHudPos& p) { return p.slot == slot && p.mod_id == owner; }),
        g_host.hud_pos.end());
    if (ov.active) g_host.hud_pos.push_back({owner, slot, ov});
    update_active_counts_locked();
    lua_pushboolean(L, world_hud_slot_active(slot) ? 1 : 0);
    return 1;
}

RegisteredHudCallback make_hud_callback_locked(int slot, int ref, const char* kind) {
    RegisteredHudCallback cb{};
    cb.handle = g_host.next_handle++;
    cb.mod_id = g_host.current_mod_id;
    cb.mod_name = g_host.current_mod_name;
    wide_to_utf8(g_host.current_mod_id, cb.mod_id_utf8);
    wide_to_utf8(g_host.current_mod_name, cb.mod_name_utf8);
    const char* slot_name = world_hud_slot_name(slot);
    cb.draw_key = std::string("hud.") + kind + "." + (slot_name ? slot_name : "?") + "." +
                  ascii_lower(cb.mod_id_utf8) + "." + std::to_string(cb.handle);
    cb.slot = slot;
    cb.callback_ref = ref;
    return cb;
}

int lua_dt_hud_extend(lua_State* L) {
    const int slot = check_hud_slot(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    if (!world_hud_slot_active(slot) || !world_hud_slot_has_window(slot)) {
        lua_pushnil(L);
        return 1;
    }
    size_t& count = g_host.hud_extends_per_mod[g_host.current_mod_id];
    if (count >= kMaxHudExtendsPerMod) {
        return luaL_error(L, "mod exceeded maximum dt.hud.extend limit (16)");
    }
    lua_pushvalue(L, 2);
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    g_host.hud_extends.push_back(make_hud_callback_locked(slot, ref, "extend"));
    ++count;
    update_active_counts_locked();
    lua_pushinteger(L, static_cast<lua_Integer>(g_host.hud_extends.back().handle));
    return 1;
}

void remove_mod_hud_callbacks_locked(lua_State* L, std::vector<RegisteredHudCallback>& vec,
                                     std::unordered_map<std::wstring, size_t>& counter,
                                     const std::wstring& owner, int slot_or_all) {
    for (RegisteredHudCallback& cb : vec) {
        if (cb.removed || cb.mod_id != owner) continue;
        if (slot_or_all >= 0 && cb.slot != slot_or_all) continue;
        cb.removed = true;
        if (L && cb.callback_ref != LUA_NOREF) {
            luaL_unref(L, LUA_REGISTRYINDEX, cb.callback_ref);
            cb.callback_ref = LUA_NOREF;
        }
        decrement_mod_counter(counter, owner);
        g_host.needs_compaction = true;
    }
}

int lua_dt_hud_replace(lua_State* L) {
    const int slot = check_hud_slot(L, 1);
    const bool clear = lua_isnoneornil(L, 2);
    if (!clear) luaL_checktype(L, 2, LUA_TFUNCTION);
    if (!world_hud_slot_active(slot)) {
        lua_pushnil(L);
        return 1;
    }
    const std::wstring owner = g_host.current_mod_id;
    remove_mod_hud_callbacks_locked(L, g_host.hud_replaces, g_host.hud_replaces_per_mod, owner, slot);
    if (clear) {
        update_active_counts_locked();
        compact_removed_locked();
        lua_pushboolean(L, 1);
        return 1;
    }
    lua_pushvalue(L, 2);
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    g_host.hud_replaces.push_back(make_hud_callback_locked(slot, ref, "replace"));
    ++g_host.hud_replaces_per_mod[owner];
    const uint64_t handle = g_host.hud_replaces.back().handle;
    update_active_counts_locked();
    compact_removed_locked();
    lua_pushinteger(L, static_cast<lua_Integer>(handle));
    return 1;
}

int lua_dt_hud_clear(lua_State* L) {
    const int slot = lua_isnoneornil(L, 1) ? -1 : check_hud_slot(L, 1);
    const std::wstring owner = g_host.current_mod_id;
    g_host.hud_hidden.erase(
        std::remove_if(g_host.hud_hidden.begin(), g_host.hud_hidden.end(),
                       [&](const RegisteredHudHide& h) { return h.mod_id == owner && (slot < 0 || h.slot == slot); }),
        g_host.hud_hidden.end());
    g_host.hud_pos.erase(
        std::remove_if(g_host.hud_pos.begin(), g_host.hud_pos.end(),
                       [&](const RegisteredHudPos& p) { return p.mod_id == owner && (slot < 0 || p.slot == slot); }),
        g_host.hud_pos.end());
    remove_mod_hud_callbacks_locked(L, g_host.hud_extends, g_host.hud_extends_per_mod, owner, slot);
    remove_mod_hud_callbacks_locked(L, g_host.hud_replaces, g_host.hud_replaces_per_mod, owner, slot);
    update_active_counts_locked();
    compact_removed_locked();
    return 0;
}

// Invokes a native HUD draw callback stored at vec[idx]. Re-fetches the entry after the Lua call
// because callbacks may register new callbacks (vector growth) during execution.
bool invoke_hud_callback_locked(lua_State* L, std::vector<RegisteredHudCallback>& vec, size_t idx,
                                const UiDrawBridge& bridge, const char* kind) {
    {
        RegisteredHudCallback& cb = vec[idx];
        set_current_mod_utf8_locked(L, cb.mod_id, cb.mod_name, cb.mod_id_utf8, cb.mod_name_utf8);
        g_host.active_draw.bridge = &bridge;
        g_host.active_draw.panel_key = cb.draw_key;
        g_host.active_draw.widget_seq = 0;
        lua_rawgeti(L, LUA_REGISTRYINDEX, cb.callback_ref);
    }
    lua_rawgeti(L, LUA_REGISTRYINDEX, g_host.ui_table_ref);
    lua_sethook(L, &instruction_limit_hook, LUA_MASKCOUNT, kMaxLuaInstructionsPerFrame);
    const int status = lua_pcall(L, 1, 0, 0);
    lua_sethook(L, nullptr, 0, 0);
    while (g_host.active_draw.col_depth > 0) {
        --g_host.active_draw.col_depth;
        if (bridge.end_columns) bridge.end_columns(bridge.user);
    }
    while (g_host.active_draw.card_depth > 0) {
        --g_host.active_draw.card_depth;
        if (bridge.end_card) bridge.end_card(bridge.user);
    }
    while (g_host.active_draw.tab_view_depth > 0) {
        --g_host.active_draw.tab_view_depth;
        if (bridge.end_tab_view) bridge.end_tab_view(bridge.user);
    }
    while (g_host.active_draw.scroll_depth > 0) {
        --g_host.active_draw.scroll_depth;
        if (bridge.end_scroll) bridge.end_scroll(bridge.user);
    }
    g_host.active_draw = ActiveUiDrawState{};
    RegisteredHudCallback& cb = vec[idx];
    if (status != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        const std::string err_text = err ? err : "Lua HUD callback error";
        lua_pop(L, 1);
        ++cb.consecutive_errors;
        const char* slot_name = world_hud_slot_name(cb.slot);
        const std::string where = std::string("dt.hud.") + kind + "('" + (slot_name ? slot_name : "?") + "')";
        record_script_error_locked(cb.mod_name_utf8 + " (" + where + "): " + err_text);
        emit_lua_log("ERROR", cb.mod_id_utf8, where + " failed: " + err_text);
        if (cb.consecutive_errors >= kMaxConsecutiveCallbackErrors && !cb.disabled) {
            cb.disabled = true;
            emit_lua_log("ERROR", cb.mod_id_utf8,
                         "Disabled " + where + " after " + std::to_string(cb.consecutive_errors) +
                         " consecutive errors");
            update_active_counts_locked();
        }
    } else {
        cb.consecutive_errors = 0;
    }
    return status == LUA_OK;
}

void set_current_mod_utf8_locked(lua_State* L, const std::wstring& mod_id, const std::wstring& mod_name,
                                 const std::string& id_utf8, const std::string& name_utf8) {
    g_host.current_mod_id = mod_id;
    g_host.current_mod_name = mod_name;
    if (g_host.mod_table_ref != LUA_NOREF &&
        g_host.active_lua_mod_id_utf8 == id_utf8 &&
        g_host.active_lua_mod_name_utf8 == name_utf8) {
        return;
    }
    g_host.active_lua_mod_id_utf8 = id_utf8;
    g_host.active_lua_mod_name_utf8 = name_utf8;
    if (g_host.mod_table_ref != LUA_NOREF) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, g_host.mod_table_ref);
        lua_pushlstring(L, id_utf8.data(), id_utf8.size());
        lua_setfield(L, -2, "id");
        lua_pushlstring(L, name_utf8.data(), name_utf8.size());
        lua_setfield(L, -2, "name");
        lua_pop(L, 1);
    }
}

void set_current_mod_table_locked(lua_State* L, const std::wstring& mod_id, const std::wstring& mod_name) {
    std::string id_utf8;
    std::string name_utf8;
    wide_to_utf8(mod_id, id_utf8);
    wide_to_utf8(mod_name, name_utf8);
    set_current_mod_utf8_locked(L, mod_id, mod_name, id_utf8, name_utf8);
}

bool ensure_lua_vm_locked() {
    if (g_host.L) return true;
    g_host.memory = LuaMemoryTracker{};
    lua_State* L = lua_newstate(&bounded_lua_alloc, &g_host.memory);
    if (!L) return false;

    luaL_requiref(L, "_G", luaopen_base, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
    lua_pop(L, 1);

    // Strip unsafe globals from base library.
    for (const char* forbidden : {"dofile", "loadfile", "load", "collectgarbage", "package", "io", "os", "debug"}) {
        lua_pushnil(L);
        lua_setglobal(L, forbidden);
    }

    // Create global `dt` API table.
    lua_newtable(L);
    lua_pushstring(L, MODLOADER_VERSION);
    lua_setfield(L, -2, "api_version");
    lua_pushstring(L, g_overlay_mode.empty() ? "DYNAMIC" : g_overlay_mode.c_str());
    lua_setfield(L, -2, "overlay_mode");

    lua_pushcfunction(L, &lua_dt_has);
    lua_setfield(L, -2, "has");
    lua_pushcfunction(L, &lua_dt_log);
    lua_setfield(L, -2, "log");
    lua_pushcfunction(L, &lua_dt_warn);
    lua_setfield(L, -2, "warn");
    lua_pushcfunction(L, &lua_dt_error);
    lua_setfield(L, -2, "error");
    lua_pushcfunction(L, &lua_dt_notify);
    lua_setfield(L, -2, "notify");
    lua_pushcfunction(L, &lua_dt_on_resource);
    lua_setfield(L, -2, "on_resource");
    lua_pushcfunction(L, &lua_dt_on_toml);
    lua_setfield(L, -2, "on_toml");

    // Create `dt.storage` subtable.
    lua_newtable(L);
    lua_pushcfunction(L, &lua_dt_storage_get);
    lua_setfield(L, -2, "get");
    lua_pushcfunction(L, &lua_dt_storage_set);
    lua_setfield(L, -2, "set");
    lua_pushcfunction(L, &lua_dt_storage_delete);
    lua_setfield(L, -2, "delete");
    lua_pushcfunction(L, &lua_dt_storage_clear);
    lua_setfield(L, -2, "clear");
    lua_pushcfunction(L, &lua_dt_storage_save);
    lua_setfield(L, -2, "save");
    lua_setfield(L, -2, "storage");

    // Create `dt.config` subtable (Mod Config Schema API + MODS gear UI).
    lua_newtable(L);
    lua_pushcfunction(L, &lua_dt_config_register);
    lua_setfield(L, -2, "register");
    lua_pushcfunction(L, &lua_dt_config_register);
    lua_setfield(L, -2, "define");
    lua_pushcfunction(L, &lua_dt_config_get);
    lua_setfield(L, -2, "get");
    lua_pushcfunction(L, &lua_dt_config_set);
    lua_setfield(L, -2, "set");
    lua_pushcfunction(L, &lua_dt_config_all);
    lua_setfield(L, -2, "all");
    lua_pushcfunction(L, &lua_dt_config_reset);
    lua_setfield(L, -2, "reset");
    lua_pushcfunction(L, &lua_dt_config_on_change);
    lua_setfield(L, -2, "on_change");
    lua_setfield(L, -2, "config");

    // Create `dt.toml` subtable.
    lua_newtable(L);
    lua_pushcfunction(L, &lua_dt_toml_get);
    lua_setfield(L, -2, "get");
    lua_pushcfunction(L, &lua_dt_toml_set);
    lua_setfield(L, -2, "set");
    lua_pushcfunction(L, &lua_dt_toml_mul);
    lua_setfield(L, -2, "mul");
    lua_pushcfunction(L, &lua_dt_toml_add);
    lua_setfield(L, -2, "add");
    lua_setfield(L, -2, "toml");

    // Create `dt.events` subtable.
    lua_newtable(L);
    lua_pushcfunction(L, &lua_dt_events_on_frame);
    lua_setfield(L, -2, "on_frame");
    lua_pushcfunction(L, &lua_dt_events_on_tick);
    lua_setfield(L, -2, "on_tick");
    lua_pushcfunction(L, &lua_dt_events_on);
    lua_setfield(L, -2, "on");
    lua_pushcfunction(L, &lua_dt_events_off);
    lua_setfield(L, -2, "off");
    lua_pushcfunction(L, &lua_dt_events_emit);
    lua_setfield(L, -2, "emit");
    lua_pushcfunction(L, &lua_dt_events_after);
    lua_setfield(L, -2, "after");
    lua_pushcfunction(L, &lua_dt_events_every);
    lua_setfield(L, -2, "every");
    lua_pushcfunction(L, &lua_dt_events_state);
    lua_setfield(L, -2, "state");
    lua_setfield(L, -2, "events");

    // Create `dt.time` subtable.
    lua_newtable(L);
    lua_pushcfunction(L, &lua_dt_time_now);
    lua_setfield(L, -2, "now");
    lua_pushcfunction(L, &lua_dt_time_sim);
    lua_setfield(L, -2, "sim");
    lua_setfield(L, -2, "time");

    // Create `dt.input` subtable.
    lua_newtable(L);
    lua_pushcfunction(L, &lua_dt_input_is_down);
    lua_setfield(L, -2, "is_down");
    lua_pushcfunction(L, &lua_dt_input_just_pressed);
    lua_setfield(L, -2, "just_pressed");
    lua_pushcfunction(L, &lua_dt_input_axis);
    lua_setfield(L, -2, "axis");
    lua_pushcfunction(L, &lua_dt_input_is_captured);
    lua_setfield(L, -2, "is_captured");
    lua_pushcfunction(L, &lua_dt_input_on_hotkey);
    lua_setfield(L, -2, "on_hotkey");
    lua_pushcfunction(L, &lua_dt_input_off_hotkey);
    lua_setfield(L, -2, "off_hotkey");
    lua_setfield(L, -2, "input");

    static const luaL_Reg world_api[] = {
        {"time", lua_dt_world_time},
        {"height_at", lua_dt_world_height_at},
        {"weather", lua_dt_world_weather},
        {"set_weather", lua_dt_world_set_weather},
        {"clear_weather", lua_dt_world_clear_weather},
        {"env", lua_dt_world_env},
        {"set_env", lua_dt_world_set_env},
        {"clear_env", lua_dt_world_clear_env},
        {nullptr, nullptr},
    };
    luaL_newlib(L, world_api);
    lua_setfield(L, -2, "world");

    static const luaL_Reg camera_api[] = {
        {"get", lua_dt_camera_get}, {nullptr, nullptr},
    };
    luaL_newlib(L, camera_api);
    lua_setfield(L, -2, "camera");

    static const luaL_Reg map_api[] = {
        {"is_open", lua_dt_map_is_open}, {"minimap_visible", lua_dt_map_minimap_visible},
        {"bounds", lua_dt_map_bounds}, {"current", lua_dt_map_current},
        {"textures", lua_dt_map_textures}, {"markers", lua_dt_map_markers},
        {"set_marker", lua_dt_map_set_marker}, {"remove_marker", lua_dt_map_remove_marker},
        {"clear_markers", lua_dt_map_clear_markers}, {nullptr, nullptr},
    };
    luaL_newlib(L, map_api);
    lua_setfield(L, -2, "map");

    static const luaL_Reg hud_api[] = {
        {"list", lua_dt_hud_list}, {"windows", lua_dt_hud_windows},
        {"set_visible", lua_dt_hud_set_visible},
        {"is_visible", lua_dt_hud_is_visible}, {"set_pos", lua_dt_hud_set_pos},
        {"extend", lua_dt_hud_extend}, {"replace", lua_dt_hud_replace},
        {"clear", lua_dt_hud_clear}, {nullptr, nullptr},
    };
    luaL_newlib(L, hud_api);
    lua_setfield(L, -2, "hud");

    static const luaL_Reg paint_api[] = {
        {"add", lua_dt_paint_add}, {"model_parts", lua_dt_paint_model_parts},
        {"set_model_part", lua_dt_paint_set_model_part}, {nullptr, nullptr}};
    luaL_newlib(L, paint_api);
    lua_setfield(L, -2, "paint");

    static const luaL_Reg vehicle_api[] = {
        {"list", lua_dt_vehicle_list}, {"active", lua_dt_vehicle_active},
        {"get", lua_dt_vehicle_get}, {"count", lua_dt_vehicle_count},
        {"set", lua_dt_vehicle_set}, {"teleport", lua_dt_vehicle_teleport},
        {"enter", lua_dt_vehicle_enter}, {"exit", lua_dt_vehicle_exit},
        {"spawn", lua_dt_vehicle_spawn},
        {"spawn_options", lua_dt_vehicle_spawn_options},
        {"remove", lua_dt_vehicle_remove}, {"result", lua_dt_vehicle_result},
        {nullptr, nullptr},
    };
    luaL_newlib(L, vehicle_api);
    lua_setfield(L, -2, "vehicle");

    static const luaL_Reg entity_api[] = {
        {"list", lua_dt_entity_list}, {"get", lua_dt_entity_get},
        {"count", lua_dt_entity_count}, {nullptr, nullptr},
    };
    luaL_newlib(L, entity_api);
    lua_setfield(L, -2, "entity");

    static const luaL_Reg player_api[] = {
        {"current", lua_dt_player_current}, {"teleport", lua_dt_player_teleport},
        {"fly", lua_dt_player_fly}, {"set_fly", lua_dt_player_set_fly},
        {nullptr, nullptr},
    };
    luaL_newlib(L, player_api);
    lua_setfield(L, -2, "player");

    static const luaL_Reg economy_api[] = {
        {"balance", lua_dt_economy_balance},
        {"stats", lua_dt_economy_stats},
        {"add", lua_dt_economy_change<false>},
        {"spend", lua_dt_economy_change<false, true>},
        {"set_balance", lua_dt_economy_change<true>},
        {nullptr, nullptr},
    };
    luaL_newlib(L, economy_api);
    lua_setfield(L, -2, "economy");

    static const luaL_Reg game_api[] = {
        {"session", lua_dt_game_session},
        {"features", lua_dt_game_features}, {"feature", lua_dt_game_feature},
        {"set_feature_enabled", lua_dt_game_set_feature_enabled},
        {"clear_feature", lua_dt_game_clear_feature},
        {nullptr, nullptr},
    };
    luaL_newlib(L, game_api);
    lua_setfield(L, -2, "game");

    // Create `dt.ui` subtable.
    lua_newtable(L);
    lua_pushcfunction(L, &lua_dt_ui_panel);
    lua_setfield(L, -2, "panel");
    lua_pushcfunction(L, &lua_dt_ui_set_open);
    lua_setfield(L, -2, "set_open");
    lua_pushcfunction(L, &lua_dt_ui_is_open);
    lua_setfield(L, -2, "is_open");
    lua_pushcfunction(L, &lua_dt_ui_is_visible);
    lua_setfield(L, -2, "is_visible");
    lua_pushcfunction(L, &lua_dt_ui_set_visible);
    lua_setfield(L, -2, "set_visible");
    lua_pushcfunction(L, &lua_dt_ui_is_cursor_mode);
    lua_setfield(L, -2, "is_cursor_mode");
    lua_pushcfunction(L, &lua_dt_ui_set_cursor_mode);
    lua_setfield(L, -2, "set_cursor_mode");
    lua_pushcfunction(L, &lua_dt_notify);
    lua_setfield(L, -2, "notify");
    lua_pushcfunction(L, &lua_dt_ui_toolbar_button);
    lua_setfield(L, -2, "toolbar_button");
    lua_pushcfunction(L, &lua_dt_ui_remove_toolbar_button);
    lua_setfield(L, -2, "remove_toolbar_button");
    lua_pushcfunction(L, &lua_dt_ui_screen_size);
    lua_setfield(L, -2, "screen_size");
    lua_pushcfunction(L, &lua_dt_ui_create_image);
    lua_setfield(L, -2, "create_image");
    lua_pushcfunction(L, &lua_dt_ui_get_image);
    lua_setfield(L, -2, "get_image");
    lua_setfield(L, -2, "ui");

    // Pre-allocate reusable `dt.mod`, `frame`, and scoped `ui` tables to avoid per-frame GC churn.
    lua_newtable(L);
    lua_pushvalue(L, -1);
    g_host.mod_table_ref = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_setfield(L, -2, "mod");

    lua_setglobal(L, "dt");

    lua_createtable(L, 0, 5);
    g_host.frame_table_ref = luaL_ref(L, LUA_REGISTRYINDEX);

    push_scoped_ui_table(L);
    g_host.ui_table_ref = luaL_ref(L, LUA_REGISTRYINDEX);

    // Register metatable for zero-copy native TOML documents (`dt.on_toml` / `ctx.toml`).
    if (luaL_newmetatable(L, kTomlDocMetatable)) {
        static const luaL_Reg toml_doc_methods[] = {
            {"get", lua_toml_doc_get},
            {"set", lua_toml_doc_set},
            {"mul", lua_toml_doc_mul},
            {"add", lua_toml_doc_add},
            {"size", lua_toml_doc_size},
            {nullptr, nullptr},
        };
        luaL_newlib(L, toml_doc_methods);
        lua_setfield(L, -2, "__index");
    }
    lua_pop(L, 1);

    // Register metatable for lazy `ctx.text` / `ctx.size` on `dt.on_resource`.
    if (luaL_newmetatable(L, kResourceCtxMetatable)) {
        lua_pushcfunction(L, &lua_resource_ctx_index);
        lua_setfield(L, -2, "__index");
    }
    lua_pop(L, 1);

    // Register metatable for retained dynamic UI images (`dt.ui.create_image`).
    if (luaL_newmetatable(L, kUiImageMetatable)) {
        static const luaL_Reg ui_image_methods[] = {
            {"size", lua_ui_image_size},
            {"clear", lua_ui_image_clear},
            {"set_pixel", lua_ui_image_set_pixel},
            {"fill_rect", lua_ui_image_fill_rect},
            {"draw_line", lua_ui_image_draw_line},
            {"draw_circle", lua_ui_image_draw_circle},
            {"blit_heightmap", lua_ui_image_blit_heightmap},
            {"destroy", lua_ui_image_destroy},
            {nullptr, nullptr},
        };
        luaL_newlib(L, ui_image_methods);
        lua_setfield(L, -2, "__index");
    }
    lua_pop(L, 1);

    g_host.L = L;
    return true;
}

bool read_verified_script_file(const ActiveScript& script, std::string& content_out, std::string& error_out) {
    const std::wstring* base_root = nullptr;
    const std::wstring* final_root = nullptr;
    std::wstring relative;
    if (!resolve_dynamic_source_root(script.source_path, base_root, final_root, relative)) {
        error_out = "mods root unavailable";
        return false;
    }
    std::replace(relative.begin(), relative.end(), L'/', L'\\');
    const std::wstring candidate = *base_root + L"\\" + relative;
    HANDLE file = CreateFileW(candidate.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error_out = "script file not found";
        return false;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    const bool regular = GetFileInformationByHandle(file, &info) &&
        !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
        !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
    const std::wstring final_path = final_path_for_handle(file);
    if (!regular || final_path.empty() || final_path.size() <= final_root->size() ||
        CompareStringOrdinal(final_path.data(), static_cast<int>(final_root->size()),
            final_root->data(), static_cast<int>(final_root->size()), TRUE) != CSTR_EQUAL) {
        CloseHandle(file);
        error_out = "script file rejected by path containment check";
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 ||
        static_cast<unsigned long long>(size.QuadPart) > kMaxScriptFileBytes) {
        CloseHandle(file);
        error_out = "script file exceeds 1 MiB limit";
        return false;
    }
    std::vector<char> bytes(static_cast<size_t>(size.QuadPart));
    size_t total = 0;
    while (total < bytes.size()) {
        DWORD read = 0;
        const DWORD want = static_cast<DWORD>(std::min<size_t>(bytes.size() - total, 64 * 1024));
        if (!ReadFile(file, bytes.data() + total, want, &read, nullptr) || read == 0) {
            CloseHandle(file);
            error_out = "failed reading script file";
            return false;
        }
        total += read;
    }
    CloseHandle(file);
    std::string actual_hash;
    if (!sha256_bytes(bytes, actual_hash) || actual_hash != script.sha256) {
        error_out = "script hash changed after activation";
        return false;
    }
    content_out.assign(bytes.begin(), bytes.end());
    return true;
}

bool load_source_locked(const std::wstring& mod_id, const std::wstring& mod_name,
                        const std::wstring& script_label, const std::string& source_code,
                        std::string& error_out) {
    if (!ensure_lua_vm_locked()) {
        error_out = "failed to initialize Lua 5.4 VM";
        ++g_host.failed_scripts;
        record_script_error_locked(error_out);
        return false;
    }
    lua_State* L = g_host.L;
    set_current_mod_table_locked(L, mod_id, mod_name);

    std::string chunk_name = "@";
    std::string label_utf8;
    if (wide_to_utf8(script_label, label_utf8) && !label_utf8.empty()) {
        chunk_name += label_utf8;
    } else {
        chunk_name += "script.lua";
    }

    // Strip UTF-8 BOM if present.
    const char* code_ptr = source_code.data();
    size_t code_len = source_code.size();
    if (code_len >= 3 && static_cast<unsigned char>(code_ptr[0]) == 0xEF &&
        static_cast<unsigned char>(code_ptr[1]) == 0xBB &&
        static_cast<unsigned char>(code_ptr[2]) == 0xBF) {
        code_ptr += 3;
        code_len -= 3;
    }

    // Text-only chunk loading ("t") prevents binary bytecode injection.
    if (luaL_loadbufferx(L, code_ptr, code_len, chunk_name.c_str(), "t") != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        error_out = err ? err : "Lua syntax error";
        lua_pop(L, 1);
        ++g_host.failed_scripts;
        record_script_error_locked(chunk_name + ": " + error_out);
        std::string mod_utf8;
        wide_to_utf8(mod_id, mod_utf8);
        emit_lua_log("ERROR", mod_utf8, "Load error (" + chunk_name + "): " + error_out);
        return false;
    }

    lua_sethook(L, &instruction_limit_hook, LUA_MASKCOUNT, kMaxLuaInstructionsPerCall);
    const size_t paint_count_before = paint_shop_count();
    g_host.loading_script = true;
    const int status = lua_pcall(L, 0, 0, 0);
    g_host.loading_script = false;
    lua_sethook(L, nullptr, 0, 0);
    if (status != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        error_out = err ? err : "Lua runtime error";
        lua_pop(L, 1);
        ++g_host.failed_scripts;
        record_script_error_locked(chunk_name + ": " + error_out);
        paint_shop_truncate(paint_count_before);
        std::string mod_utf8;
        wide_to_utf8(mod_id, mod_utf8);
        emit_lua_log("ERROR", mod_utf8, "Init error (" + chunk_name + "): " + error_out);
        return false;
    }
    ++g_host.loaded_scripts;
    return true;
}

} // namespace

void script_host_shutdown() {
    std::lock_guard<std::mutex> guard(g_script_mutex);
    if (g_host.L) {
        lua_close(g_host.L);
        g_host.L = nullptr;
    }
    g_host = ScriptHostState{};
    paint_shop_truncate(0);
    update_active_counts_locked();
    g_panel_count.store(0, std::memory_order_release);
    g_panel_hotkey_count.store(0, std::memory_order_release);
    g_toast_count.store(0, std::memory_order_release);
    g_ui_visible_atomic.store(true, std::memory_order_release);
    g_last_frame_in_menu.store(false, std::memory_order_release);
    world_hud_restore_all_game_features();
    world_hud_clear_vehicle_tuning();
    world_hud_clear_vehicle_commands();
    world_hud_clear_player_fly();
    world_hud_restore_all_weather();
    world_hud_restore_all_env();
    mod_storage_shutdown();
}

bool script_host_load_source(const std::wstring& mod_id, const std::wstring& mod_name,
                             const std::wstring& script_label, const std::string& source_code,
                             std::string& error_out) {
    std::lock_guard<std::mutex> guard(g_script_mutex);
    return load_source_locked(mod_id, mod_name, script_label, source_code, error_out);
}

bool script_host_initialize_from_session() {
    script_host_shutdown();
    std::vector<ActiveScript> scripts_copy;
    {
        std::lock_guard<std::mutex> guard(g_state_mutex);
        scripts_copy = g_scripts;
    }
    if (scripts_copy.empty()) return true;

    // Sort descending by priority_rank so lowest-priority mod loads first
    // and highest-priority (#1, rank 0) runs last and has final say on patches.
    std::stable_sort(scripts_copy.begin(), scripts_copy.end(),
                     [](const ActiveScript& a, const ActiveScript& b) {
                         return a.priority_rank > b.priority_rank;
                     });

    std::lock_guard<std::mutex> guard(g_script_mutex);
    bool all_ok = true;
    for (const ActiveScript& script : scripts_copy) {
        std::string content;
        std::string error;
        if (!read_verified_script_file(script, content, error)) {
            ++g_host.failed_scripts;
            std::string label;
            wide_to_utf8(script.source_path, label);
            record_script_error_locked(label + ": " + error);
            std::string mod_utf8;
            wide_to_utf8(script.mod_id, mod_utf8);
            emit_lua_log("ERROR", mod_utf8, "Script verification failed (" + label + "): " + error);
            all_ok = false;
            continue;
        }
        if (!load_source_locked(script.mod_id, script.mod_name, script.source_path, content, error)) {
            all_ok = false;
        }
    }
    emit_lua_log(
        "INFO", "lua",
        "Lua 5.4 host ready (loaded=" + std::to_string(g_host.loaded_scripts) +
        ", failed=" + std::to_string(g_host.failed_scripts) +
        ", hooks=" + std::to_string(g_host.hooks.size()) +
        ", frame_hooks=" + std::to_string(g_host.frame_hooks.size()) +
        ", tick_hooks=" + std::to_string(g_host.tick_hooks.size()) +
        ", panels=" + std::to_string(g_host.ui_panels.size()) + ")");
    return all_ok;
}

bool script_host_has_matching_hooks(const std::wstring& resource_path) {
    std::lock_guard<std::mutex> guard(g_script_mutex);
    if (!g_host.L || g_host.hooks.empty()) return false;
    std::string path_utf8;
    if (!wide_to_utf8(resource_path, path_utf8) || path_utf8.empty()) return false;
    std::replace(path_utf8.begin(), path_utf8.end(), '\\', '/');
    const std::string lower_path = ascii_lower(std::move(path_utf8));
    for (const RegisteredResourceHook& hook : g_host.hooks) {
        if (wildcard_match_lower(hook.pattern_lower.c_str(), lower_path.c_str())) {
            return true;
        }
    }
    return false;
}

ScriptTransformResult apply_resource_scripts(const std::wstring& resource_path,
                                             std::vector<char>& bytes) {
    ScriptTransformResult result;
    std::lock_guard<std::mutex> guard(g_script_mutex);
    if (!g_host.L || g_host.hooks.empty()) return result;

    std::string path_utf8;
    if (!wide_to_utf8(resource_path, path_utf8) || path_utf8.empty()) return result;
    std::replace(path_utf8.begin(), path_utf8.end(), '\\', '/');
    const std::string lower_path = ascii_lower(path_utf8);

    lua_State* L = g_host.L;
    for (const RegisteredResourceHook& hook : g_host.hooks) {
        if (!wildcard_match_lower(hook.pattern_lower.c_str(), lower_path.c_str())) {
            continue;
        }
        ++result.hooks_matched;
        set_current_mod_table_locked(L, hook.mod_id, hook.mod_name);

        std::string mod_id_utf8;
        std::string mod_name_utf8;
        wide_to_utf8(hook.mod_id, mod_id_utf8);
        wide_to_utf8(hook.mod_name, mod_name_utf8);

        ActiveNativeTomlDoc native_doc{};
        native_doc.bytes = &bytes;
        native_doc.alive = true;

        int doc_ud_ref = LUA_NOREF;
        auto push_toml_doc = [L, &native_doc, &doc_ud_ref]() {
            auto* ud = static_cast<TomlDocUserdata*>(lua_newuserdatauv(L, sizeof(TomlDocUserdata), 0));
            ud->doc = &native_doc;
            luaL_setmetatable(L, kTomlDocMetatable);
            if (doc_ud_ref == LUA_NOREF) {
                lua_pushvalue(L, -1);
                doc_ud_ref = luaL_ref(L, LUA_REGISTRYINDEX);
            }
        };

        lua_rawgeti(L, LUA_REGISTRYINDEX, hook.callback_ref);
        int nargs = 1;
        if (hook.native_toml) {
            push_toml_doc();
            lua_pushlstring(L, path_utf8.data(), path_utf8.size());
            nargs = 2;
        } else {
            lua_createtable(L, 0, 4);
            lua_pushlstring(L, path_utf8.data(), path_utf8.size());
            lua_setfield(L, -2, "path");
            lua_pushlstring(L, mod_id_utf8.data(), mod_id_utf8.size());
            lua_setfield(L, -2, "mod_id");
            lua_pushlstring(L, mod_name_utf8.data(), mod_name_utf8.size());
            lua_setfield(L, -2, "mod_name");
            push_toml_doc();
            lua_setfield(L, -2, "toml");
            luaL_setmetatable(L, kResourceCtxMetatable);
            nargs = 1;
        }

        lua_sethook(L, &instruction_limit_hook, LUA_MASKCOUNT, kMaxLuaInstructionsPerCall);
        const int status = lua_pcall(L, nargs, 1, 0);
        lua_sethook(L, nullptr, 0, 0);

        // Invalidate handle immediately and clear ud->doc so scripts cannot retain dangling pointers past the callback.
        native_doc.alive = false;
        if (doc_ud_ref != LUA_NOREF) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, doc_ud_ref);
            if (auto* ud = static_cast<TomlDocUserdata*>(luaL_testudata(L, -1, kTomlDocMetatable))) {
                ud->doc = nullptr;
            }
            lua_pop(L, 1);
            luaL_unref(L, LUA_REGISTRYINDEX, doc_ud_ref);
            doc_ud_ref = LUA_NOREF;
        }

        if (status != LUA_OK) {
            const char* err = (status == LUA_ERRMEM) ? nullptr : lua_tostring(L, -1);
            std::string err_text = err ? err : (status == LUA_ERRMEM ? "not enough memory" : "Lua callback error");
            lua_pop(L, 1);

            const bool is_oom = (status == LUA_ERRMEM) ||
                                (err_text.find("not enough memory") != std::string::npos);
            if (is_oom) {
                // Reclaim temporary large buffers immediately so subsequent hooks stay healthy.
                lua_gc(L, LUA_GCCOLLECT, 0);
                const size_t cap_mib = kMaxLuaMemoryBytes / (1024 * 1024);
                err_text += " (resource '" + path_utf8 + "' is " + std::to_string(bytes.size()) +
                            " bytes vs " + std::to_string(cap_mib) +
                            " MiB Lua VM cap; use dt.on_toml(pattern, function(doc) doc:set(...) end) "
                            "or ctx.toml:set(...) to patch large TOML files without copying them into Lua memory)";
            }

            const std::string full_err = mod_name_utf8 + " (" + path_utf8 + "): " + err_text;
            record_script_error_locked(full_err);
            emit_lua_log("ERROR", mod_id_utf8, "Resource callback failed (" + path_utf8 + "): " + err_text);
            if (result.error.empty()) result.error = full_err;
            continue;
        }

        bool hook_changed = false;
        if (!hook.native_toml && lua_isstring(L, -1)) {
            size_t out_len = 0;
            const char* out_ptr = lua_tolstring(L, -1, &out_len);
            if (out_len > kMaxScriptOutputBytes) {
                const std::string full_err = mod_name_utf8 + " (" + path_utf8 + "): output exceeds 16 MiB";
                record_script_error_locked(full_err);
                emit_lua_log("ERROR", mod_id_utf8, "Resource callback rejected (" + path_utf8 + "): output exceeds 16 MiB");
                if (result.error.empty()) result.error = full_err;
            } else if (out_len != bytes.size() ||
                       (out_len > 0 && std::memcmp(out_ptr, bytes.data(), out_len) != 0)) {
                bytes.assign(out_ptr, out_ptr + out_len);
                hook_changed = true;
            }
        } else {
            std::string flush_err;
            if (!native_doc.flush(flush_err)) {
                const std::string full_err = mod_name_utf8 + " (" + path_utf8 + "): " + flush_err;
                record_script_error_locked(full_err);
                emit_lua_log("ERROR", mod_id_utf8, "Resource callback rejected (" + path_utf8 + "): " + flush_err);
                if (result.error.empty()) result.error = full_err;
            } else if (native_doc.modified) {
                hook_changed = true;
            }
        }
        lua_pop(L, 1);

        if (native_doc.text_materialized && bytes.size() >= 512 * 1024) {
            // Release materialized large strings promptly before the next hook runs.
            lua_gc(L, LUA_GCCOLLECT, 0);
        }

        if (hook_changed) {
            result.modified = true;
            ++result.hooks_modified;
            ++g_host.patches_applied;
            result.last_mod_id = hook.mod_id;
            result.last_mod_name = hook.mod_name;
        }
    }
    return result;
}

namespace {

struct DispatchDepthGuard {
    DispatchDepthGuard() { ++g_host.dispatch_depth; }
    ~DispatchDepthGuard() {
        if (g_host.dispatch_depth > 0) --g_host.dispatch_depth;
        compact_removed_locked();
    }
};

const char* lifecycle_event_name(LifecycleEventType ev) {
    switch (ev) {
    case LifecycleEventType::MenuEnter:    return "menu_enter";
    case LifecycleEventType::GameEnter:    return "game_enter";
    case LifecycleEventType::LoadingEnter: return "loading_enter";
    case LifecycleEventType::LoadingExit:  return "loading_exit";
    case LifecycleEventType::PauseEnter:   return "pause_enter";
    case LifecycleEventType::PauseExit:    return "pause_exit";
    case LifecycleEventType::StateChange:  return "state_change";
    case LifecycleEventType::FocusLost:    return "focus_lost";
    case LifecycleEventType::FocusGained:  return "focus_gained";
    case LifecycleEventType::MapLoaded:    return "map_loaded";
    case LifecycleEventType::MapUnloading: return "map_unloading";
    case LifecycleEventType::MapUnloaded:  return "map_unloaded";
    }
    return "event";
}

void dispatch_lifecycle_event_locked(lua_State* L, LifecycleEventType ev,
                                     const char* arg1 = nullptr, const char* arg2 = nullptr) {
    if (!L || g_host.event_hooks.empty()) return;
    DispatchDepthGuard depth_guard;
    const size_t initial_count = g_host.event_hooks.size();
    for (size_t i = 0; i < initial_count; ++i) {
        if (g_host.event_hooks[i].removed || g_host.event_hooks[i].disabled ||
            g_host.event_hooks[i].event != ev || g_host.event_hooks[i].callback_ref == LUA_NOREF) {
            continue;
        }
        set_current_mod_utf8_locked(L, g_host.event_hooks[i].mod_id, g_host.event_hooks[i].mod_name,
                                    g_host.event_hooks[i].mod_id_utf8, g_host.event_hooks[i].mod_name_utf8);
        lua_rawgeti(L, LUA_REGISTRYINDEX, g_host.event_hooks[i].callback_ref);
        int nargs = 0;
        if (arg1) { lua_pushstring(L, arg1); ++nargs; }
        if (arg2) { lua_pushstring(L, arg2); ++nargs; }
        lua_sethook(L, &instruction_limit_hook, LUA_MASKCOUNT, kMaxLuaInstructionsPerFrame);
        const int status = lua_pcall(L, nargs, 0, 0);
        lua_sethook(L, nullptr, 0, 0);

        if (status != LUA_OK) {
            const char* err = lua_tostring(L, -1);
            std::string err_text = err ? err : "Lua event error";
            lua_pop(L, 1);
            RegisteredEventHook& hook = g_host.event_hooks[i];
            ++hook.consecutive_errors;
            const std::string ev_name = lifecycle_event_name(ev);
            const std::string full_err = hook.mod_name_utf8 + " (on " + ev_name + "): " + err_text;
            record_script_error_locked(full_err);
            emit_lua_log("ERROR", hook.mod_id_utf8, "Event '" + ev_name + "' callback failed: " + err_text);
            if (hook.consecutive_errors >= kMaxConsecutiveCallbackErrors) {
                hook.disabled = true;
                emit_lua_log("ERROR", hook.mod_id_utf8,
                             "Disabled '" + ev_name + "' listener after " +
                             std::to_string(hook.consecutive_errors) + " consecutive errors");
            }
        } else {
            g_host.event_hooks[i].consecutive_errors = 0;
        }
    }
}

void dispatch_timers_locked(lua_State* L, double step_dt, bool sim_time) {
    if (!L || g_host.timers.empty() || step_dt <= 0.0) return;
    DispatchDepthGuard depth_guard;
    const size_t initial_count = g_host.timers.size();
    for (size_t i = 0; i < initial_count; ++i) {
        if (g_host.timers[i].removed || g_host.timers[i].disabled ||
            g_host.timers[i].sim_time != sim_time || g_host.timers[i].callback_ref == LUA_NOREF) {
            continue;
        }
        g_host.timers[i].remaining_sec -= step_dt;
        if (g_host.timers[i].remaining_sec > 0.0) continue;

        const bool repeating = g_host.timers[i].repeating;
        int ref = g_host.timers[i].callback_ref;
        const std::wstring mod_id = g_host.timers[i].mod_id;
        const std::wstring mod_name = g_host.timers[i].mod_name;
        const std::string id_utf8 = g_host.timers[i].mod_id_utf8;
        const std::string name_utf8 = g_host.timers[i].mod_name_utf8;

        if (repeating) {
            // Advance once (avoid burst spiral after long hitches/Alt+Tab).
            g_host.timers[i].remaining_sec = g_host.timers[i].interval_sec;
        } else {
            // One-shot timer: detach before calling so mod can safely inspect/re-register.
            g_host.timers[i].removed = true;
            g_host.timers[i].callback_ref = LUA_NOREF;
            decrement_mod_counter(g_host.timers_per_mod, mod_id);
            g_host.needs_compaction = true;
        }

        set_current_mod_utf8_locked(L, mod_id, mod_name, id_utf8, name_utf8);
        lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
        if (!repeating) {
            luaL_unref(L, LUA_REGISTRYINDEX, ref);
        }
        lua_sethook(L, &instruction_limit_hook, LUA_MASKCOUNT, kMaxLuaInstructionsPerFrame);
        const int status = lua_pcall(L, 0, 0, 0);
        lua_sethook(L, nullptr, 0, 0);

        if (status != LUA_OK) {
            const char* err = lua_tostring(L, -1);
            std::string err_text = err ? err : "Lua timer error";
            lua_pop(L, 1);
            const std::string full_err = name_utf8 + " (timer): " + err_text;
            record_script_error_locked(full_err);
            emit_lua_log("ERROR", id_utf8, "Timer callback failed: " + err_text);
            if (repeating) {
                RegisteredTimer& t = g_host.timers[i];
                ++t.consecutive_errors;
                if (t.consecutive_errors >= kMaxConsecutiveCallbackErrors) {
                    t.disabled = true;
                    emit_lua_log("ERROR", id_utf8,
                                 "Disabled repeating timer after " +
                                 std::to_string(t.consecutive_errors) + " consecutive errors");
                }
            }
        } else if (repeating) {
            g_host.timers[i].consecutive_errors = 0;
        }
    }
}

void transition_game_state_locked(lua_State* L, GameState next_state) {
    const GameState prev = g_host.game_state;
    if (prev == next_state) return;
    g_host.game_state = next_state;
    const char* prev_name = (prev == GameState::Unknown) ? "none" : game_state_name(prev);
    const char* next_name = game_state_name(next_state);

    if (prev == GameState::Loading) {
        dispatch_lifecycle_event_locked(L, LifecycleEventType::LoadingExit);
    } else if (prev == GameState::Pause) {
        dispatch_lifecycle_event_locked(L, LifecycleEventType::PauseExit);
    }

    if (next_state == GameState::Loading) {
        dispatch_lifecycle_event_locked(L, LifecycleEventType::LoadingEnter);
    } else if (next_state == GameState::Menu) {
        dispatch_lifecycle_event_locked(L, LifecycleEventType::MenuEnter);
    } else if (next_state == GameState::Gameplay) {
        if (prev != GameState::Pause) {
            if (g_cursor_hook_active.load(std::memory_order_acquire) &&
                any_auto_cursor_panel_open_locked()) {
                g_ui_cursor_mode.store(true, std::memory_order_release);
            }
            dispatch_lifecycle_event_locked(L, LifecycleEventType::GameEnter);
        }
    } else if (next_state == GameState::Pause) {
        dispatch_lifecycle_event_locked(L, LifecycleEventType::PauseEnter);
    }
    dispatch_lifecycle_event_locked(L, LifecycleEventType::StateChange, next_name, prev_name);
}

void update_game_state_and_focus_locked(lua_State* L, const FrameContext& frame, double frame_dt) {
    if (!g_host.focus_initialized) {
        g_host.focus_initialized = true;
        g_host.last_focused = frame.focused;
    } else if (frame.focused != g_host.last_focused) {
        g_host.last_focused = frame.focused;
        dispatch_lifecycle_event_locked(L, frame.focused
            ? LifecycleEventType::FocusGained
            : LifecycleEventType::FocusLost);
    }

    GameState next_state = g_host.game_state;
    if (frame.in_menu) {
        g_host.ever_ticked_in_gameplay = false;
        g_host.time_since_last_tick_sec = 0.0;
        g_host.frames_without_tick = 0;
        next_state = GameState::Menu;
    } else if (g_tick_hook_active.load(std::memory_order_acquire)) {
        if (!g_host.ever_ticked_in_gameplay) {
            // Left Main Menu (or initial boot) and no simulation tick has run yet -> Loading screen.
            next_state = GameState::Loading;
        } else {
            g_host.time_since_last_tick_sec += frame_dt;
            ++g_host.frames_without_tick;
            if (g_host.time_since_last_tick_sec >= kPauseDetectSeconds &&
                g_host.frames_without_tick >= kPauseDetectFrames) {
                next_state = GameState::Pause;
            } else {
                next_state = GameState::Gameplay;
            }
        }
    } else {
        next_state = GameState::Gameplay;
    }
    if (g_input_api_active.load(std::memory_order_acquire) &&
        (!frame.focused || next_state == GameState::Pause)) {
        script_host_clear_input_state(true);
    }
    transition_game_state_locked(L, next_state);
}

void dispatch_script_hotkey_locked(lua_State* L, size_t idx) {
    if (!L || idx >= g_host.script_hotkeys.size()) return;
    if (g_host.script_hotkeys[idx].removed || g_host.script_hotkeys[idx].disabled ||
        g_host.script_hotkeys[idx].callback_ref == LUA_NOREF) {
        return;
    }
    DispatchDepthGuard depth_guard;
    set_current_mod_utf8_locked(L, g_host.script_hotkeys[idx].mod_id, g_host.script_hotkeys[idx].mod_name,
                                g_host.script_hotkeys[idx].mod_id_utf8, g_host.script_hotkeys[idx].mod_name_utf8);
    lua_rawgeti(L, LUA_REGISTRYINDEX, g_host.script_hotkeys[idx].callback_ref);
    lua_sethook(L, &instruction_limit_hook, LUA_MASKCOUNT, kMaxLuaInstructionsPerFrame);
    const int status = lua_pcall(L, 0, 0, 0);
    lua_sethook(L, nullptr, 0, 0);
    if (status != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        std::string err_text = err ? err : "Lua hotkey error";
        lua_pop(L, 1);
        RegisteredScriptHotkey& hk = g_host.script_hotkeys[idx];
        ++hk.consecutive_errors;
        const std::string full_err = hk.mod_name_utf8 + " (hotkey " + hk.hotkey.label + "): " + err_text;
        record_script_error_locked(full_err);
        emit_lua_log("ERROR", hk.mod_id_utf8, "Hotkey '" + hk.hotkey.label + "' callback failed: " + err_text);
        if (hk.consecutive_errors >= kMaxConsecutiveCallbackErrors) {
            hk.disabled = true;
            update_active_counts_locked();
            emit_lua_log("ERROR", hk.mod_id_utf8,
                         "Disabled hotkey '" + hk.hotkey.label + "' after " +
                         std::to_string(hk.consecutive_errors) + " consecutive errors");
        }
    } else {
        g_host.script_hotkeys[idx].consecutive_errors = 0;
    }
}

} // namespace

void script_host_dispatch_frame(const FrameContext& frame) {
    g_last_frame_in_menu.store(frame.in_menu, std::memory_order_release);
    std::lock_guard<std::mutex> guard(g_script_mutex);
    if (!g_host.L) return;
    lua_State* L = g_host.L;

    const double frame_dt = (std::isfinite(frame.dt) && frame.dt > 0.0f)
        ? std::clamp(static_cast<double>(frame.dt), 0.00005, 1.0)
        : (1.0 / 60.0);
    g_host.session_time_sec += frame_dt;
    if (std::isfinite(frame.width) && frame.width > 0.0f) g_host.last_viewport_w = frame.width;
    if (std::isfinite(frame.height) && frame.height > 0.0f) g_host.last_viewport_h = frame.height;

    // Advance and expire active toast notifications.
    if (!g_host.toasts.empty()) {
        for (UiToastEntry& toast : g_host.toasts) {
            toast.remaining_sec -= static_cast<float>(frame_dt);
        }
        while (!g_host.toasts.empty() && g_host.toasts.front().remaining_sec <= 0.0f) {
            g_host.toasts.pop_front();
        }
        g_host.toasts.erase(
            std::remove_if(g_host.toasts.begin(), g_host.toasts.end(),
                           [](const UiToastEntry& t) { return t.remaining_sec <= 0.0f; }),
            g_host.toasts.end());
        g_toast_count.store(static_cast<unsigned int>(g_host.toasts.size()), std::memory_order_release);
    }

    mod_storage_flush_dirty(frame_dt, false);

    update_game_state_and_focus_locked(L, frame, frame_dt);
    dispatch_timers_locked(L, frame_dt, false);

    if (g_host.frame_hooks.empty() || g_host.frame_table_ref == LUA_NOREF) return;

    // Update the single cached frame table in-place (zero Lua table allocations per frame).
    lua_rawgeti(L, LUA_REGISTRYINDEX, g_host.frame_table_ref);
    lua_pushnumber(L, static_cast<double>(frame.dt));
    lua_setfield(L, -2, "dt");
    lua_pushinteger(L, static_cast<lua_Integer>(frame.frame));
    lua_setfield(L, -2, "frame");
    lua_pushnumber(L, static_cast<double>(frame.width));
    lua_setfield(L, -2, "width");
    lua_pushnumber(L, static_cast<double>(frame.height));
    lua_setfield(L, -2, "height");
    lua_pushboolean(L, frame.in_menu ? 1 : 0);
    lua_setfield(L, -2, "in_menu");
    lua_pushboolean(L, frame.focused ? 1 : 0);
    lua_setfield(L, -2, "focused");
    lua_pushstring(L, game_state_name(g_host.game_state));
    lua_setfield(L, -2, "state");
    const int frame_tbl_idx = lua_gettop(L);

    {
        DispatchDepthGuard depth_guard;
        const size_t initial_count = g_host.frame_hooks.size();
        for (size_t i = 0; i < initial_count; ++i) {
            if (g_host.frame_hooks[i].removed || g_host.frame_hooks[i].disabled ||
                g_host.frame_hooks[i].callback_ref == LUA_NOREF) {
                continue;
            }
            set_current_mod_utf8_locked(L, g_host.frame_hooks[i].mod_id, g_host.frame_hooks[i].mod_name,
                                        g_host.frame_hooks[i].mod_id_utf8, g_host.frame_hooks[i].mod_name_utf8);

            lua_rawgeti(L, LUA_REGISTRYINDEX, g_host.frame_hooks[i].callback_ref);
            lua_pushvalue(L, frame_tbl_idx);

            lua_sethook(L, &instruction_limit_hook, LUA_MASKCOUNT, kMaxLuaInstructionsPerFrame);
            const int status = lua_pcall(L, 1, 0, 0);
            lua_sethook(L, nullptr, 0, 0);

            if (status != LUA_OK) {
                const char* err = lua_tostring(L, -1);
                std::string err_text = err ? err : "Lua on_frame error";
                lua_pop(L, 1);
                RegisteredFrameHook& hook = g_host.frame_hooks[i];
                ++hook.consecutive_errors;
                const std::string full_err = hook.mod_name_utf8 + " (on_frame): " + err_text;
                record_script_error_locked(full_err);
                emit_lua_log("ERROR", hook.mod_id_utf8, "on_frame callback failed: " + err_text);
                if (hook.consecutive_errors >= kMaxConsecutiveCallbackErrors) {
                    hook.disabled = true;
                    update_active_counts_locked();
                    emit_lua_log("ERROR", hook.mod_id_utf8,
                                 "Disabled on_frame callback after " +
                                 std::to_string(hook.consecutive_errors) + " consecutive errors");
                }
            } else {
                g_host.frame_hooks[i].consecutive_errors = 0;
            }
        }
    }
    lua_pop(L, 1);  // pop cached frame table
}

void script_host_dispatch_map_event(MapLifecycleEvent ev, const MapCurrentSnapshot& map_info) {
    std::lock_guard<std::mutex> guard(g_script_mutex);
    if (!g_host.L || g_host.event_hooks.empty()) return;
    lua_State* L = g_host.L;

    LifecycleEventType target = LifecycleEventType::MapLoaded;
    switch (ev) {
    case MapLifecycleEvent::Loaded:    target = LifecycleEventType::MapLoaded;    break;
    case MapLifecycleEvent::Unloading: target = LifecycleEventType::MapUnloading; break;
    case MapLifecycleEvent::Unloaded:  target = LifecycleEventType::MapUnloaded;  break;
    }

    DispatchDepthGuard depth_guard;
    const size_t initial_count = g_host.event_hooks.size();
    for (size_t i = 0; i < initial_count; ++i) {
        if (g_host.event_hooks[i].removed || g_host.event_hooks[i].disabled ||
            g_host.event_hooks[i].event != target || g_host.event_hooks[i].callback_ref == LUA_NOREF) {
            continue;
        }
        set_current_mod_utf8_locked(L, g_host.event_hooks[i].mod_id, g_host.event_hooks[i].mod_name,
                                    g_host.event_hooks[i].mod_id_utf8, g_host.event_hooks[i].mod_name_utf8);
        lua_rawgeti(L, LUA_REGISTRYINDEX, g_host.event_hooks[i].callback_ref);
        push_map_current_table(L, map_info);
        lua_sethook(L, &instruction_limit_hook, LUA_MASKCOUNT, kMaxLuaInstructionsPerFrame);
        const int status = lua_pcall(L, 1, 0, 0);
        lua_sethook(L, nullptr, 0, 0);

        if (status != LUA_OK) {
            const char* err = lua_tostring(L, -1);
            std::string err_text = err ? err : "Lua map event error";
            lua_pop(L, 1);
            RegisteredEventHook& hook = g_host.event_hooks[i];
            ++hook.consecutive_errors;
            const std::string ev_name = lifecycle_event_name(target);
            const std::string full_err = hook.mod_name_utf8 + " (on " + ev_name + "): " + err_text;
            record_script_error_locked(full_err);
            emit_lua_log("ERROR", hook.mod_id_utf8, "Event '" + ev_name + "' callback failed: " + err_text);
            if (hook.consecutive_errors >= kMaxConsecutiveCallbackErrors) {
                hook.disabled = true;
                emit_lua_log("ERROR", hook.mod_id_utf8,
                             "Disabled '" + ev_name + "' listener after " +
                             std::to_string(hook.consecutive_errors) + " consecutive errors");
            }
        } else {
            g_host.event_hooks[i].consecutive_errors = 0;
        }
    }
}

void script_host_dispatch_tick(float dt_seconds, unsigned long long tick_number) {
    // Snapshot and clear latched tick edges even when no tick hooks are registered so latches stay fresh.
    {
        std::lock_guard<std::mutex> guard(g_input_mutex);
        if (!g_input_state.tick_latched_press.empty()) {
            g_input_state.tick_just_pressed = g_input_state.tick_latched_press;
            std::fill(g_input_state.tick_latched_press.begin(),
                      g_input_state.tick_latched_press.end(), 0);
        }
    }

    std::lock_guard<std::mutex> guard(g_script_mutex);
    if (!g_host.L) return;
    lua_State* L = g_host.L;

    struct TickDispatchGuard {
        TickDispatchGuard() { tl_in_tick_dispatch = true; }
        ~TickDispatchGuard() { tl_in_tick_dispatch = false; }
    } tick_guard;

    const double dt_arg = (std::isfinite(dt_seconds) && dt_seconds > 0.0f)
        ? static_cast<double>(dt_seconds)
        : (1.0 / 60.0);

    g_host.sim_time_sec += dt_arg;
    g_host.ever_ticked_in_gameplay = true;
    g_host.time_since_last_tick_sec = 0.0;
    g_host.frames_without_tick = 0;

    if (g_host.game_state == GameState::Pause || g_host.game_state == GameState::Loading ||
        g_host.game_state == GameState::Unknown) {
        transition_game_state_locked(L, GameState::Gameplay);
    }

    dispatch_timers_locked(L, dt_arg, true);

    if (g_host.tick_hooks.empty()) return;

    DispatchDepthGuard depth_guard;
    const size_t initial_count = g_host.tick_hooks.size();
    for (size_t i = 0; i < initial_count; ++i) {
        if (g_host.tick_hooks[i].removed || g_host.tick_hooks[i].disabled ||
            g_host.tick_hooks[i].callback_ref == LUA_NOREF) {
            continue;
        }
        set_current_mod_utf8_locked(L, g_host.tick_hooks[i].mod_id, g_host.tick_hooks[i].mod_name,
                                    g_host.tick_hooks[i].mod_id_utf8, g_host.tick_hooks[i].mod_name_utf8);

        lua_rawgeti(L, LUA_REGISTRYINDEX, g_host.tick_hooks[i].callback_ref);
        lua_pushnumber(L, dt_arg);
        lua_pushinteger(L, static_cast<lua_Integer>(tick_number));

        lua_sethook(L, &instruction_limit_hook, LUA_MASKCOUNT, kMaxLuaInstructionsPerTick);
        const int status = lua_pcall(L, 2, 0, 0);
        lua_sethook(L, nullptr, 0, 0);

        if (status != LUA_OK) {
            const char* err = lua_tostring(L, -1);
            std::string err_text = err ? err : "Lua on_tick error";
            lua_pop(L, 1);
            RegisteredTickHook& hook = g_host.tick_hooks[i];
            ++hook.consecutive_errors;
            const std::string full_err = hook.mod_name_utf8 + " (on_tick): " + err_text;
            record_script_error_locked(full_err);
            emit_lua_log("ERROR", hook.mod_id_utf8, "on_tick callback failed: " + err_text);
            if (hook.consecutive_errors >= kMaxConsecutiveCallbackErrors) {
                hook.disabled = true;
                update_active_counts_locked();
                emit_lua_log("ERROR", hook.mod_id_utf8,
                             "Disabled on_tick callback after " +
                             std::to_string(hook.consecutive_errors) + " consecutive errors");
            }
        } else {
            g_host.tick_hooks[i].consecutive_errors = 0;
        }
    }
}

void script_host_register_input_actions(const std::vector<std::string>& action_names) {
    std::lock_guard<std::mutex> guard(g_input_mutex);
    g_input_state.name_to_index.clear();
    g_input_state.name_to_index.reserve(action_names.size());
    for (size_t i = 0; i < action_names.size(); ++i) {
        if (!action_names[i].empty()) {
            g_input_state.name_to_index[ascii_lower(action_names[i])] = i;
        }
    }
    const size_t n = action_names.size();
    g_input_state.curr_down.assign(n, 0);
    g_input_state.prev_down.assign(n, 0);
    g_input_state.frame_just_pressed.assign(n, 0);
    g_input_state.tick_latched_press.assign(n, 0);
    g_input_state.tick_just_pressed.assign(n, 0);
    g_input_state.curr_axis.assign(n, 0.0f);
    g_input_state.captured = true;
}

void script_host_update_input_state(const std::vector<uint8_t>& down_flags,
                                    const std::vector<float>& axis_values,
                                    bool captured) {
    std::lock_guard<std::mutex> guard(g_input_mutex);
    const size_t n = g_input_state.curr_down.size();
    const bool was_captured = g_input_state.captured;
    g_input_state.captured = captured;
    if (n == 0) return;

    if (captured) {
        std::fill(g_input_state.curr_down.begin(), g_input_state.curr_down.end(), 0);
        std::fill(g_input_state.prev_down.begin(), g_input_state.prev_down.end(), 0);
        std::fill(g_input_state.frame_just_pressed.begin(), g_input_state.frame_just_pressed.end(), 0);
        std::fill(g_input_state.tick_latched_press.begin(), g_input_state.tick_latched_press.end(), 0);
        std::fill(g_input_state.tick_just_pressed.begin(), g_input_state.tick_just_pressed.end(), 0);
        std::fill(g_input_state.curr_axis.begin(), g_input_state.curr_axis.end(), 0.0f);
        return;
    }

    for (size_t i = 0; i < n; ++i) {
        const uint8_t down = (i < down_flags.size() && down_flags[i] != 0) ? 1u : 0u;
        const uint8_t rising = (!was_captured && down && !g_input_state.prev_down[i]) ? 1u : 0u;
        g_input_state.curr_down[i] = down;
        g_input_state.frame_just_pressed[i] = rising;
        if (rising) {
            g_input_state.tick_latched_press[i] = 1u;
        }
        g_input_state.prev_down[i] = down;
        const float axis = (i < axis_values.size() && std::isfinite(axis_values[i]))
            ? std::clamp(axis_values[i], -1.0f, 1.0f)
            : (down ? 1.0f : 0.0f);
        g_input_state.curr_axis[i] = axis;
    }
}

void script_host_clear_input_state(bool captured) {
    std::lock_guard<std::mutex> guard(g_input_mutex);
    g_input_state.captured = captured;
    std::fill(g_input_state.curr_down.begin(), g_input_state.curr_down.end(), 0);
    std::fill(g_input_state.prev_down.begin(), g_input_state.prev_down.end(), 0);
    std::fill(g_input_state.frame_just_pressed.begin(), g_input_state.frame_just_pressed.end(), 0);
    std::fill(g_input_state.tick_latched_press.begin(), g_input_state.tick_latched_press.end(), 0);
    std::fill(g_input_state.tick_just_pressed.begin(), g_input_state.tick_just_pressed.end(), 0);
    std::fill(g_input_state.curr_axis.begin(), g_input_state.curr_axis.end(), 0.0f);
}

void script_host_poll_panel_hotkeys(bool game_focused, bool in_menu, bool text_input_active) {
    g_last_frame_in_menu.store(in_menu, std::memory_order_release);
    if (g_panel_hotkey_count.load(std::memory_order_acquire) == 0 &&
        g_script_hotkey_count.load(std::memory_order_acquire) == 0) {
        return;
    }

    std::lock_guard<std::mutex> guard(g_script_mutex);
    if (g_host.ui_panels.empty() && g_host.script_hotkeys.empty()) return;

    if (!game_focused || text_input_active) {
        for (RegisteredUiPanel& panel : g_host.ui_panels) {
            panel.hotkey.prev_down = false;
        }
        for (RegisteredScriptHotkey& hk : g_host.script_hotkeys) {
            hk.hotkey.prev_down = false;
        }
        return;
    }

    uint8_t active_mods = 0;
    if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) active_mods |= kHotkeyModCtrl;
    if ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) active_mods |= kHotkeyModAlt;
    if ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) active_mods |= kHotkeyModShift;

    for (RegisteredUiPanel& panel : g_host.ui_panels) {
        if (panel.hotkey.vk == 0) continue;
        const bool key_down = (GetAsyncKeyState(static_cast<int>(panel.hotkey.vk)) & 0x8000) != 0;
        const bool combo_down = key_down && (active_mods == panel.hotkey.modifiers);
        if (combo_down && !panel.hotkey.prev_down) {
            toggle_panel_by_hotkey_locked(panel, in_menu);
        }
        panel.hotkey.prev_down = combo_down;
    }

    if (g_host.L && !g_host.script_hotkeys.empty()) {
        const GameState cur_state = effective_game_state_locked(in_menu);
        DispatchDepthGuard depth_guard;
        const size_t initial_count = g_host.script_hotkeys.size();
        for (size_t i = 0; i < initial_count; ++i) {
            if (g_host.script_hotkeys[i].removed || g_host.script_hotkeys[i].disabled ||
                g_host.script_hotkeys[i].hotkey.vk == 0) {
                continue;
            }
            const bool key_down = (GetAsyncKeyState(static_cast<int>(g_host.script_hotkeys[i].hotkey.vk)) & 0x8000) != 0;
            const bool combo_down = key_down && (active_mods == g_host.script_hotkeys[i].hotkey.modifiers);
            const bool was_down = g_host.script_hotkeys[i].hotkey.prev_down;
            g_host.script_hotkeys[i].hotkey.prev_down = combo_down;
            if (combo_down && !was_down && panel_allowed_in_state(g_host.script_hotkeys[i].when, cur_state)) {
                dispatch_script_hotkey_locked(g_host.L, i);
            }
        }
    }
}

bool script_host_trigger_hotkey_for_test(uint16_t vk, uint8_t modifiers, bool in_menu) {
    g_last_frame_in_menu.store(in_menu, std::memory_order_release);
    std::lock_guard<std::mutex> guard(g_script_mutex);
    const GameState cur_state = effective_game_state_locked(in_menu);
    bool triggered = false;
    for (RegisteredUiPanel& panel : g_host.ui_panels) {
        if (panel.hotkey.vk == vk && panel.hotkey.modifiers == modifiers) {
            if (toggle_panel_by_hotkey_locked(panel, in_menu)) {
                triggered = true;
            }
        }
    }
    if (g_host.L && !g_host.script_hotkeys.empty()) {
        DispatchDepthGuard depth_guard;
        const size_t initial_count = g_host.script_hotkeys.size();
        for (size_t i = 0; i < initial_count; ++i) {
            if (g_host.script_hotkeys[i].removed || g_host.script_hotkeys[i].disabled) continue;
            if (g_host.script_hotkeys[i].hotkey.vk == vk &&
                g_host.script_hotkeys[i].hotkey.modifiers == modifiers &&
                panel_allowed_in_state(g_host.script_hotkeys[i].when, cur_state)) {
                dispatch_script_hotkey_locked(g_host.L, i);
                triggered = true;
            }
        }
    }
    return triggered;
}

void script_host_render_ui_panels(const UiDrawBridge& bridge) {
    if (g_panel_count.load(std::memory_order_acquire) == 0 ||
        !g_ui_visible_atomic.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> guard(g_script_mutex);
    if (!g_host.L || g_host.ui_panels.empty() || g_host.ui_table_ref == LUA_NOREF) return;
    if (!bridge.begin_panel || !bridge.end_panel) return;
    lua_State* L = g_host.L;
    const bool in_menu = g_last_frame_in_menu.load(std::memory_order_acquire);
    const GameState cur_state = effective_game_state_locked(in_menu);

    for (RegisteredUiPanel& panel : g_host.ui_panels) {
        if (panel.disabled || !panel.open || panel.callback_ref == LUA_NOREF) continue;
        if (!panel_allowed_in_state(panel.show_in, cur_state)) continue;
        const bool was_open = panel.open;
        bool open_now = panel.open;
        if (!bridge.begin_panel(bridge.user, panel.key.c_str(), panel.title.c_str(),
                                panel.x, panel.y, panel.width, panel.hud, panel.frameless,
                                static_cast<uint8_t>(panel.anchor), &open_now)) {
            panel.open = open_now;
            on_panel_open_changed_locked(panel, was_open, panel.open, in_menu);
            bridge.end_panel(bridge.user);
            continue;
        }
        panel.open = open_now;
        on_panel_open_changed_locked(panel, was_open, panel.open, in_menu);

        set_current_mod_utf8_locked(L, panel.mod_id, panel.mod_name,
                                    panel.mod_id_utf8, panel.mod_name_utf8);
        g_host.active_draw.bridge = &bridge;
        g_host.active_draw.panel_key = panel.key;
        g_host.active_draw.widget_seq = 0;

        lua_rawgeti(L, LUA_REGISTRYINDEX, panel.callback_ref);
        lua_rawgeti(L, LUA_REGISTRYINDEX, g_host.ui_table_ref);
        lua_sethook(L, &instruction_limit_hook, LUA_MASKCOUNT, kMaxLuaInstructionsPerFrame);
        const int status = lua_pcall(L, 1, 0, 0);
        lua_sethook(L, nullptr, 0, 0);

        while (g_host.active_draw.col_depth > 0) {
            --g_host.active_draw.col_depth;
            if (bridge.end_columns) bridge.end_columns(bridge.user);
        }
        while (g_host.active_draw.card_depth > 0) {
            --g_host.active_draw.card_depth;
            if (bridge.end_card) bridge.end_card(bridge.user);
        }
        while (g_host.active_draw.tab_view_depth > 0) {
            --g_host.active_draw.tab_view_depth;
            if (bridge.end_tab_view) bridge.end_tab_view(bridge.user);
        }
        while (g_host.active_draw.scroll_depth > 0) {
            --g_host.active_draw.scroll_depth;
            if (bridge.end_scroll) bridge.end_scroll(bridge.user);
        }
        g_host.active_draw = ActiveUiDrawState{};
        bridge.end_panel(bridge.user);

        if (status != LUA_OK) {
            const char* err = lua_tostring(L, -1);
            std::string err_text = err ? err : "Lua UI panel error";
            lua_pop(L, 1);
            ++panel.consecutive_errors;
            const std::string full_err = panel.mod_name_utf8 + " (panel " + panel.id + "): " + err_text;
            record_script_error_locked(full_err);
            emit_lua_log("ERROR", panel.mod_id_utf8, "UI panel '" + panel.id + "' failed: " + err_text);
            if (panel.consecutive_errors >= kMaxConsecutiveCallbackErrors) {
                panel.disabled = true;
                emit_lua_log("ERROR", panel.mod_id_utf8,
                             "Disabled UI panel '" + panel.id + "' after " +
                             std::to_string(panel.consecutive_errors) + " consecutive errors");
            }
        } else {
            panel.consecutive_errors = 0;
        }
    }
}

namespace {

bool hud_slot_enabled(const std::atomic<uint32_t>& mask, int slot) {
    return slot >= 0 && slot < 32 && (mask.load(std::memory_order_acquire) & (1u << slot)) != 0;
}

bool hud_callback_active(const RegisteredHudCallback& callback, int slot) {
    return callback.slot == slot && !callback.removed && !callback.disabled &&
        callback.callback_ref != LUA_NOREF;
}

} // namespace

bool script_host_hud_is_visible(int slot) {
    return !script_host_is_ui_visible() || !hud_slot_enabled(g_hud_hidden_mask, slot);
}

bool script_host_hud_has_replace(int slot) {
    return script_host_is_ui_visible() && hud_slot_enabled(g_hud_replace_mask, slot);
}

bool script_host_hud_has_extend(int slot) {
    return script_host_is_ui_visible() && hud_slot_enabled(g_hud_extend_mask, slot);
}

bool script_host_hud_get_pos_override(int slot, NativeHudPosOverride& out) {
    if (!script_host_is_ui_visible() || !hud_slot_enabled(g_hud_pos_mask, slot)) return false;
    std::lock_guard<std::mutex> guard(g_script_mutex);
    for (auto it = g_host.hud_pos.rbegin(); it != g_host.hud_pos.rend(); ++it) {
        if (it->slot == slot && it->pos.active) {
            out = it->pos;
            return true;
        }
    }
    return false;
}

void script_host_render_hud_extensions(int slot, const UiDrawBridge& bridge) {
    if (!script_host_hud_has_extend(slot)) return;
    std::lock_guard<std::mutex> guard(g_script_mutex);
    if (!g_host.L || g_host.ui_table_ref == LUA_NOREF) return;
    DispatchDepthGuard depth_guard;
    const size_t count = g_host.hud_extends.size();
    for (size_t i = 0; i < count; ++i) {
        if (hud_callback_active(g_host.hud_extends[i], slot)) {
            invoke_hud_callback_locked(g_host.L, g_host.hud_extends, i, bridge, "extend");
        }
    }
}

bool script_host_render_hud_replacement(int slot, const UiDrawBridge& bridge,
                                        uint8_t anchor, float x, float y, float width) {
    if (!script_host_hud_has_replace(slot) || !bridge.begin_panel || !bridge.end_panel) return false;
    std::lock_guard<std::mutex> guard(g_script_mutex);
    if (!g_host.L || g_host.ui_table_ref == LUA_NOREF) return false;
    DispatchDepthGuard depth_guard;
    for (auto it = g_host.hud_pos.rbegin(); it != g_host.hud_pos.rend(); ++it) {
        if (it->slot == slot && it->pos.active) {
            anchor = static_cast<uint8_t>(it->pos.anchor);
            x = it->pos.x;
            y = it->pos.y;
            break;
        }
    }
    for (size_t i = g_host.hud_replaces.size(); i > 0; --i) {
        const auto& callback = g_host.hud_replaces[i - 1];
        if (!hud_callback_active(callback, slot)) continue;
        bool open = true;
        const bool begun = bridge.begin_panel(bridge.user, callback.draw_key.c_str(), world_hud_slot_name(slot),
                                              x, y, width, true, false, anchor, &open);
        const bool ok = !begun || invoke_hud_callback_locked(g_host.L, g_host.hud_replaces, i - 1,
                                                             bridge, "replace");
        bridge.end_panel(bridge.user);
        return ok;
    }
    return false;
}

std::vector<MapMarkerEntry> script_host_list_map_markers() {
    std::lock_guard<std::mutex> guard(g_script_mutex);
    std::vector<MapMarkerEntry> markers;
    markers.reserve(g_host.map_markers.size());
    for (const auto& marker : g_host.map_markers) {
        markers.push_back({marker.key, marker.label, marker.x, marker.z, marker.rgba});
    }
    return markers;
}

unsigned int script_host_map_marker_count() {
    return script_host_is_ui_visible() ? g_map_marker_count.load(std::memory_order_acquire) : 0;
}

bool script_host_is_ui_visible() {
    return g_ui_visible_atomic.load(std::memory_order_acquire);
}

void script_host_set_ui_visible(bool visible) {
    g_ui_visible_atomic.store(visible, std::memory_order_release);
}

void script_host_toggle_ui_visible() {
    bool expected = g_ui_visible_atomic.load(std::memory_order_acquire);
    while (!g_ui_visible_atomic.compare_exchange_weak(expected, !expected, std::memory_order_acq_rel)) {
    }
}

unsigned int script_host_panel_count() {
    return g_panel_count.load(std::memory_order_acquire);
}

unsigned int script_host_tick_hook_count() {
    return g_tick_hook_count.load(std::memory_order_acquire);
}

std::vector<LuaPanelStatus> script_host_list_panels() {
    std::lock_guard<std::mutex> guard(g_script_mutex);
    std::vector<LuaPanelStatus> out;
    out.reserve(g_host.ui_panels.size());
    for (const RegisteredUiPanel& panel : g_host.ui_panels) {
        out.push_back({panel.key, panel.title, panel.mod_name_utf8, panel.hotkey.label,
                       panel.open, panel.hud, panel.auto_cursor, panel.disabled});
    }
    return out;
}

bool script_host_set_panel_open_by_key(const std::string& key, bool open) {
    std::lock_guard<std::mutex> guard(g_script_mutex);
    const bool in_menu = g_last_frame_in_menu.load(std::memory_order_acquire);
    for (RegisteredUiPanel& panel : g_host.ui_panels) {
        if (panel.key == key) {
            const bool was_open = panel.open;
            panel.open = open;
            if (open) {
                panel.disabled = false;
                panel.consecutive_errors = 0;
            }
            on_panel_open_changed_locked(panel, was_open, panel.open, in_menu);
            return true;
        }
    }
    return false;
}

std::vector<UiToastEntry> script_host_active_toasts() {
    if (g_toast_count.load(std::memory_order_acquire) == 0) return {};
    std::lock_guard<std::mutex> guard(g_script_mutex);
    return std::vector<UiToastEntry>(g_host.toasts.begin(), g_host.toasts.end());
}

unsigned int script_host_toast_count() {
    return g_toast_count.load(std::memory_order_acquire);
}

unsigned int script_host_toolbar_count() {
    return g_toolbar_count.load(std::memory_order_acquire);
}

std::vector<UiToolbarEntry> script_host_list_toolbar_items() {
    if (g_toolbar_count.load(std::memory_order_acquire) == 0) return {};
    std::lock_guard<std::mutex> guard(g_script_mutex);
    std::vector<UiToolbarEntry> out;
    const bool in_menu = g_last_frame_in_menu.load(std::memory_order_acquire);
    const GameState cur_state = effective_game_state_locked(in_menu);
    for (const RegisteredUiPanel& panel : g_host.ui_panels) {
        if (panel.toolbar_label.empty()) continue;
        if (!panel_allowed_in_state(panel.show_in, cur_state)) continue;
        out.push_back({std::string("panel:") + panel.key, panel.toolbar_label, panel.open && !panel.disabled});
    }
    for (const RegisteredToolbarButton& btn : g_host.toolbar_buttons) {
        if (btn.removed || btn.disabled) continue;
        if (!panel_allowed_in_state(btn.show_in, cur_state)) continue;
        out.push_back({btn.key, btn.label, false});
    }
    return out;
}

bool script_host_click_toolbar_item(const std::string& key) {
    std::lock_guard<std::mutex> guard(g_script_mutex);
    const bool in_menu = g_last_frame_in_menu.load(std::memory_order_acquire);
    if (key.compare(0, 6, "panel:") == 0) {
        const std::string pkey = key.substr(6);
        for (RegisteredUiPanel& panel : g_host.ui_panels) {
            if (panel.key == pkey) {
                const bool was_open = panel.open;
                panel.open = !was_open;
                if (panel.open) {
                    panel.disabled = false;
                    panel.consecutive_errors = 0;
                }
                on_panel_open_changed_locked(panel, was_open, panel.open, in_menu);
                return true;
            }
        }
        return false;
    }

    if (!g_host.L) return false;
    DispatchDepthGuard depth_guard;
    const size_t initial_count = g_host.toolbar_buttons.size();
    for (size_t i = 0; i < initial_count; ++i) {
        if (g_host.toolbar_buttons[i].removed || g_host.toolbar_buttons[i].disabled ||
            g_host.toolbar_buttons[i].key != key || g_host.toolbar_buttons[i].callback_ref == LUA_NOREF) {
            continue;
        }
        lua_State* L = g_host.L;
        set_current_mod_utf8_locked(L, g_host.toolbar_buttons[i].mod_id, g_host.toolbar_buttons[i].mod_name,
                                    g_host.toolbar_buttons[i].mod_id_utf8, g_host.toolbar_buttons[i].mod_name_utf8);
        lua_rawgeti(L, LUA_REGISTRYINDEX, g_host.toolbar_buttons[i].callback_ref);
        lua_sethook(L, &instruction_limit_hook, LUA_MASKCOUNT, kMaxLuaInstructionsPerFrame);
        const int status = lua_pcall(L, 0, 0, 0);
        lua_sethook(L, nullptr, 0, 0);
        if (status != LUA_OK) {
            const char* err = lua_tostring(L, -1);
            std::string err_text = err ? err : "Lua toolbar button error";
            lua_pop(L, 1);
            RegisteredToolbarButton& btn = g_host.toolbar_buttons[i];
            ++btn.consecutive_errors;
            const std::string full_err = btn.mod_name_utf8 + " (toolbar " + btn.label + "): " + err_text;
            record_script_error_locked(full_err);
            emit_lua_log("ERROR", btn.mod_id_utf8, "Toolbar button '" + btn.label + "' failed: " + err_text);
            if (btn.consecutive_errors >= kMaxConsecutiveCallbackErrors) {
                btn.disabled = true;
                update_active_counts_locked();
            }
        } else {
            g_host.toolbar_buttons[i].consecutive_errors = 0;
        }
        return true;
    }
    return false;
}

std::string script_host_game_state() {
    std::lock_guard<std::mutex> guard(g_script_mutex);
    const GameState st = g_host.game_state != GameState::Unknown
        ? g_host.game_state
        : (g_last_frame_in_menu.load(std::memory_order_acquire) ? GameState::Menu : GameState::Gameplay);
    return game_state_name(st);
}

bool script_host_mod_has_config(const std::wstring& mod_id) {
    std::lock_guard<std::mutex> guard(g_script_mutex);
    auto it = g_host.mod_configs.find(lowercase_mod_key(mod_id));
    return it != g_host.mod_configs.end() && !it->second.fields.empty();
}

void script_host_render_mod_config(const std::wstring& mod_id, const UiDrawBridge& bridge) {
    std::lock_guard<std::mutex> guard(g_script_mutex);
    auto it = g_host.mod_configs.find(lowercase_mod_key(mod_id));
    if (it == g_host.mod_configs.end() || it->second.fields.empty()) {
        if (bridge.text) bridge.text(bridge.user, "This mod has no configurable options.", rgba_col32(96, 84, 72));
        return;
    }
    RegisteredModConfig& cfg = it->second;
    std::string last_section;
    for (size_t idx = 0; idx < cfg.fields.size(); ++idx) {
        ModConfigField& f = cfg.fields[idx];
        if (!f.section.empty() && f.section != last_section) {
            if (!last_section.empty() && bridge.separator) bridge.separator(bridge.user);
            if (bridge.header) bridge.header(bridge.user, f.section.c_str());
            last_section = f.section;
        }
        const std::string wid = "modcfg." + cfg.mod_id_utf8 + "." + f.key;
        bool changed = false;
        switch (f.type) {
        case ModConfigFieldType::Bool: {
            if (bridge.small_button || bridge.button) {
                const std::string lbl = (f.val_bool ? "[x] " : "[ ] ") + f.label + "##" + wid;
                const bool clicked = bridge.button
                    ? bridge.button(bridge.user, lbl.c_str(), f.val_bool)
                    : bridge.small_button(bridge.user, lbl.c_str(), f.val_bool);
                if (clicked) {
                    f.val_bool = !f.val_bool;
                    changed = true;
                }
            }
            break;
        }
        case ModConfigFieldType::Int:
        case ModConfigFieldType::Float: {
            const bool is_int = (f.type == ModConfigFieldType::Int);
            const double span = std::max(1e-6, f.max_num - f.min_num);
            float frac = static_cast<float>(std::clamp((f.val_num - f.min_num) / span, 0.0, 1.0));
            char val_buf[64]{};
            if (is_int) {
                std::snprintf(val_buf, sizeof(val_buf), "%lld%s%s",
                              static_cast<long long>(std::llround(f.val_num)),
                              f.unit.empty() ? "" : " ", f.unit.c_str());
            } else {
                std::snprintf(val_buf, sizeof(val_buf), "%.2f%s%s",
                              f.val_num, f.unit.empty() ? "" : " ", f.unit.c_str());
            }
            if (bridge.slider_track && bridge.slider_track(bridge.user, wid.c_str(), &frac, f.label.c_str(), val_buf)) {
                double nv = f.min_num + static_cast<double>(std::clamp(frac, 0.0f, 1.0f)) * span;
                if (f.step_num > 0.0) {
                    nv = f.min_num + std::round((nv - f.min_num) / f.step_num) * f.step_num;
                }
                nv = std::clamp(nv, f.min_num, f.max_num);
                if (is_int) nv = std::round(nv);
                if (std::abs(nv - f.val_num) > 1e-6) {
                    f.val_num = nv;
                    changed = true;
                }
            }
            break;
        }
        case ModConfigFieldType::String: {
            if (bridge.text_box) {
                std::string buf = f.val_str;
                const int fl = bridge.text_box(bridge.user, wid.c_str(), f.label.c_str(), buf, 256, 0.0f, false, false, nullptr);
                if ((fl & 1) != 0) {
                    f.val_str = buf;
                    changed = true;
                }
            }
            break;
        }
        case ModConfigFieldType::Keybind: {
            if (bridge.keybind) {
                std::string buf = f.val_str;
                if (bridge.keybind(bridge.user, wid.c_str(), f.label.c_str(), buf)) {
                    f.val_str = buf;
                    changed = true;
                }
            }
            break;
        }
        case ModConfigFieldType::Choice: {
            if (bridge.combobox && !f.options.empty()) {
                std::vector<const char*> ptrs;
                std::vector<const char*> rights(f.options.size(), nullptr);
                ptrs.reserve(f.options.size());
                for (const auto& opt : f.options) ptrs.push_back(opt.c_str());
                const int picked = bridge.combobox(bridge.user, wid.c_str(), f.label.c_str(),
                                                   ptrs.data(), rights.data(),
                                                   static_cast<int>(ptrs.size()), f.val_choice,
                                                   150.0f, ptrs.size() > 6, nullptr);
                if (picked >= 0 && picked < static_cast<int>(f.options.size()) && picked != f.val_choice) {
                    f.val_choice = picked;
                    changed = true;
                }
            }
            break;
        }
        case ModConfigFieldType::Color: {
            if (bridge.color_swatch) {
                const uint32_t col = rgba_col32(
                    static_cast<uint8_t>(std::clamp(f.val_rgb[0] * 255.0f, 0.0f, 255.0f)),
                    static_cast<uint8_t>(std::clamp(f.val_rgb[1] * 255.0f, 0.0f, 255.0f)),
                    static_cast<uint8_t>(std::clamp(f.val_rgb[2] * 255.0f, 0.0f, 255.0f)));
                bridge.color_swatch(bridge.user, f.label.c_str(), col, 18.0f);
            }
            static const char* const kChanNames[3] = {"Red", "Green", "Blue"};
            for (int c = 0; c < 3; ++c) {
                float frac = std::clamp(f.val_rgb[c], 0.0f, 1.0f);
                char vb[24]{};
                std::snprintf(vb, sizeof(vb), "%d", static_cast<int>(std::lround(frac * 255.0f)));
                const std::string ckey = wid + ".c" + std::to_string(c);
                if (bridge.slider_track && bridge.slider_track(bridge.user, ckey.c_str(), &frac, kChanNames[c], vb)) {
                    f.val_rgb[c] = std::clamp(frac, 0.0f, 1.0f);
                    changed = true;
                }
            }
            break;
        }
        }
        if (!f.description.empty() && bridge.tooltip) {
            bridge.tooltip(bridge.user, f.description.c_str());
        }
        if (changed) {
            save_config_field_to_storage(cfg.mod_id, f);
            notify_config_change_locked(g_host.L, cfg, f);
        }
    }

    if (bridge.separator) bridge.separator(bridge.user);
    if (bridge.button && bridge.button(bridge.user, "Reset all to defaults##modcfg.reset_all", false)) {
        for (auto& f : cfg.fields) {
            f.val_bool = f.def_bool;
            f.val_num = f.def_num;
            f.val_str = f.def_str;
            f.val_choice = f.def_choice;
            for (int c = 0; c < 3; ++c) f.val_rgb[c] = f.def_rgb[c];
            save_config_field_to_storage(cfg.mod_id, f);
            notify_config_change_locked(g_host.L, cfg, f);
        }
    }
}

ScriptHostSummary script_host_summary() {
    std::lock_guard<std::mutex> guard(g_script_mutex);
    ScriptHostSummary out;
    out.loaded_scripts = g_host.loaded_scripts;
    out.failed_scripts = g_host.failed_scripts;
    out.registered_hooks = static_cast<unsigned int>(g_host.hooks.size());
    out.registered_panels = static_cast<unsigned int>(g_host.ui_panels.size());
    out.registered_frame_hooks = static_cast<unsigned int>(g_host.frame_hooks.size());
    out.registered_tick_hooks = static_cast<unsigned int>(g_host.tick_hooks.size());
    {
        std::lock_guard<std::mutex> in_guard(g_input_mutex);
        out.input_action_count = static_cast<unsigned int>(g_input_state.name_to_index.size());
    }
    out.patches_applied = g_host.patches_applied;
    out.runtime_errors = g_host.runtime_errors;
    out.recent_errors.assign(g_host.recent_errors.begin(), g_host.recent_errors.end());
    return out;
}

} // namespace dt_hook
