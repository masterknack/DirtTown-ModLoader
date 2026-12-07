#include "state.hpp"
#include "scanner.hpp"
#include "script_host.hpp"

#include <cmath>
#include <shellapi.h>

namespace dt_hook {

namespace {

struct ImVec2 {
    float x = 0.0f;
    float y = 0.0f;
};
static_assert(sizeof(ImVec2) == 8);

uint64_t pack_vec2(ImVec2 value) {
    uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

ImVec2 unpack_vec2(uint64_t bits) {
    float raw[2] = {0.0f, 0.0f};
    std::memcpy(raw, &bits, sizeof(raw));
    return {raw[0], raw[1]};
}

constexpr uint32_t im_col32(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8) |
           (static_cast<uint32_t>(b) << 16) |
           (static_cast<uint32_t>(a) << 24);
}

std::string count_label(unsigned int count, const char* singular, const char* plural) {
    return std::to_string(count) + " " + (count == 1 ? singular : plural);
}

using MenuButton = bool(*)(const char*, int, bool, float, const char*);
using MenuSameLine = void(*)(float, float);
using SettingsWindowSetup = uint32_t(*)();
using ImGuiRenderFn = void(*)();
using ImGuiGetIOFn = void*(*)();
using ImGuiSetNextWindowPosFn = void(*)(const ImVec2*, int, const ImVec2*);
using ImGuiSetNextWindowSizeFn = void(*)(const ImVec2*, int);
using ImGuiBeginFn = bool(*)(const char*, bool*, int);
using ImGuiEndFn = void(*)();
using ImGuiBeginChildFn = bool(*)(const char*, const ImVec2*, int, int);
using ImGuiEndChildFn = void(*)();
using PanelFrameBeginFn = void(*)(void*, int, float, bool, bool);
using PanelFrameEndFn = void(*)(void*);
using PanelThemeKindFn = int(*)();
using PanelHeaderFn = void(*)(const char*, float, const char*, int, float, int);
using CloseButtonFn = bool(*)(const char*);
using MeasureStyledTextFn = uint64_t(*)(int, const char*, float);
using DrawStyledTextFn = void(*)(int, uint64_t, const char*, float, uint32_t);
using PanelFooterFn = void(*)(const char*);
using GetWindowDrawListFn = void*(*)();
using GetFontSizeFn = float(*)();
using GetCursorScreenPosFn = uint64_t(*)();
using SetCursorScreenPosFn = void(*)(const ImVec2*);
using GetContentRegionAvailFn = uint64_t(*)();
using ImGuiDummyFn = void(*)(const ImVec2*);
using AddRectFilledFn = void(*)(void*, const ImVec2*, const ImVec2*, uint32_t, float, int);
using DrawListOnChangedTextureFn = void(__fastcall*)(void*);
using DrawListPrimReserveFn = void(__fastcall*)(void*, int, int);

struct NativeUiApi {
    bool resolved = false;
    MenuButton raw_menu_button = nullptr;
    SettingsWindowSetup settings_setup = nullptr;
    ImGuiGetIOFn get_io = nullptr;
    ImGuiSetNextWindowPosFn set_next_window_pos = nullptr;
    ImGuiSetNextWindowSizeFn set_next_window_size = nullptr;
    ImGuiBeginFn imgui_begin = nullptr;
    ImGuiEndFn imgui_end = nullptr;
    ImGuiBeginChildFn begin_child = nullptr;
    ImGuiEndChildFn end_child = nullptr;
    PanelFrameBeginFn panel_frame_begin = nullptr;
    PanelFrameEndFn panel_frame_end = nullptr;
    PanelThemeKindFn panel_theme_kind = nullptr;
    PanelHeaderFn panel_header = nullptr;
    CloseButtonFn close_button = nullptr;
    MeasureStyledTextFn measure_text = nullptr;
    DrawStyledTextFn draw_text = nullptr;
    PanelFooterFn panel_footer = nullptr;
    GetWindowDrawListFn get_window_draw_list = nullptr;
    GetFontSizeFn get_font_size = nullptr;
    GetCursorScreenPosFn get_cursor_screen_pos = nullptr;
    SetCursorScreenPosFn set_cursor_screen_pos = nullptr;
    GetContentRegionAvailFn get_content_region_avail = nullptr;
    ImGuiDummyFn dummy = nullptr;
    AddRectFilledFn add_rect_filled = nullptr;
    DrawListOnChangedTextureFn draw_list_on_changed_texture = nullptr;
    DrawListPrimReserveFn draw_list_prim_reserve = nullptr;
};

MenuButton g_game_menu_button = nullptr;
MenuSameLine g_menu_same_line = nullptr;
ImGuiRenderFn g_original_imgui_render = nullptr;
const void* g_main_menu_quit_return = nullptr;
const void* g_esc_menu_button_return = nullptr;
NativeUiApi g_ui{};
bool g_prev_escape_down = false;
bool g_prev_hotkey_down = false;
bool g_prev_lua_ui_hotkey = false;
bool g_prev_cursor_hotkey = false;
bool g_prev_cursor_esc = false;
unsigned long long g_frame_counter = 0;
unsigned long long g_last_main_menu_frame = 0;
unsigned long long g_last_esc_menu_frame = 0;
bool g_panel_opened_from_esc = false;
const void* g_primary_imgui_io = nullptr;
float g_primary_viewport_area = 0.0f;
int32_t g_last_imgui_frame_count = -1;
LARGE_INTEGER g_qpc_freq{};
LARGE_INTEGER g_qpc_last{};
bool g_qpc_initialized = false;

void render_native_mods_panel();
bool g_issue_form_open = false;
bool g_issue_diagnostics = true;
int g_issue_category = 0;
int g_issue_open_result = 0;
bool g_auto_update_loaded = false;
bool g_auto_update_enabled = false;
std::string g_auto_update_channel = "stable";
std::wstring g_config_mod_id;
std::string g_config_mod_title;
float g_last_ui_mouse_x = -1.0e6f;
float g_last_ui_mouse_y = -1.0e6f;
bool g_last_ui_mouse_down = false;
bool g_last_ui_mouse_clicked = false;
float g_last_ui_view_w = 1920.0f;
float g_last_ui_view_h = 1080.0f;

struct LuaUiRenderContext;
void fill_native_hud_bridge(UiDrawBridge& bridge, LuaUiRenderContext& ctx, bool with_panel);

bool is_game_foreground() {
    HWND foreground = GetForegroundWindow();
    if (!foreground) return false;
    DWORD foreground_pid = 0;
    GetWindowThreadProcessId(foreground, &foreground_pid);
    return foreground_pid == GetCurrentProcessId();
}

bool is_esc_dumps_label(const char* label) {
    if (!label || !*label) return false;
    std::string lower;
    for (const char* p = label; *p; ++p) {
        const unsigned char c = static_cast<unsigned char>(*p);
        lower.push_back(static_cast<char>(c >= 'A' && c <= 'Z' ? (c + 32) : c));
    }
    return lower.find("dumps") != std::string::npos || lower == "open dumps folder";
}

bool draw_menu_button(const char* label, int style, bool flag, float scale, const char* extra) {
    const void* const ret_addr = __builtin_return_address(0);
    const bool quit_slot = (g_main_menu_quit_return != nullptr && ret_addr == g_main_menu_quit_return);
    const bool esc_slot = (g_esc_menu_button_return != nullptr && ret_addr == g_esc_menu_button_return);
    const bool pressed = g_game_menu_button(label, style, flag, scale, extra);
    if (pressed && g_panel_open && label &&
        (std::strcmp(label, "settings") == 0 || std::strcmp(label, "Settings") == 0)) {
        g_panel_open = false;
        g_panel_opened_from_esc = false;
        g_config_mod_id.clear();
    }
    bool trigger_quit = pressed;
    if (esc_slot && g_native_menu_active.load(std::memory_order_acquire)) {
        g_last_esc_menu_frame = g_frame_counter + 1;
        if (g_ui.get_io) {
            if (const void* io = g_ui.get_io()) g_primary_imgui_io = io;
        }
        if (is_esc_dumps_label(label)) {
            g_menu_same_line(0.0f, -1.0f);
            const char* esc_mods_label = has_unsaved_manage_changes()
                ? "mods*##modloader.esc_mods"
                : "mods##modloader.esc_mods";
            if (g_game_menu_button(esc_mods_label, style, g_panel_open, scale, nullptr)) {
                g_panel_open = !g_panel_open;
                g_panel_opened_from_esc = g_panel_open;
                if (!g_panel_open) g_config_mod_id.clear();
                const auto presses = g_mod_list_presses.fetch_add(1, std::memory_order_release) + 1;
                log_line("INFO", "esc menu mods toggle (seq=%llu, open=%d)", presses, g_panel_open ? 1 : 0);
                g_resource_status_dirty.store(true, std::memory_order_release);
                if (g_resource_status_event) SetEvent(g_resource_status_event);
            }
        }
    }
    if (quit_slot && !pressed && g_native_menu_active.load(std::memory_order_acquire)) {
        g_last_main_menu_frame = g_frame_counter + 1;
        g_panel_opened_from_esc = false;
        if (g_ui.get_io) {
            if (const void* io = g_ui.get_io()) g_primary_imgui_io = io;
        }
        g_menu_same_line(0.0f, -1.0f);
        const char* mods_label = has_unsaved_manage_changes()
            ? "mods*##modloader.mod_list"
            : "mods##modloader.mod_list";
        if (g_game_menu_button(mods_label, style, g_panel_open, scale, nullptr)) {
            g_panel_open = !g_panel_open;
            if (!g_panel_open) g_config_mod_id.clear();
            const auto presses = g_mod_list_presses.fetch_add(1, std::memory_order_release) + 1;
            log_line("INFO", "menu toggle (seq=%llu, open=%d)", presses, g_panel_open ? 1 : 0);
            g_resource_status_dirty.store(true, std::memory_order_release);
            if (g_resource_status_event) SetEvent(g_resource_status_event);
        }

        const bool game_fg = is_game_foreground();
        const bool hotkey_down = game_fg &&
            (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 &&
            (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
        if (hotkey_down && !g_prev_hotkey_down) {
            g_panel_open = !g_panel_open;
        }
        g_prev_hotkey_down = hotkey_down;

        const bool esc_down = game_fg && (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        if (esc_down && !g_prev_escape_down && g_panel_open) {
            g_panel_open = false;
        }
        g_prev_escape_down = esc_down;

        if (g_panel_open) {
            render_native_mods_panel();
        }
        if (g_request_native_quit) {
            g_request_native_quit = false;
            g_panel_open = false;
            trigger_quit = true;
        }
    }
    return trigger_quit;
}

template <size_t N>
bool verify_signature(const unsigned char* base, uintptr_t rva, const unsigned char (&expected)[N]) {
    return std::memcmp(base + rva, expected, N) == 0;
}

void draw_wrapped_line(int font_style, const std::string& text, float wrap_width,
                       uint32_t color, float bottom_gap) {
    const ImVec2 cursor = unpack_vec2(g_ui.get_cursor_screen_pos());
    const ImVec2 measured = unpack_vec2(g_ui.measure_text(font_style, text.c_str(), wrap_width));
    g_ui.draw_text(font_style, pack_vec2(cursor), text.c_str(), wrap_width, color);
    const ImVec2 advance{std::max(1.0f, wrap_width), std::max(12.0f, measured.y) + bottom_gap};
    g_ui.dummy(&advance);
}

bool save_draft_action(const char* action) {
    const bool profile_changed = g_draft_profile_name != g_profile_name;
    const bool debug_changed = g_draft_debug_mode != g_debug_mode;
    const std::wstring target_dir = g_runtime_directory.empty() ? g_module_directory : g_runtime_directory;
    if (!write_pending_mod_config(target_dir, g_session_id, GetCurrentProcessId(),
                                  g_draft_catalog, action, g_draft_overlay_mode,
                                  profile_changed, g_draft_profile_name,
                                  debug_changed, g_draft_debug_mode)) {
        return false;
    }
    g_saved_pending_restart = true;
    g_saved_catalog = g_draft_catalog;
    g_saved_overlay_mode = g_draft_overlay_mode;
    g_saved_profile_name = g_draft_profile_name;
    g_saved_debug_mode = g_draft_debug_mode;
    return true;
}

constexpr uint32_t kInkPrimary = im_col32(34, 28, 22);
constexpr uint32_t kInkMuted = im_col32(96, 84, 72);
constexpr uint32_t kInkOk = im_col32(22, 118, 60);
constexpr uint32_t kInkWarn = im_col32(166, 94, 10);
constexpr uint32_t kInkError = im_col32(182, 34, 42);

constexpr uint32_t kCardActive = im_col32(246, 241, 224, 235);
constexpr uint32_t kCardInactive = im_col32(224, 218, 200, 198);
constexpr uint32_t kCardSub = im_col32(236, 230, 212, 220);
constexpr uint32_t kCardWarn = im_col32(248, 238, 208, 235);
constexpr uint32_t kCardError = im_col32(248, 224, 222, 238);

constexpr uint32_t kBarActive = im_col32(42, 146, 78, 240);
constexpr uint32_t kBarInactive = im_col32(148, 140, 126, 210);
constexpr uint32_t kBarWarn = im_col32(204, 134, 22, 245);
constexpr uint32_t kBarError = im_col32(204, 52, 56, 245);

bool g_expert_mode = false;

void render_manage_tab(const LiveUiSnapshot& snapshot, float avail_w, float font_sz, int theme_kind) {
    const DraftPreview preview = recompute_draft_preview(g_draft_catalog);
    const bool dirty = draft_has_changes(g_initial_catalog, g_draft_catalog);

    std::string subtitle;
    uint32_t subtitle_color = kInkMuted;
    if (!g_manage_notice.empty()) {
        subtitle = g_manage_notice;
        subtitle_color = g_manage_notice_color ? g_manage_notice_color : kInkOk;
    } else if (dirty) {
        subtitle = g_expert_mode
            ? "Unsaved changes — Save or Apply & Restart."
            : "Changes ready — click Apply & Restart to update your game.";
        subtitle_color = kInkWarn;
    } else if (g_saved_pending_restart) {
        subtitle = "Saved — restart Dirt Town to apply.";
        subtitle_color = kInkOk;
    } else if (!g_expert_mode) {
        subtitle = std::to_string(preview.enabled_count) + " of " +
            std::to_string(g_draft_catalog.size()) + " mods active. Toggle mods below and click Apply & Restart.";
        if (!preview.conflicts.empty()) {
            subtitle += " (" + count_label(static_cast<unsigned int>(preview.conflicts.size()), "overlap", "overlaps") +
                " — enable Expert to reorder)";
            subtitle_color = kInkWarn;
        }
    } else {
        subtitle = "Top wins conflicts | " +
            std::to_string(preview.enabled_count) + "/" + std::to_string(g_draft_catalog.size()) +
            " enabled | " + count_label(preview.effective_total, "override", "overrides");
        if (!preview.conflicts.empty()) {
            subtitle += " | " + count_label(static_cast<unsigned int>(preview.conflicts.size()), "conflict", "conflicts");
            subtitle_color = kInkWarn;
        }
    }
    draw_wrapped_line(4, subtitle, avail_w, subtitle_color, font_sz * 0.36f);

    // Primary action row: clean in Simple mode, full power in Expert mode.
    const bool in_main_menu_now = (g_last_main_menu_frame >= g_frame_counter);
    const char* apply_lbl = in_main_menu_now
        ? "apply & restart##modloader.apply_restart"
        : "save for restart##modloader.apply_restart";
    if (g_game_menu_button(apply_lbl, theme_kind,
                           dirty || g_saved_pending_restart, 0.88f, nullptr)) {
        const char* action = in_main_menu_now ? "APPLY_AND_RESTART" : "SAVE";
        if (save_draft_action(action)) {
            if (in_main_menu_now) {
                g_manage_notice = "Restarting...";
                g_manage_notice_color = kInkOk;
                log_line("INFO", "apply & restart requested (mods=%u, mode=%s)",
                         static_cast<unsigned int>(g_draft_catalog.size()), g_draft_overlay_mode.c_str());
                g_request_native_quit = true;
                g_panel_open = false;
                return;
            }
            g_manage_notice = "Saved — exit to menu or close game to apply.";
            g_manage_notice_color = kInkOk;
            log_line("INFO", "in-game pause menu saved mod config (mods=%u)",
                     static_cast<unsigned int>(g_draft_catalog.size()));
        } else {
            g_manage_notice = "Failed to save config.";
            g_manage_notice_color = kInkError;
            log_line("ERROR", "failed to write pending-config for %s", action);
        }
    }

    if (!g_expert_mode) {
        if (dirty) {
            g_menu_same_line(0.0f, font_sz * 0.30f);
            if (g_game_menu_button("discard##modloader.discard_simple", theme_kind, false, 0.88f, nullptr)) {
                g_draft_catalog = g_initial_catalog;
                g_draft_overlay_mode = g_overlay_mode;
                g_draft_profile_name = g_profile_name;
                g_draft_debug_mode = g_debug_mode;
                g_manage_notice = "Changes discarded.";
                g_manage_notice_color = kInkMuted;
            }
        }
        if (!g_available_profiles.empty()) {
            g_menu_same_line(0.0f, font_sz * 0.30f);
            const std::string prof_label = g_draft_profile_name.empty()
                ? "profile: all##modloader.prof_cycle"
                : ("profile: " + to_utf8_lossy(g_draft_profile_name) + "##modloader.prof_cycle");
            if (g_game_menu_button(prof_label.c_str(), theme_kind, !g_draft_profile_name.empty(), 0.88f, nullptr)) {
                cycle_draft_profile(g_draft_catalog, g_available_profiles, g_draft_profile_name);
                g_manage_notice = g_draft_profile_name.empty()
                    ? "Switched to all mods — click Apply & Restart."
                    : ("Profile: " + to_utf8_lossy(g_draft_profile_name) + " — click Apply & Restart.");
                g_manage_notice_color = kInkWarn;
            }
        }
    } else {
        g_menu_same_line(0.0f, font_sz * 0.30f);
        if (g_game_menu_button("save##modloader.save_order", theme_kind, dirty, 0.88f, nullptr)) {
            if (save_draft_action("SAVE")) {
                g_manage_notice = "Saved — restart to apply.";
                g_manage_notice_color = kInkOk;
                log_line("INFO", "config saved (mods=%u, mode=%s)",
                         static_cast<unsigned int>(g_draft_catalog.size()), g_draft_overlay_mode.c_str());
            } else {
                g_manage_notice = "Failed to save config.";
                g_manage_notice_color = kInkError;
                log_line("ERROR", "failed to write pending-config for SAVE");
            }
        }
        g_menu_same_line(0.0f, font_sz * 0.30f);
        if (g_game_menu_button("reset##modloader.reset_order", theme_kind, false, 0.88f, nullptr)) {
            g_draft_catalog = g_initial_catalog;
            g_draft_overlay_mode = g_overlay_mode;
            g_draft_profile_name = g_profile_name;
            g_draft_debug_mode = g_debug_mode;
            g_manage_notice = "Reset to current session.";
            g_manage_notice_color = kInkMuted;
        }
        g_menu_same_line(0.0f, font_sz * 0.30f);
        const char* mode_btn = g_draft_overlay_mode == "DYNAMIC"
            ? "mode: dynamic##modloader.mode_toggle"
            : "mode: archive##modloader.mode_toggle";
        if (g_game_menu_button(mode_btn, theme_kind, g_draft_overlay_mode == "DYNAMIC", 0.88f, nullptr)) {
            g_draft_overlay_mode = (g_draft_overlay_mode == "DYNAMIC") ? "ARCHIVE" : "DYNAMIC";
            g_manage_notice = g_draft_overlay_mode == "DYNAMIC"
                ? "Mode set to Dynamic — Apply & Restart."
                : "Mode set to Archive — Apply & Restart.";
            g_manage_notice_color = kInkWarn;
        }

        const ImVec2 subbar_gap{avail_w, font_sz * 0.22f};
        g_ui.dummy(&subbar_gap);
        if (g_game_menu_button("enable all##modloader.enable_all", theme_kind, false, 0.78f, nullptr)) {
            const unsigned int skipped = set_all_draft_mods_enabled(g_draft_catalog, true);
            if (skipped > 0) {
                g_manage_notice = "Enabled valid mods (" + std::to_string(skipped) + " invalid skipped).";
                g_manage_notice_color = kInkWarn;
            } else {
                g_manage_notice.clear();
            }
        }
        g_menu_same_line(0.0f, font_sz * 0.28f);
        if (g_game_menu_button("disable all##modloader.disable_all", theme_kind, false, 0.78f, nullptr)) {
            set_all_draft_mods_enabled(g_draft_catalog, false);
            g_manage_notice.clear();
        }
        if (!g_available_profiles.empty()) {
            g_menu_same_line(0.0f, font_sz * 0.35f);
            const std::string prof_label = g_draft_profile_name.empty()
                ? "profile: all##modloader.prof_cycle"
                : ("profile: " + to_utf8_lossy(g_draft_profile_name) + "##modloader.prof_cycle");
            if (g_game_menu_button(prof_label.c_str(), theme_kind, !g_draft_profile_name.empty(), 0.78f, nullptr)) {
                cycle_draft_profile(g_draft_catalog, g_available_profiles, g_draft_profile_name);
                g_manage_notice = g_draft_profile_name.empty()
                    ? "Profile: all mods — Save or Apply & Restart."
                    : ("Profile: " + to_utf8_lossy(g_draft_profile_name) + " — Save or Apply & Restart.");
                g_manage_notice_color = kInkWarn;
            }
        }
    }

    const ImVec2 bar_gap{avail_w, font_sz * 0.36f};
    g_ui.dummy(&bar_gap);

    const float list_height = g_expert_mode
        ? std::clamp(font_sz * 15.0f, 200.0f, 395.0f)
        : std::clamp(font_sz * 17.0f, 220.0f, 430.0f);
    const ImVec2 child_size{avail_w, list_height};
    size_t pending_toggle = std::numeric_limits<size_t>::max();
    size_t pending_move_index = std::numeric_limits<size_t>::max();
    int pending_move_delta = 0;

    if (g_ui.begin_child("##modloader.manage_scroll", &child_size, 0, 0)) {
        const ImVec2 inner_avail = unpack_vec2(g_ui.get_content_region_avail());
        const float card_w = std::max(220.0f, inner_avail.x - 4.0f);
        const float pad_x = font_sz * 0.65f;
        const float pad_y = font_sz * 0.38f;
        const float text_w = std::max(140.0f, card_w - pad_x * 2.0f);
        const float line_gap = font_sz * 0.16f;
        const float btn_row_est = g_cached_button_row_h > 4.0f ? g_cached_button_row_h : font_sz * 1.85f;
        void* const draw_list = g_ui.get_window_draw_list();

        if (!snapshot.mod_data_valid) {
            draw_wrapped_line(2, "No session loaded.", text_w, kInkMuted, font_sz * 0.3f);
        } else if (g_draft_catalog.empty()) {
            const ImVec2 card_pos = unpack_vec2(g_ui.get_cursor_screen_pos());
            const std::string empty_h = "No mods installed yet";
            const std::string empty_b = "Drop a mod folder or .zip archive into the mods/ folder and restart Dirt Town.";
            const float h1 = std::max(14.0f, unpack_vec2(g_ui.measure_text(2, empty_h.c_str(), text_w)).y);
            const float h2 = std::max(12.0f, unpack_vec2(g_ui.measure_text(4, empty_b.c_str(), text_w)).y);
            const float ch = pad_y * 2.0f + h1 + line_gap + h2;
            const ImVec2 rmin{card_pos.x, card_pos.y};
            const ImVec2 rmax{card_pos.x + card_w, card_pos.y + ch};
            g_ui.add_rect_filled(draw_list, &rmin, &rmax, kCardActive, 6.0f, 0);
            g_ui.draw_text(2, pack_vec2({card_pos.x + pad_x, card_pos.y + pad_y}), empty_h.c_str(), text_w, kInkPrimary);
            g_ui.draw_text(4, pack_vec2({card_pos.x + pad_x, card_pos.y + pad_y + h1 + line_gap}), empty_b.c_str(), text_w, kInkMuted);
            const ImVec2 step{card_w, ch + font_sz * 0.25f};
            g_ui.dummy(&step);
        } else {
            for (size_t index = 0; index < g_draft_catalog.size(); ++index) {
                const CatalogMod& mod = g_draft_catalog[index];
                const bool changed = draft_mod_changed(g_initial_catalog, g_draft_catalog, index);
                const bool has_error = !mod.validation_error.empty();
                const bool expanded = g_expert_mode && (g_expanded_mods.count(mod.id) > 0);
                const std::string id_utf8 = to_utf8_lossy(mod.id);
                const std::string name_utf8 = to_utf8_lossy(mod.display_name.empty() ? mod.name : mod.display_name);

                std::string title;
                if (g_expert_mode) {
                    title = "#" + std::to_string(index + 1) + "  " + name_utf8;
                    if (!mod.version.empty()) title += " v" + to_utf8_lossy(mod.version);
                    if (lower_key(mod.id) != lower_key(mod.display_name.empty() ? mod.name : mod.display_name)) {
                        title += " [" + id_utf8 + "]";
                    }
                    if (!mod.in_profile) title += " (not in profile)";
                } else {
                    title = name_utf8;
                    if (!mod.version.empty()) title += "  v" + to_utf8_lossy(mod.version);
                }

                std::string meta_line;
                if (!mod.author.empty()) meta_line += "by " + to_utf8_lossy(mod.author);
                if (!mod.description.empty()) {
                    if (!meta_line.empty()) meta_line += " — ";
                    meta_line += to_utf8_lossy(mod.description);
                }

                const unsigned int script_count = static_cast<unsigned int>(mod.scripts.size());
                std::string details;
                uint32_t detail_color = kInkMuted;
                if (has_error) {
                    details = (g_expert_mode ? "INVALID: " : "Problem: ") + to_utf8_lossy(mod.validation_error);
                    detail_color = kInkError;
                } else if (!mod.enabled) {
                    if (!g_expert_mode) {
                        details = "Off";
                    } else {
                        details = "Disabled";
                        if (mod.total_files > 0 || script_count == 0) {
                            details += " | " + count_label(mod.total_files, "file", "files");
                        }
                        if (script_count > 0) {
                            details += " | " + count_label(script_count, "script", "scripts");
                        }
                    }
                    detail_color = kInkMuted;
                } else if (!mod.in_profile) {
                    details = g_expert_mode ? "Excluded by profile" : "Not in selected profile";
                    if (g_expert_mode) {
                        if (mod.total_files > 0 || script_count == 0) {
                            details += " | " + count_label(mod.total_files, "file", "files");
                        }
                        if (script_count > 0) {
                            details += " | " + count_label(script_count, "script", "scripts");
                        }
                    }
                    detail_color = kInkWarn;
                } else if (!g_expert_mode) {
                    const unsigned int lost = preview.lost_counts[index];
                    if (mod.total_files == 0 && script_count > 0 && g_draft_overlay_mode != "DYNAMIC") {
                        details = "Script mod (needs Dynamic mode in Expert)";
                        detail_color = kInkWarn;
                    } else if (lost > 0) {
                        details = "Active • Overlaps with another mod";
                        detail_color = kInkWarn;
                    } else {
                        details = "Active";
                        detail_color = kInkOk;
                    }
                } else {
                    const unsigned int wins = preview.winning_counts[index];
                    const unsigned int lost = preview.lost_counts[index];
                    const unsigned int conflicts_won = preview.conflicts_won[index];
                    if (mod.total_files == 0 && script_count > 0) {
                        if (g_draft_overlay_mode == "DYNAMIC") {
                            details = count_label(script_count, "Lua script", "Lua scripts") + " (dynamic)";
                            detail_color = kInkOk;
                        } else {
                            details = count_label(script_count, "Lua script", "Lua scripts") + " (requires dynamic mode)";
                            detail_color = kInkWarn;
                        }
                    } else {
                        details = count_label(mod.total_files, "file", "files") + " (" + std::to_string(wins) + " active";
                        if (lost > 0) details += ", " + std::to_string(lost) + " overridden";
                        details += ")";
                        if (script_count > 0) {
                            details += " | " + count_label(script_count, "script", "scripts");
                        }
                        if (conflicts_won > 0) {
                            details += " | wins " + count_label(conflicts_won, "conflict", "conflicts");
                        }
                        if (wins == 0 || lost > 0) detail_color = kInkWarn;
                        else detail_color = kInkOk;
                    }
                }
                if (changed && !has_error) {
                    details += g_expert_mode ? " | pending restart" : " • Pending restart";
                    detail_color = kInkWarn;
                }

                std::vector<std::pair<std::string, uint32_t>> file_lines;
                float files_h = 0.0f;
                if (expanded && (!mod.files.empty() || !mod.scripts.empty())) {
                    file_lines.reserve(mod.files.size() + mod.scripts.size());
                    for (const std::wstring& rel_path : mod.files) {
                        std::string line = "  - " + to_utf8_lossy(rel_path);
                        uint32_t color = kInkMuted;
                        if (mod.enabled && mod.in_profile && !has_error) {
                            const auto win_it = preview.winner_by_path.find(lower_key(rel_path));
                            if (win_it != preview.winner_by_path.end() && win_it->second == index) {
                                line += " [active]";
                                color = kInkOk;
                            } else if (win_it != preview.winner_by_path.end()) {
                                line += " [overridden by " + to_utf8_lossy(g_draft_catalog[win_it->second].name) + "]";
                                color = kInkWarn;
                            }
                        } else {
                            line += " [inactive]";
                        }
                        const float fh = std::max(12.0f, unpack_vec2(g_ui.measure_text(4, line.c_str(), text_w)).y);
                        files_h += fh + line_gap;
                        file_lines.push_back({std::move(line), color});
                    }
                    for (const std::wstring& rel_script : mod.scripts) {
                        std::string line = "  - " + to_utf8_lossy(rel_script);
                        uint32_t color = kInkMuted;
                        if (mod.enabled && mod.in_profile && !has_error) {
                            if (g_draft_overlay_mode == "DYNAMIC") {
                                line += " [lua script]";
                                color = kInkOk;
                            } else {
                                line += " [lua script - dynamic only]";
                                color = kInkWarn;
                            }
                        } else {
                            line += " [lua script - inactive]";
                        }
                        const float fh = std::max(12.0f, unpack_vec2(g_ui.measure_text(4, line.c_str(), text_w)).y);
                        files_h += fh + line_gap;
                        file_lines.push_back({std::move(line), color});
                    }
                    files_h += font_sz * 0.15f;
                }

                const ImVec2 card_pos = unpack_vec2(g_ui.get_cursor_screen_pos());
                const float h1 = std::max(14.0f, unpack_vec2(g_ui.measure_text(2, title.c_str(), text_w)).y);
                const float h_meta = meta_line.empty()
                    ? 0.0f
                    : std::max(12.0f, unpack_vec2(g_ui.measure_text(4, meta_line.c_str(), text_w)).y) + line_gap;
                const float h2 = std::max(12.0f, unpack_vec2(g_ui.measure_text(4, details.c_str(), text_w)).y);
                const float btn_y = card_pos.y + pad_y + h1 + line_gap + h_meta + h2 + font_sz * 0.25f;
                const float card_h = (btn_y - card_pos.y) + btn_row_est + files_h + pad_y;

                const ImVec2 rect_min{card_pos.x, card_pos.y};
                const ImVec2 rect_max{card_pos.x + card_w, card_pos.y + card_h};
                const uint32_t bg_color = has_error
                    ? kCardError
                    : ((mod.enabled && mod.in_profile) ? kCardActive : kCardInactive);
                g_ui.add_rect_filled(draw_list, &rect_min, &rect_max, bg_color, 6.0f, 0);

                // Clean 4 px left status accent bar on every card.
                const ImVec2 bar_min{card_pos.x, card_pos.y + 3.0f};
                const ImVec2 bar_max{card_pos.x + 4.0f, card_pos.y + card_h - 3.0f};
                const uint32_t bar_color = has_error
                    ? kBarError
                    : (changed ? kBarWarn : ((mod.enabled && mod.in_profile) ? kBarActive : kBarInactive));
                g_ui.add_rect_filled(draw_list, &bar_min, &bar_max, bar_color, 2.0f, 0);

                const uint32_t title_color = has_error
                    ? kInkError
                    : (mod.enabled ? kInkPrimary : kInkMuted);
                float text_y = card_pos.y + pad_y;
                g_ui.draw_text(2, pack_vec2({card_pos.x + pad_x, text_y}), title.c_str(), text_w, title_color);
                text_y += h1 + line_gap;
                if (!meta_line.empty()) {
                    g_ui.draw_text(4, pack_vec2({card_pos.x + pad_x, text_y}),
                                   meta_line.c_str(), text_w, kInkMuted);
                    text_y += h_meta;
                }
                g_ui.draw_text(4, pack_vec2({card_pos.x + pad_x, text_y}), details.c_str(), text_w, detail_color);

                const ImVec2 btn_pos{card_pos.x + pad_x, btn_y};
                g_ui.set_cursor_screen_pos(&btn_pos);
                const std::string id_suffix = encode_hex(id_utf8);
                const std::string toggle_label = (has_error ? "invalid##ml.tog."
                    : (mod.enabled ? "[x] enabled##ml.tog." : "[ ] disabled##ml.tog.")) + id_suffix;
                if (g_game_menu_button(toggle_label.c_str(), theme_kind, mod.enabled && !has_error, 0.80f, nullptr)) {
                    if (has_error && !mod.enabled) {
                        g_manage_notice = "Cannot enable " + to_utf8_lossy(mod.name) +
                            ": " + to_utf8_lossy(mod.validation_error);
                        g_manage_notice_color = kInkError;
                    } else {
                        pending_toggle = index;
                    }
                }
                if (script_host_mod_has_config(mod.id)) {
                    g_menu_same_line(0.0f, font_sz * 0.28f);
                    const ImVec2 gear_btn_pos = unpack_vec2(g_ui.get_cursor_screen_pos());
                    const std::string cfg_label = "    config##ml.cfg." + id_suffix;
                    if (g_game_menu_button(cfg_label.c_str(), theme_kind, false, 0.80f, nullptr)) {
                        g_config_mod_id = mod.id;
                        g_config_mod_title = name_utf8;
                        g_issue_form_open = false;
                    }
                    // Draw crisp vector gear icon inside left side of button
                    const float gcx = gear_btn_pos.x + font_sz * 0.62f;
                    const float gcy = gear_btn_pos.y + btn_row_est * 0.44f;
                    const float gr = std::max(3.2f, font_sz * 0.24f);
                    const uint32_t gear_ink = im_col32(42, 48, 58, 245);
                    const uint32_t gear_hole = im_col32(246, 241, 224, 255);
                    const float t = std::max(1.4f, gr * 0.42f);
                    const float arm = gr + 1.8f;
                    const ImVec2 v0{gcx - t * 0.5f, gcy - arm}, v1{gcx + t * 0.5f, gcy + arm};
                    const ImVec2 h0{gcx - arm, gcy - t * 0.5f}, h1{gcx + arm, gcy + t * 0.5f};
                    const float d = arm * 0.72f;
                    const ImVec2 d1a{gcx - d, gcy - d}, d1b{gcx - d + t, gcy - d + t};
                    const ImVec2 d2a{gcx + d - t, gcy - d}, d2b{gcx + d, gcy - d + t};
                    const ImVec2 d3a{gcx - d, gcy + d - t}, d3b{gcx - d + t, gcy + d};
                    const ImVec2 d4a{gcx + d - t, gcy + d - t}, d4b{gcx + d, gcy + d};
                    const ImVec2 ring0{gcx - gr, gcy - gr}, ring1{gcx + gr, gcy + gr};
                    const ImVec2 hole0{gcx - gr * 0.44f, gcy - gr * 0.44f}, hole1{gcx + gr * 0.44f, gcy + gr * 0.44f};
                    g_ui.add_rect_filled(draw_list, &v0, &v1, gear_ink, 0.5f, 0);
                    g_ui.add_rect_filled(draw_list, &h0, &h1, gear_ink, 0.5f, 0);
                    g_ui.add_rect_filled(draw_list, &d1a, &d1b, gear_ink, 0.5f, 0);
                    g_ui.add_rect_filled(draw_list, &d2a, &d2b, gear_ink, 0.5f, 0);
                    g_ui.add_rect_filled(draw_list, &d3a, &d3b, gear_ink, 0.5f, 0);
                    g_ui.add_rect_filled(draw_list, &d4a, &d4b, gear_ink, 0.5f, 0);
                    g_ui.add_rect_filled(draw_list, &ring0, &ring1, gear_ink, gr, 0);
                    g_ui.add_rect_filled(draw_list, &hole0, &hole1, gear_hole, gr * 0.44f, 0);
                }
                if (g_expert_mode) {
                    if (index > 0) {
                        g_menu_same_line(0.0f, font_sz * 0.28f);
                        const std::string up_label = "up##ml.up." + id_suffix;
                        if (g_game_menu_button(up_label.c_str(), theme_kind, false, 0.80f, nullptr)) {
                            pending_move_index = index;
                            pending_move_delta = -1;
                        }
                    }
                    if (index + 1 < g_draft_catalog.size()) {
                        g_menu_same_line(0.0f, font_sz * 0.28f);
                        const std::string down_label = "down##ml.dn." + id_suffix;
                        if (g_game_menu_button(down_label.c_str(), theme_kind, false, 0.80f, nullptr)) {
                            pending_move_index = index;
                            pending_move_delta = 1;
                        }
                    }
                    if (mod.total_files > 0 || script_count > 0) {
                        g_menu_same_line(0.0f, font_sz * 0.28f);
                        std::string files_label;
                        if (expanded) {
                            files_label = (mod.total_files == 0 ? "hide scripts##ml.fl." : "hide files##ml.fl.") + id_suffix;
                        } else if (mod.total_files == 0) {
                            files_label = "scripts (" + std::to_string(script_count) + ")##ml.fl." + id_suffix;
                        } else if (script_count > 0) {
                            files_label = "files (" + std::to_string(mod.total_files) + " + " +
                                std::to_string(script_count) + " lua)##ml.fl." + id_suffix;
                        } else {
                            files_label = "files (" + std::to_string(mod.total_files) + ")##ml.fl." + id_suffix;
                        }
                        if (g_game_menu_button(files_label.c_str(), theme_kind, expanded, 0.80f, nullptr)) {
                            if (expanded) g_expanded_mods.erase(mod.id);
                            else g_expanded_mods.insert(mod.id);
                        }
                    }
                }

                const ImVec2 after_buttons = unpack_vec2(g_ui.get_cursor_screen_pos());
                const float measured_btn_h = after_buttons.y - btn_y;
                if (measured_btn_h > 6.0f && measured_btn_h < font_sz * 4.0f) {
                    g_cached_button_row_h = measured_btn_h;
                }

                float content_bottom = after_buttons.y;
                if (!file_lines.empty()) {
                    float fy = after_buttons.y + font_sz * 0.15f;
                    for (const auto& [fline, fcolor] : file_lines) {
                        const float fh = std::max(12.0f, unpack_vec2(g_ui.measure_text(4, fline.c_str(), text_w)).y);
                        g_ui.draw_text(4, pack_vec2({card_pos.x + pad_x, fy}), fline.c_str(), text_w, fcolor);
                        fy += fh + line_gap;
                    }
                    content_bottom = fy;
                }

                const float final_bottom = std::max(card_pos.y + card_h, content_bottom + pad_y);
                const ImVec2 next_pos{card_pos.x, final_bottom};
                g_ui.set_cursor_screen_pos(&next_pos);
                const ImVec2 card_gap{card_w, font_sz * 0.25f};
                g_ui.dummy(&card_gap);
            }

            if (g_expert_mode && !preview.conflicts.empty()) {
                const ImVec2 card_pos = unpack_vec2(g_ui.get_cursor_screen_pos());
                const std::string conflict_header = "Conflicts (" +
                    count_label(static_cast<unsigned int>(preview.conflicts.size()), "file", "files") + ")";
                std::vector<std::string> lines;
                lines.reserve(preview.conflicts.size());
                float body_h = 0.0f;
                for (const DraftConflict& conflict : preview.conflicts) {
                    std::string line = to_utf8_lossy(conflict.path) + " -> " + to_utf8_lossy(conflict.winner) + " (over ";
                    for (size_t i = 0; i < conflict.losers.size(); ++i) {
                        if (i > 0) line += ", ";
                        line += to_utf8_lossy(conflict.losers[i]);
                    }
                    line += ")";
                    body_h += std::max(12.0f, unpack_vec2(g_ui.measure_text(4, line.c_str(), text_w)).y) + line_gap;
                    lines.push_back(std::move(line));
                }
                const float h1 = std::max(14.0f, unpack_vec2(g_ui.measure_text(2, conflict_header.c_str(), text_w)).y);
                const float card_h = pad_y * 2.0f + h1 + line_gap + body_h;
                const ImVec2 rect_min{card_pos.x, card_pos.y};
                const ImVec2 rect_max{card_pos.x + card_w, card_pos.y + card_h};
                g_ui.add_rect_filled(draw_list, &rect_min, &rect_max, kCardWarn, 6.0f, 0);
                const ImVec2 cbar_min{card_pos.x, card_pos.y + 3.0f};
                const ImVec2 cbar_max{card_pos.x + 4.0f, card_pos.y + card_h - 3.0f};
                g_ui.add_rect_filled(draw_list, &cbar_min, &cbar_max, kBarWarn, 2.0f, 0);
                g_ui.draw_text(2, pack_vec2({card_pos.x + pad_x, card_pos.y + pad_y}),
                               conflict_header.c_str(), text_w, kInkWarn);
                float y = card_pos.y + pad_y + h1 + line_gap;
                for (const std::string& line : lines) {
                    const float lh = std::max(12.0f, unpack_vec2(g_ui.measure_text(4, line.c_str(), text_w)).y);
                    g_ui.draw_text(4, pack_vec2({card_pos.x + pad_x, y}), line.c_str(), text_w, kInkPrimary);
                    y += lh + line_gap;
                }
                const ImVec2 step{card_w, card_h + font_sz * 0.25f};
                g_ui.dummy(&step);
            }
        }
    }
    g_ui.end_child();

    if (pending_toggle < g_draft_catalog.size()) {
        toggle_draft_mod(g_draft_catalog, pending_toggle);
        g_manage_notice.clear();
    } else if (pending_move_index < g_draft_catalog.size() && pending_move_delta != 0) {
        move_draft_mod(g_draft_catalog, pending_move_index, pending_move_delta);
        g_manage_notice.clear();
    }
}

std::string issue_url_encode(const std::string& value) {
    constexpr char hex[] = "0123456789ABCDEF";
    std::string encoded;
    for (unsigned char ch : value) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
            encoded += static_cast<char>(ch);
        } else {
            encoded += '%';
            encoded += hex[ch >> 4];
            encoded += hex[ch & 15];
        }
    }
    return encoded;
}

void render_issue_form(const LiveUiSnapshot& snapshot, const ScriptHostSummary& lua,
                       float width, float font_size, int theme) {
    const auto line = [&](const std::string& text) {
        draw_wrapped_line(4, text, width, kInkMuted, font_size * 0.35f);
    };
    const char* categories[] = {"Mods", "Game launch", "In-game UI"};
    for (int i = 0; i < 3; ++i) {
        if (i) g_menu_same_line(0.0f, font_size * 0.35f);
        if (g_game_menu_button(categories[i], theme, g_issue_category == i, 0.88f, nullptr)) {
            g_issue_category = i;
            g_issue_open_result = 0;
        }
    }
    if (g_game_menu_button(g_issue_diagnostics ? "[x] include counters##modloader.issue_stats"
                                              : "[ ] include counters##modloader.issue_stats",
                           theme, g_issue_diagnostics, 0.88f, nullptr)) {
        g_issue_diagnostics = !g_issue_diagnostics;
        g_issue_open_result = 0;
    }
    line("Preview for a public GitHub issue. Add your description in the browser and submit there.");
    const std::string title = std::string(categories[g_issue_category]) + ": describe the problem";
    line(title);
    std::string body;
    const auto field = [&](const std::string& text) {
        line(text);
        body += text + '\n';
    };
    const std::string build = is_full_game_27184849(g_game_executable_hash) ? "27184849"
        : (is_full_game_27140130(g_game_executable_hash) ? "27140130" : "unidentified");
    field("ModLoader: " MODLOADER_VERSION);
    field("Steam build: " + build);
    if (g_issue_diagnostics) {
        field(snapshot.overlay_mode == "DYNAMIC" ? "Overlay: Dynamic" : "Overlay: Archive");
        field("Resource errors: " + std::to_string(snapshot.counts.errors));
        field("Parser errors: " + std::to_string(snapshot.parser_errors_total));
        field("Lua errors: " + std::to_string(lua.failed_scripts + lua.runtime_errors));
    }
    field("What happened and how can it be reproduced?");

    if (g_game_menu_button("open GitHub draft##modloader.issue_open", theme, false, 0.88f, nullptr)) {
        const std::string url = "https://github.com/masterknack/DirtTown-ModLoader/issues/new?title=" +
            issue_url_encode(title) + "&body=" + issue_url_encode(body);
        g_issue_open_result = reinterpret_cast<INT_PTR>(ShellExecuteA(
            nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32 ? 1 : -1;
    }
    if (g_issue_open_result > 0) line("Browser requested. Check the draft there when online.");
    if (g_issue_open_result < 0) line("Could not open the browser. Check your default browser and try again.");
}

void render_telemetry_control(int theme, float width, float font_size) {
    if (g_telemetry_blocked) {
        draw_wrapped_line(4, "Telemetry: off (launch override)", width, kInkMuted, font_size * 0.35f);
        return;
    }
    const char* label = g_telemetry_enabled ? "telemetry: on##modloader.telemetry" : "telemetry: off##modloader.telemetry";
    if (g_game_menu_button(label, theme, g_telemetry_enabled, 0.86f, nullptr)) {
        const bool next = !g_telemetry_enabled;
        if (write_onboarding_choice_file(next)) g_telemetry_enabled = next;
    }
}

void render_auto_update_control(int theme, float font_size, bool show_channel) {
    if (!g_auto_update_loaded) {
        read_auto_update_settings(g_auto_update_enabled, g_auto_update_channel);
        g_auto_update_loaded = true;
    }
    const char* label = g_auto_update_enabled
        ? "auto-update: on##modloader.autoupdate"
        : "auto-update: off##modloader.autoupdate";
    if (g_game_menu_button(label, theme, g_auto_update_enabled, 0.86f, nullptr)) {
        const bool next = !g_auto_update_enabled;
        if (write_auto_update_settings(next, g_auto_update_channel)) {
            g_auto_update_enabled = next;
            g_manage_notice = next
                ? "Auto-update ON: ModLoader checks for updates before launching the game."
                : "Auto-update OFF.";
            g_manage_notice_color = next ? kInkOk : kInkMuted;
        }
    }
    if (show_channel) {
        g_menu_same_line(0.0f, font_size * 0.30f);
        const std::string ch_lbl = "channel: " + g_auto_update_channel + "##modloader.upd_ch";
        if (g_game_menu_button(ch_lbl.c_str(), theme, g_auto_update_channel == "dev", 0.86f, nullptr)) {
            const std::string next_ch = (g_auto_update_channel == "dev") ? "stable" : "dev";
            if (write_auto_update_settings(g_auto_update_enabled, next_ch)) {
                g_auto_update_channel = next_ch;
            }
        }
    }
}

void render_mod_config_view(float avail_w, float font_sz, int theme_kind);

void render_diagnostics_tab(const LiveUiSnapshot& snapshot, float avail_w, float font_sz, int theme_kind) {
    std::string subtitle;
    uint32_t subtitle_color = kInkMuted;
    if (!snapshot.mod_data_valid) {
        subtitle = "Session unavailable.";
    } else if (snapshot.api_state == "UNSUPPORTED_BUILD") {
        subtitle = "Unsupported game build.";
        subtitle_color = kInkWarn;
    } else if (snapshot.api_state != "ACTIVE") {
        subtitle = "Hook inactive (" + snapshot.api_state + ").";
        subtitle_color = kInkWarn;
    } else {
        const ScriptHostSummary lua_info = script_host_summary();
        subtitle = "OK " + std::to_string(snapshot.counts.confirmed) +
            " | err " + std::to_string(snapshot.counts.errors) +
            " | pending " + std::to_string(snapshot.counts.pending) + "/" +
            std::to_string(snapshot.counts.total) + " | calls " +
            std::to_string(snapshot.mod_resource_calls) + " | parser " +
            std::to_string(snapshot.parser_errors_total);
        if (lua_info.loaded_scripts > 0 || lua_info.failed_scripts > 0) {
            subtitle += " | lua " + std::to_string(lua_info.loaded_scripts) +
                " (" + std::to_string(lua_info.patches_applied) + " patched";
            if (lua_info.registered_tick_hooks > 0) {
                subtitle += ", " + std::to_string(lua_info.registered_tick_hooks) + " tick";
            }
            if (lua_info.registered_panels > 0) {
                subtitle += ", " + std::to_string(lua_info.registered_panels) + " ui";
            }
            subtitle += ")";
        }
        if (snapshot.counts.errors > 0 || snapshot.parser_errors_total > 0 ||
            lua_info.failed_scripts > 0 || lua_info.runtime_errors > 0)
            subtitle_color = kInkError;
        else if (snapshot.counts.pending > 0)
            subtitle_color = kInkWarn;
        else
            subtitle_color = kInkOk;
    }
    draw_wrapped_line(4, subtitle, avail_w, subtitle_color, font_sz * 0.40f);

    static constexpr const char* kFilterLabels[4] = {
        "all##modloader.filter_all",
        "errors##modloader.filter_errors",
        "pending##modloader.filter_pending",
        "ok##modloader.filter_ok",
    };
    for (int index = 0; index < 4; ++index) {
        if (index > 0) g_menu_same_line(0.0f, font_sz * 0.30f);
        if (g_game_menu_button(kFilterLabels[index], theme_kind, g_status_filter == index, 0.88f, nullptr)) {
            g_status_filter = index;
        }
    }
    if (g_has_catalog) {
        g_menu_same_line(0.0f, font_sz * 0.45f);
        const char* dbg_label = g_draft_debug_mode ? "debug: on##modloader.debug_tog" : "debug: off##modloader.debug_tog";
        if (g_game_menu_button(dbg_label, theme_kind, g_draft_debug_mode, 0.88f, nullptr)) {
            g_draft_debug_mode = !g_draft_debug_mode;
            save_draft_action("SAVE");
        }
        if (!g_telemetry_blocked) g_menu_same_line(0.0f, font_sz * 0.35f);
        render_telemetry_control(theme_kind, avail_w, font_sz);
    }
    if (script_host_panel_count() > 0) {
        g_menu_same_line(0.0f, font_sz * 0.35f);
        const bool lua_vis = script_host_is_ui_visible();
        const char* ui_label = lua_vis ? "lua ui: on##modloader.lua_ui_tog" : "lua ui: off##modloader.lua_ui_tog";
        if (g_game_menu_button(ui_label, theme_kind, lua_vis, 0.88f, nullptr)) {
            script_host_set_ui_visible(!lua_vis);
        }
    }

    const ImVec2 filter_gap{avail_w, font_sz * 0.40f};
    g_ui.dummy(&filter_gap);

    const float list_height = std::clamp(font_sz * 16.5f, 210.0f, 420.0f);
    const ImVec2 child_size{avail_w, list_height};
    if (g_ui.begin_child("##modloader.mods_scroll", &child_size, 0, 0)) {
        const ImVec2 inner_avail = unpack_vec2(g_ui.get_content_region_avail());
        const float card_w = std::max(220.0f, inner_avail.x - 4.0f);
        const float pad_x = font_sz * 0.65f;
        const float pad_y = font_sz * 0.35f;
        const float text_w = std::max(140.0f, card_w - pad_x * 2.0f);
        const float line_gap = font_sz * 0.16f;
        void* const draw_list = g_ui.get_window_draw_list();

        const std::vector<int> rows = filtered_snapshot_rows(snapshot, g_status_filter);
        if (!snapshot.mod_data_valid) {
            draw_wrapped_line(2, "No session loaded.", text_w, kInkMuted, font_sz * 0.3f);
        } else if (rows.empty()) {
            const char* empty_msg = (snapshot.mods.empty() && snapshot.resources.empty())
                ? "No active mods."
                : "No matching resources.";
            draw_wrapped_line(2, empty_msg, text_w, kInkMuted, font_sz * 0.3f);
        } else {
            const std::string source_label = snapshot.overlay_mode == "DYNAMIC" ? "mods/" : "data.pack";
            for (const int row_index : rows) {
                const ImVec2 card_pos = unpack_vec2(g_ui.get_cursor_screen_pos());
                if (row_index < static_cast<int>(snapshot.mods.size())) {
                    const ActiveMod& mod = snapshot.mods[static_cast<size_t>(row_index)];
                    const std::string title = to_utf8_lossy(mod.name) + " [" + to_utf8_lossy(mod.id) + "]";
                    std::string details;
                    uint32_t detail_color = kInkMuted;
                    uint32_t stripe_color = kBarInactive;
                    if (snapshot.api_state != "ACTIVE") {
                        details = source_label + " | hook inactive";
                    } else if (mod.overrides == 0) {
                        unsigned int mod_scripts = 0;
                        {
                            std::lock_guard<std::mutex> guard(g_state_mutex);
                            for (const ActiveScript& script : g_scripts) {
                                if (script.mod_name == mod.name && script.mod_id == mod.id) ++mod_scripts;
                            }
                        }
                        if (mod_scripts > 0) {
                            details = count_label(mod_scripts, "Lua script", "Lua scripts") + " (dynamic patching)";
                            detail_color = kInkOk;
                            stripe_color = kBarActive;
                        } else {
                            details = "No active overrides";
                        }
                    } else {
                        details = source_label + " | " + count_label(mod.overrides, "override", "overrides") +
                            " | ok " + std::to_string(mod.confirmed) +
                            " | err " + std::to_string(mod.errors) +
                            " | pending " + std::to_string(mod.pending) +
                            " | parser " + std::to_string(mod.parser_errors);
                        if (mod.errors > 0 || mod.parser_errors > 0) {
                            detail_color = kInkError;
                            stripe_color = kBarError;
                        } else if (mod.pending > 0) {
                            detail_color = kInkWarn;
                            stripe_color = kBarWarn;
                        } else {
                            detail_color = kInkOk;
                            stripe_color = kBarActive;
                        }
                    }
                    const float h1 = std::max(14.0f, unpack_vec2(g_ui.measure_text(2, title.c_str(), text_w)).y);
                    const float h2 = std::max(12.0f, unpack_vec2(g_ui.measure_text(4, details.c_str(), text_w)).y);
                    const float card_h = pad_y * 2.0f + h1 + line_gap + h2;
                    const ImVec2 rect_min{card_pos.x, card_pos.y};
                    const ImVec2 rect_max{card_pos.x + card_w, card_pos.y + card_h};
                    g_ui.add_rect_filled(draw_list, &rect_min, &rect_max, kCardActive, 6.0f, 0);
                    const ImVec2 smin{card_pos.x, card_pos.y + 3.0f};
                    const ImVec2 smax{card_pos.x + 4.0f, card_pos.y + card_h - 3.0f};
                    g_ui.add_rect_filled(draw_list, &smin, &smax, stripe_color, 2.0f, 0);
                    g_ui.draw_text(2, pack_vec2({card_pos.x + pad_x, card_pos.y + pad_y}),
                                   title.c_str(), text_w, kInkPrimary);
                    g_ui.draw_text(4, pack_vec2({card_pos.x + pad_x, card_pos.y + pad_y + h1 + line_gap}),
                                   details.c_str(), text_w, detail_color);
                    const ImVec2 step{card_w, card_h + font_sz * 0.25f};
                    g_ui.dummy(&step);
                } else {
                    const LiveResourceSnapshot& entry = snapshot.resources[
                        static_cast<size_t>(row_index) - snapshot.mods.size()];
                    const ActiveResource& resource = entry.resource;
                    const std::string path_text = to_utf8_lossy(resource.path);
                    std::string details;
                    uint32_t detail_color = kInkMuted;
                    if (snapshot.api_state != "ACTIVE") {
                        details = "Hook inactive";
                    } else if (resource.state == "READ_OK") {
                        details = "OK";
                        detail_color = kInkOk;
                    } else if (resource.state == "READ_ERROR") {
                        details = "READ ERROR";
                        detail_color = kInkError;
                    } else if (resource.state == "READ_OK_WITH_ERRORS") {
                        details = "OK (WITH ERRORS)";
                        detail_color = kInkWarn;
                    } else {
                        details = "PENDING";
                        detail_color = kInkWarn;
                    }
                    details += " | calls " + std::to_string(resource.attempts) +
                        " (ok " + std::to_string(resource.successes) +
                        ", err " + std::to_string(resource.failures) + ") | parser " +
                        std::to_string(resource.parser_errors);
                    if (resource.parser_errors > 0) detail_color = kInkError;

                    const RuntimeEvent* latest = entry.has_event ? &entry.latest_event : nullptr;
                    const std::string event_line = to_utf8_lossy(runtime_event_text(latest));
                    uint32_t event_color = kInkMuted;
                    if (latest) {
                        if (latest->result == "OVERRIDDEN" || latest->result == "READ_OK") event_color = kInkOk;
                        else if (latest->result == "FALLBACK") event_color = kInkWarn;
                        else if (latest->result == "READ_ERROR" || latest->result == "ERROR") event_color = kInkError;
                    }

                    const float indent = font_sz * 0.45f;
                    const float res_card_w = std::max(180.0f, card_w - indent);
                    const float res_text_w = std::max(120.0f, res_card_w - pad_x * 2.0f);
                    const float h1 = std::max(13.0f, unpack_vec2(g_ui.measure_text(2, path_text.c_str(), res_text_w)).y);
                    const float h2 = std::max(12.0f, unpack_vec2(g_ui.measure_text(4, details.c_str(), res_text_w)).y);
                    const float h3 = std::max(12.0f, unpack_vec2(g_ui.measure_text(4, event_line.c_str(), res_text_w)).y);
                    const float card_h = pad_y * 2.0f + h1 + line_gap + h2 + line_gap + h3;

                    const ImVec2 rect_min{card_pos.x + indent, card_pos.y};
                    const ImVec2 rect_max{card_pos.x + indent + res_card_w, card_pos.y + card_h};
                    g_ui.add_rect_filled(draw_list, &rect_min, &rect_max, kCardSub, 5.0f, 0);
                    g_ui.draw_text(2, pack_vec2({rect_min.x + pad_x, rect_min.y + pad_y}),
                                   path_text.c_str(), res_text_w, kInkPrimary);
                    g_ui.draw_text(4, pack_vec2({rect_min.x + pad_x, rect_min.y + pad_y + h1 + line_gap}),
                                   details.c_str(), res_text_w, detail_color);
                    g_ui.draw_text(4, pack_vec2({rect_min.x + pad_x, rect_min.y + pad_y + h1 + line_gap + h2 + line_gap}),
                                   event_line.c_str(), res_text_w, event_color);
                    const ImVec2 step{card_w, card_h + font_sz * 0.22f};
                    g_ui.dummy(&step);
                }
            }
        }

        // Show registered Lua UI panels with one-click reopen/toggle buttons.
        const std::vector<LuaPanelStatus> lua_panels = script_host_list_panels();
        if (!lua_panels.empty()) {
            const ImVec2 card_pos = unpack_vec2(g_ui.get_cursor_screen_pos());
            const std::string header = "Lua UI Panels (Ctrl+F11)";
            const float h1 = std::max(14.0f, unpack_vec2(g_ui.measure_text(2, header.c_str(), text_w)).y);
            const float btn_h = std::max(font_sz * 1.45f, g_cached_button_row_h > 6.0f ? g_cached_button_row_h : font_sz * 1.5f);
            const float card_h = pad_y * 2.0f + h1 + line_gap + btn_h + font_sz * 0.20f;
            const ImVec2 rect_min{card_pos.x, card_pos.y};
            const ImVec2 rect_max{card_pos.x + card_w, card_pos.y + card_h};
            g_ui.add_rect_filled(draw_list, &rect_min, &rect_max, kCardActive, 6.0f, 0);
            g_ui.draw_text(2, pack_vec2({card_pos.x + pad_x, card_pos.y + pad_y}),
                           header.c_str(), text_w, kInkPrimary);
            const ImVec2 btn_start{card_pos.x + pad_x, card_pos.y + pad_y + h1 + line_gap};
            g_ui.set_cursor_screen_pos(&btn_start);
            for (size_t i = 0; i < lua_panels.size(); ++i) {
                const LuaPanelStatus& p = lua_panels[i];
                if (i > 0) g_menu_same_line(0.0f, font_sz * 0.30f);
                const std::string key_tag = p.hotkey_label.empty() ? "" : (" [" + p.hotkey_label + "]");
                const std::string state_tag = p.disabled ? " [err]" : (p.open ? " [on]" : " [off]");
                const std::string lbl = p.title + key_tag + state_tag + "##ml.luapanel." + encode_hex(p.key);
                if (g_game_menu_button(lbl.c_str(), theme_kind, p.open && !p.disabled, 0.82f, nullptr)) {
                    script_host_set_panel_open_by_key(p.key, !p.open || p.disabled);
                    if (!script_host_is_ui_visible()) script_host_set_ui_visible(true);
                }
            }
            const ImVec2 after_card{card_pos.x, card_pos.y + card_h + font_sz * 0.22f};
            g_ui.set_cursor_screen_pos(&after_card);
            const ImVec2 boundary_fix{0.0f, 0.0f};
            g_ui.dummy(&boundary_fix);
        }

        // Surface recent Lua runtime errors directly inside Diagnostics for fast mod debugging.
        const ScriptHostSummary lua_err_summary = script_host_summary();
        if (!lua_err_summary.recent_errors.empty()) {
            const ImVec2 card_pos = unpack_vec2(g_ui.get_cursor_screen_pos());
            const std::string err_header = "Lua Errors (" + std::to_string(lua_err_summary.runtime_errors) + ")";
            const float h1 = std::max(14.0f, unpack_vec2(g_ui.measure_text(2, err_header.c_str(), text_w)).y);
            const size_t show_count = std::min<size_t>(3, lua_err_summary.recent_errors.size());
            const size_t first_idx = lua_err_summary.recent_errors.size() - show_count;
            float body_h = 0.0f;
            for (size_t i = first_idx; i < lua_err_summary.recent_errors.size(); ++i) {
                body_h += std::max(12.0f, unpack_vec2(g_ui.measure_text(
                    4, lua_err_summary.recent_errors[i].c_str(), text_w)).y) + line_gap;
            }
            const float card_h = pad_y * 2.0f + h1 + line_gap + body_h;
            const ImVec2 rect_min{card_pos.x, card_pos.y};
            const ImVec2 rect_max{card_pos.x + card_w, card_pos.y + card_h};
            g_ui.add_rect_filled(draw_list, &rect_min, &rect_max, kCardError, 6.0f, 0);
            const ImVec2 ebar_min{card_pos.x, card_pos.y + 3.0f};
            const ImVec2 ebar_max{card_pos.x + 4.0f, card_pos.y + card_h - 3.0f};
            g_ui.add_rect_filled(draw_list, &ebar_min, &ebar_max, kBarError, 2.0f, 0);
            g_ui.draw_text(2, pack_vec2({card_pos.x + pad_x, card_pos.y + pad_y}),
                           err_header.c_str(), text_w, kInkError);
            float ey = card_pos.y + pad_y + h1 + line_gap;
            for (size_t i = first_idx; i < lua_err_summary.recent_errors.size(); ++i) {
                const std::string& msg = lua_err_summary.recent_errors[i];
                const float eh = std::max(12.0f, unpack_vec2(g_ui.measure_text(4, msg.c_str(), text_w)).y);
                g_ui.draw_text(4, pack_vec2({card_pos.x + pad_x, ey}), msg.c_str(), text_w, kInkPrimary);
                ey += eh + line_gap;
            }
            const ImVec2 step{card_w, card_h + font_sz * 0.22f};
            g_ui.dummy(&step);
        }
    }
    g_ui.end_child();
}

void render_native_mods_panel() {
    try {
        const uint32_t flags = g_ui.settings_setup();
        const bool visible = g_ui.imgui_begin("mods##modloader.mods_panel", nullptr, static_cast<int>(flags));
        if (visible) {
            alignas(16) unsigned char frame_state[128]{};
            g_ui.panel_frame_begin(frame_state, 0, 0.6f, true, false);

            const LiveUiSnapshot snapshot = capture_live_ui_snapshot();
            const ScriptHostSummary lua_info = script_host_summary();
            const unsigned int total_issues = snapshot.counts.errors + snapshot.parser_errors_total +
                lua_info.failed_scripts + lua_info.runtime_errors;
            const ImVec2 avail = unpack_vec2(g_ui.get_content_region_avail());
            const float avail_w = std::max(260.0f, avail.x);
            const float font_sz = std::max(12.0f, g_ui.get_font_size());
            const ImVec2 header_pos = unpack_vec2(g_ui.get_cursor_screen_pos());

            const std::string mode_label = snapshot.overlay_mode == "DYNAMIC" ? "DYNAMIC" : "ARCHIVE";
            std::string header_sub;
            if (!snapshot.mod_data_valid) {
                header_sub = "OFFLINE";
            } else if (g_has_catalog) {
                const unsigned int enabled_now = static_cast<unsigned int>(std::count_if(
                    g_draft_catalog.begin(), g_draft_catalog.end(),
                    [](const CatalogMod& item) { return item.enabled; }));
                if (!g_expert_mode) {
                    header_sub = std::to_string(enabled_now) + " ACTIVE";
                    if (has_unsaved_manage_changes()) header_sub += "  •  UNSAVED";
                    if (total_issues > 0) header_sub += "  •  " + count_label(total_issues, "ISSUE", "ISSUES");
                } else {
                    header_sub = mode_label + " | " + std::to_string(enabled_now) + "/" +
                        std::to_string(g_draft_catalog.size()) + " ENABLED";
                    if (!g_draft_profile_name.empty()) {
                        header_sub += " | " + to_utf8_lossy(g_draft_profile_name);
                    }
                }
            } else {
                header_sub = mode_label + " | " + std::to_string(snapshot.mods.size()) + " MODS";
            }
            g_ui.panel_header("MODS", avail_w, header_sub.c_str(), 0, font_sz * 1.4f, 4);
            const ImVec2 after_header = unpack_vec2(g_ui.get_cursor_screen_pos());

            const ImVec2 close_pos{header_pos.x + avail_w - font_sz * 1.35f, header_pos.y};
            g_ui.set_cursor_screen_pos(&close_pos);
            if (g_ui.close_button("close##modloader.mods_close")) {
                g_panel_open = false;
            }
            g_ui.set_cursor_screen_pos(&after_header);

            const int theme_kind = g_ui.panel_theme_kind();
            if (g_has_catalog) {
                if (g_expert_mode) {
                    if (g_game_menu_button("mods##modloader.tab_manage", theme_kind, g_panel_tab == 0, 0.90f, nullptr)) {
                        g_panel_tab = 0;
                    }
                    g_menu_same_line(0.0f, font_sz * 0.32f);
                    const std::string diag_lbl = total_issues > 0
                        ? ("diagnostics (" + std::to_string(total_issues) + ")##modloader.tab_diag")
                        : "diagnostics##modloader.tab_diag";
                    if (g_game_menu_button(diag_lbl.c_str(), theme_kind, g_panel_tab == 1, 0.90f, nullptr)) {
                        g_panel_tab = 1;
                    }
                    g_menu_same_line(0.0f, font_sz * 0.45f);
                } else {
                    g_panel_tab = 0;
                }

                const char* expert_lbl = g_expert_mode
                    ? "[x] expert##modloader.expert_tog"
                    : "[ ] expert##modloader.expert_tog";
                if (g_game_menu_button(expert_lbl, theme_kind, g_expert_mode, 0.86f, nullptr)) {
                    g_expert_mode = !g_expert_mode;
                    if (!g_expert_mode) {
                        g_panel_tab = 0;
                        g_expanded_mods.clear();
                    }
                }

                if (!g_expert_mode) {
                    if (!g_telemetry_blocked) g_menu_same_line(0.0f, font_sz * 0.35f);
                    render_telemetry_control(theme_kind, avail_w, font_sz);
                    g_menu_same_line(0.0f, font_sz * 0.35f);
                    render_auto_update_control(theme_kind, font_sz, false);
                    if (total_issues > 0) {
                        g_menu_same_line(0.0f, font_sz * 0.35f);
                        const std::string issue_lbl = count_label(total_issues, "issue", "issues") +
                            " (inspect)##modloader.open_issues";
                        if (g_game_menu_button(issue_lbl.c_str(), theme_kind, true, 0.86f, nullptr)) {
                            g_expert_mode = true;
                            g_panel_tab = 1;
                        }
                    }
                } else {
                    g_menu_same_line(0.0f, font_sz * 0.35f);
                    render_auto_update_control(theme_kind, font_sz, true);
                }

                const ImVec2 tab_gap{avail_w, font_sz * 0.32f};
                g_ui.dummy(&tab_gap);
            } else {
                g_panel_tab = 1;
            }

            if (!g_config_mod_id.empty()) {
                if (g_game_menu_button("back to mods##modloader.cfg_back", theme_kind, false, 0.88f, nullptr)) {
                    g_config_mod_id.clear();
                } else {
                    render_mod_config_view(avail_w, font_sz, theme_kind);
                }
            } else {
                if (g_game_menu_button(g_issue_form_open ? "back to mods##modloader.issue_form"
                                                        : "report an issue##modloader.issue_form",
                                       theme_kind, g_issue_form_open, 0.88f, nullptr)) {
                    g_issue_form_open = !g_issue_form_open;
                    g_issue_open_result = 0;
                }
                if (g_issue_form_open) {
                    render_issue_form(snapshot, lua_info, avail_w, font_sz, theme_kind);
                } else if (g_panel_tab == 0 && g_has_catalog) {
                    render_manage_tab(snapshot, avail_w, font_sz, theme_kind);
                } else {
                    render_diagnostics_tab(snapshot, avail_w, font_sz, theme_kind);
                }
            }

            const ImVec2 footer_gap{avail_w, font_sz * 0.30f};
            g_ui.dummy(&footer_gap);
            std::string footer;
            if (!g_expert_mode && g_has_catalog) {
                footer = "DirtTown ModLoader v" MODLOADER_VERSION "  •  Ctrl+F10 to close";
            } else if (g_panel_tab == 0 && g_has_catalog) {
                footer = "DirtTown ModLoader v" MODLOADER_VERSION " | modloader/config.toml";
            } else {
                footer = snapshot.parser_hook_state == "ACTIVE"
                    ? "DirtTown ModLoader v" MODLOADER_VERSION " | Parser hook: ON"
                    : "DirtTown ModLoader v" MODLOADER_VERSION " | Parser hook: OFF";
            }
            g_ui.panel_footer(footer.c_str());

            g_ui.panel_frame_end(frame_state);
        }
        g_ui.imgui_end();
    } catch (...) {
        g_panel_open = false;
    }
}

struct LuaUiColumnsFrame {
    int count = 1;
    int index = 0;
    float start_x = 0.0f;
    float start_y = 0.0f;
    float col_w = 100.0f;
    float gap = 8.0f;
    float max_y = 0.0f;
    float saved_content_w = 280.0f;
};

struct LuaUiRenderContext {
    alignas(16) unsigned char frame_state[256]{};
    bool frame_begun = false;
    bool window_begun = false;
    bool is_hud = false;
    bool is_frameless = false;
    int theme_kind = 0;
    float font_sz = 16.0f;
    float content_w = 280.0f;
    float view_w = 1920.0f;
    float view_h = 1080.0f;
    float mouse_x = -1.0e6f;
    float mouse_y = -1.0e6f;
    bool mouse_down = false;
    bool mouse_clicked = false;
    int scroll_depth = 0;
    float saved_content_w[4]{};
    float scroll_clip_min_y[4]{};
    float scroll_clip_max_y[4]{};
    int card_depth = 0;
    int tab_view_depth = 0;
    int col_depth = 0;
    LuaUiColumnsFrame col_stack[2]{};
    float panel_min_x = 0.0f;
    float panel_min_y = 0.0f;
    float panel_max_x = 0.0f;
    float panel_max_y = 0.0f;
    bool has_last_item = false;
    float last_min_x = 0.0f;
    float last_min_y = 0.0f;
    float last_max_x = 0.0f;
    float last_max_y = 0.0f;
    std::string pending_tooltip;

    void set_last_item(float x0, float y0, float x1, float y1) {
        has_last_item = true;
        last_min_x = x0;
        last_min_y = y0;
        last_max_x = x1;
        last_max_y = y1;
        if (y1 > panel_max_y) panel_max_y = y1;
    }
};

bool g_prev_ui_mouse_down = false;
std::string g_active_slider_id;
std::string g_active_drag_id;
float g_drag_start_x = 0.0f;
double g_drag_start_val = 0.0;
std::string g_focused_input_id;
std::string g_listening_keybind_id;
std::string g_open_combobox_id;
std::string g_open_combobox_filter;
std::array<bool, 256> g_prev_vk_down{};
std::array<bool, 256> g_vk_pressed_frame{};
bool g_vk_shift_down = false;
bool g_vk_ctrl_down = false;
bool g_vk_alt_down = false;
uint32_t g_ui_blink_tick = 0;

MenuButton active_menu_button_fn() {
    return g_game_menu_button ? g_game_menu_button : g_ui.raw_menu_button;
}

bool lua_ui_begin_panel(void* user, const char* id, const char* title,
                        float x, float y, float width, bool hud, bool frameless,
                        uint8_t anchor, bool* open_inout) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    ctx->frame_begun = false;
    ctx->window_begun = false;
    ctx->is_hud = hud;
    ctx->is_frameless = (hud && frameless);
    ctx->font_sz = std::max(12.0f, g_ui.get_font_size());
    ctx->theme_kind = g_ui.panel_theme_kind();
    // Always respect the panel's configured width instead of get_content_region_avail(),
    // which expands to the full viewport width when AlwaysAutoResize is active.
    ctx->content_w = ctx->is_frameless
        ? std::clamp(width, 80.0f, 900.0f)
        : std::clamp(width, 180.0f, 900.0f);

    ImVec2 pos{x, y};
    ImVec2 pivot{0.0f, 0.0f};
    const float vw = ctx->view_w > 0.0f ? ctx->view_w : 1920.0f;
    const float vh = ctx->view_h > 0.0f ? ctx->view_h : 1080.0f;
    switch (static_cast<UiAnchor>(anchor)) {
    case UiAnchor::TopLeft:
        pos = {x, y}; pivot = {0.0f, 0.0f}; break;
    case UiAnchor::TopCenter:
        pos = {vw * 0.5f + x, y}; pivot = {0.5f, 0.0f}; break;
    case UiAnchor::TopRight:
        pos = {vw + x, y}; pivot = {1.0f, 0.0f}; break;
    case UiAnchor::BottomLeft:
        pos = {x, vh + y}; pivot = {0.0f, 1.0f}; break;
    case UiAnchor::BottomCenter:
        pos = {vw * 0.5f + x, vh + y}; pivot = {0.5f, 1.0f}; break;
    case UiAnchor::BottomRight:
        pos = {vw + x, vh + y}; pivot = {1.0f, 1.0f}; break;
    case UiAnchor::None:
    default:
        pos = {x, y}; pivot = {0.0f, 0.0f}; break;
    }
    const int cond = hud ? 1 : 4;  // ImGuiCond_Always : ImGuiCond_FirstUseEver
    if (g_ui.set_next_window_pos) g_ui.set_next_window_pos(&pos, cond, &pivot);

    // 0xE7 = NoTitleBar | NoResize | NoMove | NoCollapse | AlwaysAutoResize | NoBackground
    const int flags = hud ? 0xE7 : (0xE7 & ~4);
    const std::string win_name = std::string("##dtmod.") + (id ? id : "panel");
    ctx->window_begun = true;
    if (!g_ui.imgui_begin(win_name.c_str(), nullptr, flags)) {
        return false;
    }

    if (ctx->is_frameless) {
        const ImVec2 start_pos = unpack_vec2(g_ui.get_cursor_screen_pos());
        ctx->panel_min_x = start_pos.x;
        ctx->panel_min_y = start_pos.y;
        ctx->panel_max_x = start_pos.x + ctx->content_w;
        ctx->panel_max_y = start_pos.y;
        ctx->has_last_item = false;
        ctx->pending_tooltip.clear();
        return true;
    }

    std::memset(ctx->frame_state, 0, sizeof(ctx->frame_state));
    g_ui.panel_frame_begin(ctx->frame_state, ctx->theme_kind, hud ? 0.85f : 1.0f, false, false);
    ctx->frame_begun = true;

    const ImVec2 header_pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    ctx->panel_min_x = header_pos.x;
    ctx->panel_min_y = header_pos.y;
    ctx->panel_max_x = header_pos.x + ctx->content_w;
    ctx->panel_max_y = header_pos.y + ctx->font_sz * 2.0f;
    ctx->has_last_item = false;
    ctx->pending_tooltip.clear();
    g_ui.panel_header(title ? title : "MOD", ctx->content_w, hud ? "HUD" : "LUA", 0, ctx->font_sz * 1.15f, 4);
    const ImVec2 after_header = unpack_vec2(g_ui.get_cursor_screen_pos());
    if (!hud && open_inout && g_ui.close_button) {
        const ImVec2 close_pos{header_pos.x + ctx->content_w - ctx->font_sz * 1.35f, header_pos.y};
        g_ui.set_cursor_screen_pos(&close_pos);
        const std::string close_id = std::string("close##dtui.close.") + (id ? id : "panel");
        if (g_ui.close_button(close_id.c_str())) {
            *open_inout = false;
        }
        g_ui.set_cursor_screen_pos(&after_header);
        const ImVec2 zero_item{0.0f, 0.0f};
        g_ui.dummy(&zero_item);
    }
    return true;
}

void lua_ui_end_columns(void* user);
void lua_ui_end_card(void* user);
void lua_ui_end_tab_view(void* user);
bool lua_ui_begin_scroll(void* user, const char* id, float height);
void lua_ui_end_scroll(void* user);

void lua_ui_end_panel(void* user) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    while (ctx->col_depth > 0) lua_ui_end_columns(user);
    while (ctx->card_depth > 0) lua_ui_end_card(user);
    while (ctx->tab_view_depth > 0) lua_ui_end_tab_view(user);
    while (ctx->scroll_depth > 0) {
        --ctx->scroll_depth;
        ctx->content_w = ctx->saved_content_w[ctx->scroll_depth];
        if (g_ui.end_child) g_ui.end_child();
    }
    if (!ctx->is_hud && !ctx->pending_tooltip.empty() && g_ui.get_window_draw_list &&
        g_ui.add_rect_filled && g_ui.draw_text) {
        const ImVec2 end_cursor = unpack_vec2(g_ui.get_cursor_screen_pos());
        if (std::isfinite(end_cursor.y) && end_cursor.y > ctx->panel_max_y) {
            ctx->panel_max_y = end_cursor.y;
        }
        const float max_tip_w = std::max(120.0f, std::min(ctx->content_w - 8.0f, 320.0f));
        const float pad_x = std::max(7.0f, ctx->font_sz * 0.45f);
        const float pad_y = std::max(5.0f, ctx->font_sz * 0.30f);
        ImVec2 text_sz{max_tip_w - pad_x * 2.0f, ctx->font_sz};
        if (g_ui.measure_text) {
            const ImVec2 m = unpack_vec2(g_ui.measure_text(4, ctx->pending_tooltip.c_str(), max_tip_w - pad_x * 2.0f));
            if (std::isfinite(m.x) && std::isfinite(m.y)) text_sz = m;
        }
        const float box_w = std::min(max_tip_w, text_sz.x + pad_x * 2.0f);
        const float box_h = text_sz.y + pad_y * 2.0f;
        float tx = ctx->mouse_x + 12.0f;
        float ty = ctx->mouse_y + 14.0f;
        const float min_x = ctx->panel_min_x + 2.0f;
        const float max_x = std::max(min_x, ctx->panel_max_x - box_w - 2.0f);
        const float min_y = ctx->panel_min_y + 2.0f;
        const float max_y = std::max(min_y, ctx->panel_max_y - box_h - 2.0f);
        if (tx > max_x) tx = std::max(min_x, ctx->mouse_x - box_w - 10.0f);
        if (ty > max_y) ty = std::max(min_y, ctx->mouse_y - box_h - 10.0f);
        tx = std::clamp(tx, min_x, max_x);
        ty = std::clamp(ty, min_y, max_y);
        void* const draw_list = g_ui.get_window_draw_list();
        const ImVec2 bmin{tx, ty};
        const ImVec2 bmax{tx + box_w, ty + box_h};
        const ImVec2 imin{tx + 1.0f, ty + 1.0f};
        const ImVec2 imax{tx + box_w - 1.0f, ty + box_h - 1.0f};
        g_ui.add_rect_filled(draw_list, &bmin, &bmax, im_col32(180, 140, 62, 245), 5.0f, 0);
        g_ui.add_rect_filled(draw_list, &imin, &imax, im_col32(28, 33, 42, 246), 4.0f, 0);
        g_ui.draw_text(4, pack_vec2({tx + pad_x, ty + pad_y}),
                       ctx->pending_tooltip.c_str(), box_w - pad_x * 2.0f + 2.0f, im_col32(246, 241, 228, 255));
    }
    ctx->pending_tooltip.clear();
    ctx->has_last_item = false;
    if (ctx->frame_begun) {
        g_ui.panel_frame_end(ctx->frame_state);
        ctx->frame_begun = false;
    }
    if (ctx->window_begun) {
        g_ui.imgui_end();
        ctx->window_begun = false;
    }
}

void lua_ui_text(void* user, const char* text, uint32_t rgba) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!text) return;
    const ImVec2 p0 = unpack_vec2(g_ui.get_cursor_screen_pos());
    draw_wrapped_line(4, text, ctx->content_w, rgba, ctx->font_sz * 0.22f);
    const ImVec2 p1 = unpack_vec2(g_ui.get_cursor_screen_pos());
    ctx->set_last_item(p0.x, p0.y, p0.x + ctx->content_w, std::max(p1.y, p0.y + ctx->font_sz));
}

void lua_ui_header(void* user, const char* text) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!text) return;
    const ImVec2 p0 = unpack_vec2(g_ui.get_cursor_screen_pos());
    draw_wrapped_line(2, text, ctx->content_w, im_col32(22, 26, 33), ctx->font_sz * 0.28f);
    const ImVec2 p1 = unpack_vec2(g_ui.get_cursor_screen_pos());
    ctx->set_last_item(p0.x, p0.y, p0.x + ctx->content_w, std::max(p1.y, p0.y + ctx->font_sz * 1.15f));
}

float estimate_button_width(const LuaUiRenderContext* ctx, const char* id_label, float scale) {
    if (!id_label) return ctx->font_sz * 3.0f;
    std::string vis(id_label);
    const size_t hash = vis.find("##");
    if (hash != std::string::npos) vis.resize(hash);
    if (g_ui.measure_text && !vis.empty()) {
        const ImVec2 m = unpack_vec2(g_ui.measure_text(4, vis.c_str(), ctx->content_w));
        if (std::isfinite(m.x) && m.x > 0.0f) {
            return std::min(ctx->content_w, m.x * scale + ctx->font_sz * 1.45f);
        }
    }
    return std::min(ctx->content_w, std::max(ctx->font_sz * 2.2f, vis.size() * ctx->font_sz * 0.55f * scale + 16.0f));
}

bool lua_ui_button(void* user, const char* id_label, bool active) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    MenuButton fn = active_menu_button_fn();
    if (!fn || !id_label) return false;
    const ImVec2 p0 = unpack_vec2(g_ui.get_cursor_screen_pos());
    const bool clicked = fn(id_label, ctx->theme_kind, active, 0.86f, nullptr);
    const ImVec2 p1 = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float w = estimate_button_width(ctx, id_label, 0.86f);
    const float h = std::max(ctx->font_sz * 1.45f, p1.y - p0.y);
    ctx->set_last_item(p0.x, p0.y, p0.x + w, p0.y + h);
    return clicked;
}

bool lua_ui_small_button(void* user, const char* id_label, bool active) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    MenuButton fn = active_menu_button_fn();
    if (!fn || !id_label) return false;
    const ImVec2 p0 = unpack_vec2(g_ui.get_cursor_screen_pos());
    const bool clicked = fn(id_label, ctx->theme_kind, active, 0.72f, nullptr);
    const ImVec2 p1 = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float w = estimate_button_width(ctx, id_label, 0.72f);
    const float h = std::max(ctx->font_sz * 1.25f, p1.y - p0.y);
    ctx->set_last_item(p0.x, p0.y, p0.x + w, p0.y + h);
    return clicked;
}

void lua_ui_progress_colored(void* user, float fraction, const char* label, uint32_t fill_rgba) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (label && *label) {
        draw_wrapped_line(4, label, ctx->content_w, im_col32(28, 33, 41), ctx->font_sz * 0.14f);
    }
    void* const draw_list = g_ui.get_window_draw_list();
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float bar_h = std::max(8.0f, ctx->font_sz * 0.55f);
    const ImVec2 bg_min{pos.x, pos.y};
    const ImVec2 bg_max{pos.x + ctx->content_w, pos.y + bar_h};
    g_ui.add_rect_filled(draw_list, &bg_min, &bg_max, im_col32(42, 48, 58, 200), 4.0f, 0);
    const float clamped = std::clamp(fraction, 0.0f, 1.0f);
    if (clamped > 0.001f) {
        const ImVec2 fill_max{pos.x + ctx->content_w * clamped, pos.y + bar_h};
        g_ui.add_rect_filled(draw_list, &bg_min, &fill_max, fill_rgba, 4.0f, 0);
    }
    const ImVec2 step{ctx->content_w, bar_h + ctx->font_sz * 0.30f};
    g_ui.dummy(&step);
    ctx->set_last_item(bg_min.x, bg_min.y, bg_max.x, bg_max.y);
}

void lua_ui_progress(void* user, float fraction, const char* label) {
    lua_ui_progress_colored(user, fraction, label, im_col32(34, 148, 86, 240));
}

bool lua_ui_slider_track(void* user, const char* id_key, float* fraction_inout,
                         const char* label, const char* value_text) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!fraction_inout || !id_key) return false;
    const float track_w = std::max(80.0f, ctx->content_w);
    const ImVec2 head_pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    float head_h = ctx->font_sz;
    if (value_text && *value_text && g_ui.measure_text && g_ui.draw_text) {
        const ImVec2 val_sz = unpack_vec2(g_ui.measure_text(4, value_text, track_w * 0.55f));
        const float val_w = std::isfinite(val_sz.x) ? std::clamp(val_sz.x, 12.0f, track_w * 0.55f) : 48.0f;
        const float lbl_w = std::max(40.0f, track_w - val_w - 8.0f);
        if (label && *label) {
            const ImVec2 lbl_sz = unpack_vec2(g_ui.measure_text(4, label, lbl_w));
            g_ui.draw_text(4, pack_vec2(head_pos), label, lbl_w, im_col32(28, 33, 41));
            if (std::isfinite(lbl_sz.y)) head_h = std::max(head_h, lbl_sz.y);
        }
        g_ui.draw_text(4, pack_vec2({head_pos.x + track_w - val_w, head_pos.y}),
                       value_text, val_w + 4.0f, im_col32(22, 92, 54));
        if (std::isfinite(val_sz.y)) head_h = std::max(head_h, val_sz.y);
        const ImVec2 head_step{track_w, head_h + ctx->font_sz * 0.14f};
        g_ui.dummy(&head_step);
    } else if (label && *label) {
        draw_wrapped_line(4, label, track_w, im_col32(28, 33, 41), ctx->font_sz * 0.14f);
    }

    void* const draw_list = g_ui.get_window_draw_list();
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float bar_h = std::max(12.0f, ctx->font_sz * 0.72f);
    const ImVec2 bg_min{pos.x, pos.y};
    const ImVec2 bg_max{pos.x + track_w, pos.y + bar_h};

    bool changed = false;
    const bool hovered = !ctx->is_hud &&
        ctx->mouse_x >= bg_min.x - 4.0f && ctx->mouse_x <= bg_max.x + 4.0f &&
        ctx->mouse_y >= bg_min.y - 4.0f && ctx->mouse_y <= bg_max.y + 4.0f;
    if (hovered && ctx->mouse_clicked) {
        g_active_slider_id = id_key;
    }
    const bool dragging = !ctx->is_hud && ctx->mouse_down && g_active_slider_id == id_key;
    if (dragging) {
        const float next_frac = std::clamp((ctx->mouse_x - bg_min.x) / track_w, 0.0f, 1.0f);
        if (std::fabs(next_frac - *fraction_inout) > 1e-5f) {
            *fraction_inout = next_frac;
            changed = true;
        }
    }

    const float clamped = std::clamp(*fraction_inout, 0.0f, 1.0f);
    const uint32_t bg_col = hovered || dragging ? im_col32(52, 60, 72, 225) : im_col32(42, 48, 58, 200);
    const uint32_t fill_col = dragging ? im_col32(196, 128, 22, 245) : im_col32(34, 148, 86, 240);
    g_ui.add_rect_filled(draw_list, &bg_min, &bg_max, bg_col, 5.0f, 0);
    if (clamped > 0.001f) {
        const ImVec2 fill_max{pos.x + track_w * clamped, pos.y + bar_h};
        g_ui.add_rect_filled(draw_list, &bg_min, &fill_max, fill_col, 5.0f, 0);
    }
    const float knob_w = std::max(8.0f, bar_h * 0.72f);
    const float knob_x = std::clamp(pos.x + track_w * clamped - knob_w * 0.5f, pos.x, pos.x + track_w - knob_w);
    const ImVec2 knob_min{knob_x, pos.y - 1.5f};
    const ImVec2 knob_max{knob_x + knob_w, pos.y + bar_h + 1.5f};
    g_ui.add_rect_filled(draw_list, &knob_min, &knob_max, im_col32(246, 241, 228, 255), 3.0f, 0);

    const ImVec2 step{track_w, bar_h + ctx->font_sz * 0.24f};
    g_ui.dummy(&step);
    ctx->set_last_item(head_pos.x, head_pos.y, bg_max.x, bg_max.y);
    return changed;
}

void lua_ui_row(void* user, const char* label, const char* value, uint32_t value_rgba) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!label && !value) return;
    const float w = std::max(100.0f, ctx->content_w);
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    float row_h = ctx->font_sz;
    float val_w = 0.0f;
    if (value && *value && g_ui.measure_text) {
        const ImVec2 vsz = unpack_vec2(g_ui.measure_text(4, value, w * 0.62f));
        val_w = std::isfinite(vsz.x) ? std::clamp(vsz.x, 10.0f, w * 0.62f) : 48.0f;
        if (std::isfinite(vsz.y)) row_h = std::max(row_h, vsz.y);
    }
    const float lbl_w = std::max(40.0f, w - val_w - 8.0f);
    if (label && *label && g_ui.draw_text) {
        if (g_ui.measure_text) {
            const ImVec2 lsz = unpack_vec2(g_ui.measure_text(4, label, lbl_w));
            if (std::isfinite(lsz.y)) row_h = std::max(row_h, lsz.y);
        }
        g_ui.draw_text(4, pack_vec2(pos), label, lbl_w, im_col32(74, 80, 90));
    }
    if (value && *value && g_ui.draw_text) {
        g_ui.draw_text(4, pack_vec2({pos.x + w - val_w, pos.y}), value, val_w + 4.0f, value_rgba);
    }
    const ImVec2 step{w, row_h + ctx->font_sz * 0.20f};
    g_ui.dummy(&step);
    ctx->set_last_item(pos.x, pos.y, pos.x + w, pos.y + row_h);
}

void lua_ui_badge(void* user, const char* text, uint32_t bg_rgba, uint32_t fg_rgba) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!text || !*text || !g_ui.get_window_draw_list || !g_ui.add_rect_filled) return;
    void* const draw_list = g_ui.get_window_draw_list();
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float pad_x = std::max(6.0f, ctx->font_sz * 0.42f);
    const float pad_y = std::max(2.0f, ctx->font_sz * 0.14f);
    ImVec2 tsz{ctx->font_sz * 2.5f, ctx->font_sz};
    if (g_ui.measure_text) {
        const ImVec2 measured = unpack_vec2(g_ui.measure_text(4, text, ctx->content_w));
        if (std::isfinite(measured.x) && std::isfinite(measured.y)) tsz = measured;
    }
    const float pill_w = std::min(ctx->content_w, tsz.x + pad_x * 2.0f);
    const float pill_h = tsz.y + pad_y * 2.0f;
    const ImVec2 pmin{pos.x, pos.y};
    const ImVec2 pmax{pos.x + pill_w, pos.y + pill_h};
    g_ui.add_rect_filled(draw_list, &pmin, &pmax, bg_rgba, 4.0f, 0);
    if (g_ui.draw_text) {
        g_ui.draw_text(4, pack_vec2({pos.x + pad_x, pos.y + pad_y}), text, pill_w - pad_x, fg_rgba);
    }
    const ImVec2 step{pill_w, pill_h + ctx->font_sz * 0.14f};
    g_ui.dummy(&step);
    ctx->set_last_item(pmin.x, pmin.y, pmax.x, pmax.y);
}

void lua_ui_banner(void* user, const char* message, int kind) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!message || !*message || !g_ui.get_window_draw_list || !g_ui.add_rect_filled) return;
    void* const draw_list = g_ui.get_window_draw_list();
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float w = std::max(100.0f, ctx->content_w);
    const float accent_w = 4.0f;
    const float pad_x = std::max(6.0f, ctx->font_sz * 0.45f);
    const float pad_y = std::max(4.0f, ctx->font_sz * 0.28f);
    const float text_w = std::max(60.0f, w - accent_w - pad_x * 2.0f);
    float text_h = ctx->font_sz;
    if (g_ui.measure_text) {
        const ImVec2 m = unpack_vec2(g_ui.measure_text(4, message, text_w));
        if (std::isfinite(m.y)) text_h = std::max(text_h, m.y);
    }
    const float box_h = text_h + pad_y * 2.0f;
    uint32_t accent = im_col32(46, 98, 152, 240);
    uint32_t tint = im_col32(226, 232, 240, 215);
    if (kind == 1) { accent = im_col32(26, 138, 76, 245); tint = im_col32(220, 238, 224, 215); }
    else if (kind == 2) { accent = im_col32(190, 120, 18, 245); tint = im_col32(244, 234, 210, 220); }
    else if (kind == 3) { accent = im_col32(186, 40, 44, 245); tint = im_col32(244, 222, 222, 220); }
    const ImVec2 bmin{pos.x, pos.y};
    const ImVec2 bmax{pos.x + w, pos.y + box_h};
    const ImVec2 amax{pos.x + accent_w, pos.y + box_h};
    g_ui.add_rect_filled(draw_list, &bmin, &bmax, tint, 4.0f, 0);
    g_ui.add_rect_filled(draw_list, &bmin, &amax, accent, 2.0f, 0);
    if (g_ui.draw_text) {
        g_ui.draw_text(4, pack_vec2({pos.x + accent_w + pad_x * 0.8f, pos.y + pad_y}),
                       message, text_w, im_col32(24, 28, 36));
    }
    const ImVec2 step{w, box_h + ctx->font_sz * 0.24f};
    g_ui.dummy(&step);
    ctx->set_last_item(bmin.x, bmin.y, bmax.x, bmax.y);
}

void lua_ui_color_swatch(void* user, const char* label, uint32_t rgba, float size) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!g_ui.get_window_draw_list || !g_ui.add_rect_filled) return;
    void* const draw_list = g_ui.get_window_draw_list();
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float sw = std::clamp(size > 0.0f ? size : ctx->font_sz * 1.25f, 10.0f, 64.0f);
    const ImVec2 bmin{pos.x, pos.y};
    const ImVec2 bmax{pos.x + sw, pos.y + sw};
    const ImVec2 imin{pos.x + 1.5f, pos.y + 1.5f};
    const ImVec2 imax{pos.x + sw - 1.5f, pos.y + sw - 1.5f};
    g_ui.add_rect_filled(draw_list, &bmin, &bmax, im_col32(30, 34, 42, 235), 4.0f, 0);
    g_ui.add_rect_filled(draw_list, &imin, &imax, rgba, 3.0f, 0);
    float total_w = sw;
    float total_h = sw;
    if (label && *label && g_ui.draw_text) {
        const float text_x = pos.x + sw + 8.0f;
        const float text_w = std::max(40.0f, ctx->content_w - sw - 8.0f);
        float text_y = pos.y + std::max(0.0f, (sw - ctx->font_sz) * 0.5f);
        if (g_ui.measure_text) {
            const ImVec2 m = unpack_vec2(g_ui.measure_text(4, label, text_w));
            if (std::isfinite(m.y)) {
                total_h = std::max(total_h, m.y);
                text_y = pos.y + std::max(0.0f, (total_h - m.y) * 0.5f);
            }
            if (std::isfinite(m.x)) total_w = std::min(ctx->content_w, sw + 8.0f + m.x);
        } else {
            total_w = ctx->content_w;
        }
        g_ui.draw_text(4, pack_vec2({text_x, text_y}), label, text_w, im_col32(28, 33, 41));
    }
    const ImVec2 step{total_w, total_h + ctx->font_sz * 0.22f};
    g_ui.dummy(&step);
    ctx->set_last_item(pos.x, pos.y, pos.x + total_w, pos.y + total_h);
}

bool lua_ui_is_hovered(void* user) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || ctx->is_hud || !ctx->has_last_item) return false;
    return ctx->mouse_x >= ctx->last_min_x - 2.0f && ctx->mouse_x <= ctx->last_max_x + 2.0f &&
        ctx->mouse_y >= ctx->last_min_y - 2.0f && ctx->mouse_y <= ctx->last_max_y + 2.0f;
}

void lua_ui_tooltip(void* user, const char* text) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || !text || !*text) return;
    if (lua_ui_is_hovered(user)) {
        ctx->pending_tooltip = text;
    }
}

bool lua_ui_selectable(void* user, const char* label, bool selected,
                       const char* right_text, uint32_t right_rgba) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || !label || !g_ui.get_window_draw_list || !g_ui.add_rect_filled) return false;
    void* const draw_list = g_ui.get_window_draw_list();
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float w = std::max(80.0f, ctx->content_w);
    const float pad_x = std::max(7.0f, ctx->font_sz * 0.44f);
    const float pad_y = std::max(3.0f, ctx->font_sz * 0.22f);
    const float row_h = std::max(ctx->font_sz + pad_y * 2.0f, 20.0f);
    const ImVec2 bmin{pos.x, pos.y};
    const ImVec2 bmax{pos.x + w, pos.y + row_h};
    bool in_scroll_clip = true;
    if (ctx->scroll_depth > 0) {
        const float cmin = ctx->scroll_clip_min_y[ctx->scroll_depth - 1];
        const float cmax = ctx->scroll_clip_max_y[ctx->scroll_depth - 1];
        in_scroll_clip = ctx->mouse_y >= cmin && ctx->mouse_y <= cmax;
    }
    const bool hovered = !ctx->is_hud && in_scroll_clip &&
        ctx->mouse_x >= bmin.x && ctx->mouse_x <= bmax.x &&
        ctx->mouse_y >= bmin.y && ctx->mouse_y <= bmax.y;
    const bool clicked = hovered && ctx->mouse_clicked;

    uint32_t bg = im_col32(236, 232, 222, 140);
    if (selected && hovered) bg = im_col32(52, 84, 118, 240);
    else if (selected) bg = im_col32(42, 70, 102, 230);
    else if (hovered) bg = im_col32(214, 218, 224, 215);
    g_ui.add_rect_filled(draw_list, &bmin, &bmax, bg, 4.0f, 0);
    if (selected) {
        const ImVec2 amax{pos.x + 3.5f, pos.y + row_h};
        g_ui.add_rect_filled(draw_list, &bmin, &amax, im_col32(232, 182, 72, 255), 2.0f, 0);
    }

    float right_w = 0.0f;
    if (right_text && *right_text && g_ui.measure_text) {
        const ImVec2 m = unpack_vec2(g_ui.measure_text(4, right_text, w * 0.45f));
        if (std::isfinite(m.x)) right_w = std::clamp(m.x, 8.0f, w * 0.45f);
    }
    const float text_y = pos.y + std::max(1.0f, (row_h - ctx->font_sz) * 0.5f);
    const uint32_t main_col = selected ? im_col32(246, 242, 232, 255) : im_col32(26, 31, 40, 255);
    if (g_ui.draw_text) {
        const float lbl_w = std::max(32.0f, w - pad_x * 2.0f - (right_w > 0.0f ? right_w + 8.0f : 0.0f));
        g_ui.draw_text(4, pack_vec2({pos.x + pad_x + (selected ? 3.0f : 0.0f), text_y}),
                       label, lbl_w, main_col);
        if (right_text && *right_text) {
            const uint32_t rcol = selected ? im_col32(234, 224, 194, 245)
                                           : (right_rgba ? right_rgba : im_col32(84, 92, 104, 255));
            g_ui.draw_text(4, pack_vec2({pos.x + w - pad_x - right_w, text_y}),
                           right_text, right_w + 4.0f, rcol);
        }
    }
    const ImVec2 step{w, row_h + 3.0f};
    g_ui.dummy(&step);
    ctx->set_last_item(bmin.x, bmin.y, bmax.x, bmax.y);
    return clicked;
}

int lua_ui_segmented(void* user, const char* const* items, int count, int selected) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || !items || count <= 0 || !g_ui.get_window_draw_list || !g_ui.add_rect_filled) return -1;
    void* const draw_list = g_ui.get_window_draw_list();
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float w = std::max(80.0f, ctx->content_w);
    const float h = std::max(ctx->font_sz * 1.48f, 23.0f);
    const ImVec2 outer_min{pos.x, pos.y};
    const ImVec2 outer_max{pos.x + w, pos.y + h};
    g_ui.add_rect_filled(draw_list, &outer_min, &outer_max, im_col32(50, 56, 66, 215), 5.0f, 0);

    const float pad = 2.0f;
    const float inner_w = std::max(20.0f, w - pad * 2.0f);
    const float seg_w = inner_w / static_cast<float>(count);
    int clicked_idx = -1;
    for (int i = 0; i < count; ++i) {
        const float sx0 = pos.x + pad + seg_w * static_cast<float>(i);
        const float sx1 = sx0 + seg_w - (i + 1 < count ? 1.5f : 0.0f);
        const ImVec2 smin{sx0, pos.y + pad};
        const ImVec2 smax{sx1, pos.y + h - pad};
        const bool is_sel = (i == selected);
        const bool hov = !ctx->is_hud &&
            ctx->mouse_x >= smin.x && ctx->mouse_x <= smax.x &&
            ctx->mouse_y >= smin.y && ctx->mouse_y <= smax.y;
        if (hov && ctx->mouse_clicked) clicked_idx = i;
        if (is_sel) {
            g_ui.add_rect_filled(draw_list, &smin, &smax, im_col32(34, 134, 82, 248), 4.0f, 0);
        } else if (hov) {
            g_ui.add_rect_filled(draw_list, &smin, &smax, im_col32(78, 86, 100, 220), 4.0f, 0);
        }
        const char* txt = items[i] ? items[i] : "";
        if (g_ui.draw_text && *txt) {
            float tw = seg_w - 6.0f;
            if (g_ui.measure_text) {
                const ImVec2 m = unpack_vec2(g_ui.measure_text(4, txt, seg_w - 4.0f));
                if (std::isfinite(m.x)) tw = std::min(seg_w - 4.0f, m.x);
            }
            const float tx = sx0 + std::max(2.0f, ((sx1 - sx0) - tw) * 0.5f);
            const float ty = pos.y + std::max(1.0f, (h - ctx->font_sz) * 0.5f);
            g_ui.draw_text(4, pack_vec2({tx, ty}), txt, seg_w - 2.0f,
                           is_sel ? im_col32(250, 248, 242, 255) : im_col32(224, 226, 232, 240));
        }
    }
    const ImVec2 step{w, h + ctx->font_sz * 0.24f};
    g_ui.dummy(&step);
    ctx->set_last_item(outer_min.x, outer_min.y, outer_max.x, outer_max.y);
    return clicked_idx;
}

bool lua_ui_drag_number(void* user, const char* id_key, const char* label, double* value_inout,
                        double speed, double min_v, double max_v, const char* formatted_value) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || !id_key || !value_inout || !g_ui.get_window_draw_list || !g_ui.add_rect_filled) return false;
    void* const draw_list = g_ui.get_window_draw_list();
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float w = std::max(100.0f, ctx->content_w);
    const float h = std::max(ctx->font_sz * 1.45f, 22.0f);
    const float lbl_w = (label && *label) ? std::clamp(w * 0.48f, 52.0f, w - 72.0f) : 0.0f;
    const float box_x = pos.x + lbl_w;
    const float box_w = std::max(60.0f, w - lbl_w);
    const ImVec2 bmin{box_x, pos.y};
    const ImVec2 bmax{box_x + box_w, pos.y + h};
    const bool hovered = !ctx->is_hud &&
        ctx->mouse_x >= bmin.x && ctx->mouse_x <= bmax.x &&
        ctx->mouse_y >= bmin.y && ctx->mouse_y <= bmax.y;

    bool changed = false;
    const float edge_w = std::min(18.0f, box_w * 0.2f);
    if (hovered && ctx->mouse_clicked) {
        if (ctx->mouse_x <= bmin.x + edge_w) {
            const double next = std::clamp(*value_inout - speed, min_v, max_v);
            if (std::fabs(next - *value_inout) > 1e-9) { *value_inout = next; changed = true; }
        } else if (ctx->mouse_x >= bmax.x - edge_w) {
            const double next = std::clamp(*value_inout + speed, min_v, max_v);
            if (std::fabs(next - *value_inout) > 1e-9) { *value_inout = next; changed = true; }
        } else {
            g_active_drag_id = id_key;
            g_drag_start_x = ctx->mouse_x;
            g_drag_start_val = *value_inout;
        }
    }
    const bool dragging = !ctx->is_hud && ctx->mouse_down && g_active_drag_id == id_key;
    if (dragging) {
        const double mult = g_vk_shift_down ? 0.25 : (g_vk_ctrl_down ? 4.0 : 1.0);
        const double delta = static_cast<double>(ctx->mouse_x - g_drag_start_x) * (speed * 0.25 * mult);
        const double next = std::clamp(g_drag_start_val + delta, min_v, max_v);
        if (std::fabs(next - *value_inout) > 1e-9) {
            *value_inout = next;
            changed = true;
        }
    }

    if (label && *label && g_ui.draw_text) {
        const float ty = pos.y + std::max(1.0f, (h - ctx->font_sz) * 0.5f);
        g_ui.draw_text(4, pack_vec2({pos.x, ty}), label, lbl_w - 6.0f, im_col32(42, 48, 58, 255));
    }
    const uint32_t bg = dragging ? im_col32(42, 74, 108, 240)
                                 : (hovered ? im_col32(58, 66, 78, 232) : im_col32(44, 50, 60, 222));
    g_ui.add_rect_filled(draw_list, &bmin, &bmax, bg, 4.0f, 0);
    if (g_ui.draw_text) {
        const float ty = pos.y + std::max(1.0f, (h - ctx->font_sz) * 0.5f);
        g_ui.draw_text(4, pack_vec2({box_x + 5.0f, ty}), "<", 12.0f, im_col32(190, 198, 210, 210));
        g_ui.draw_text(4, pack_vec2({box_x + box_w - 13.0f, ty}), ">", 12.0f, im_col32(190, 198, 210, 210));
        const char* val_txt = formatted_value ? formatted_value : "";
        float tw = box_w - 30.0f;
        if (g_ui.measure_text && *val_txt) {
            const ImVec2 m = unpack_vec2(g_ui.measure_text(4, val_txt, box_w - 28.0f));
            if (std::isfinite(m.x)) tw = std::min(box_w - 28.0f, m.x);
        }
        g_ui.draw_text(4, pack_vec2({box_x + (box_w - tw) * 0.5f, ty}),
                       val_txt, box_w - 26.0f, im_col32(246, 242, 232, 255));
    }
    const ImVec2 step{w, h + ctx->font_sz * 0.22f};
    g_ui.dummy(&step);
    ctx->set_last_item(pos.x, pos.y, bmax.x, bmax.y);
    return changed;
}

char vk_to_ascii_char(int vk, bool shift) {
    if (vk >= 'A' && vk <= 'Z') return static_cast<char>(shift ? vk : (vk - 'A' + 'a'));
    if (vk >= '0' && vk <= '9') {
        static constexpr char kShiftDigits[] = ")!@#$%^&*(";
        return shift ? kShiftDigits[vk - '0'] : static_cast<char>(vk);
    }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return static_cast<char>('0' + (vk - VK_NUMPAD0));
    switch (vk) {
    case VK_SPACE: return ' ';
    case VK_OEM_MINUS: return shift ? '_' : '-';
    case VK_OEM_PLUS: return shift ? '+' : '=';
    case VK_OEM_PERIOD: case VK_DECIMAL: return '.';
    case VK_OEM_COMMA: return ',';
    case VK_OEM_2: return shift ? '?' : '/';
    case VK_OEM_1: return shift ? ':' : ';';
    default: return 0;
    }
}

const char* vk_to_keybind_name(int vk) {
    if (vk >= 'A' && vk <= 'Z') {
        static char letters[26][2];
        static bool init = false;
        if (!init) {
            for (int i = 0; i < 26; ++i) { letters[i][0] = static_cast<char>('A' + i); letters[i][1] = 0; }
            init = true;
        }
        return letters[vk - 'A'];
    }
    if (vk >= '0' && vk <= '9') {
        static char digits[10][2];
        static bool init = false;
        if (!init) {
            for (int i = 0; i < 10; ++i) { digits[i][0] = static_cast<char>('0' + i); digits[i][1] = 0; }
            init = true;
        }
        return digits[vk - '0'];
    }
    if (vk >= VK_F1 && vk <= VK_F12) {
        static const char* kFKeys[] = {"F1","F2","F3","F4","F5","F6","F7","F8","F9","F10","F11","F12"};
        return kFKeys[vk - VK_F1];
    }
    switch (vk) {
    case VK_INSERT: return "Insert";
    case VK_DELETE: return "Delete";
    case VK_HOME: return "Home";
    case VK_END: return "End";
    case VK_PRIOR: return "PageUp";
    case VK_NEXT: return "PageDown";
    case VK_TAB: return "Tab";
    default: return nullptr;
    }
}

int lua_ui_input_text(void* user, const char* id_key, const char* label,
                      std::string& text_inout, size_t max_len) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || !id_key || !g_ui.get_window_draw_list || !g_ui.add_rect_filled) return 0;
    void* const draw_list = g_ui.get_window_draw_list();
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float w = std::max(100.0f, ctx->content_w);
    const float h = std::max(ctx->font_sz * 1.50f, 23.0f);
    const float lbl_w = (label && *label) ? std::clamp(w * 0.38f, 44.0f, w - 80.0f) : 0.0f;
    const float box_x = pos.x + lbl_w;
    const float box_w = std::max(72.0f, w - lbl_w);
    const ImVec2 bmin{box_x, pos.y};
    const ImVec2 bmax{box_x + box_w, pos.y + h};
    const bool hovered = !ctx->is_hud &&
        ctx->mouse_x >= bmin.x && ctx->mouse_x <= bmax.x &&
        ctx->mouse_y >= bmin.y && ctx->mouse_y <= bmax.y;

    bool focused = (g_focused_input_id == id_key);
    if (!ctx->is_hud && ctx->mouse_clicked) {
        if (hovered) {
            g_focused_input_id = id_key;
            g_listening_keybind_id.clear();
            focused = true;
        } else if (focused) {
            g_focused_input_id.clear();
            focused = false;
        }
    }

    int flags = 0;
    if (focused) {
        if (g_vk_pressed_frame[VK_ESCAPE]) {
            g_focused_input_id.clear();
            focused = false;
        } else if (g_vk_pressed_frame[VK_RETURN]) {
            g_focused_input_id.clear();
            focused = false;
            flags |= 2;
        } else {
            if (g_vk_pressed_frame[VK_BACK] && !text_inout.empty()) {
                text_inout.pop_back();
                flags |= 1;
            }
            if (g_vk_pressed_frame[VK_DELETE] && g_vk_ctrl_down && !text_inout.empty()) {
                text_inout.clear();
                flags |= 1;
            }
            for (int vk = 0x20; vk < 0xDF; ++vk) {
                if (!g_vk_pressed_frame[vk]) continue;
                if (g_vk_ctrl_down || g_vk_alt_down) continue;
                const char ch = vk_to_ascii_char(vk, g_vk_shift_down);
                if (ch && text_inout.size() < max_len) {
                    text_inout.push_back(ch);
                    flags |= 1;
                }
            }
        }
    }

    if (label && *label && g_ui.draw_text) {
        const float ty = pos.y + std::max(1.0f, (h - ctx->font_sz) * 0.5f);
        g_ui.draw_text(4, pack_vec2({pos.x, ty}), label, lbl_w - 6.0f, im_col32(42, 48, 58, 255));
    }
    const ImVec2 imin{box_x + 1.2f, pos.y + 1.2f};
    const ImVec2 imax{box_x + box_w - 1.2f, pos.y + h - 1.2f};
    g_ui.add_rect_filled(draw_list, &bmin, &bmax,
                         focused ? im_col32(218, 162, 54, 250) : im_col32(90, 98, 110, 215), 4.0f, 0);
    g_ui.add_rect_filled(draw_list, &imin, &imax,
                         focused ? im_col32(252, 250, 245, 255) : im_col32(242, 238, 228, 245), 3.0f, 0);
    if (g_ui.draw_text) {
        std::string display = text_inout;
        if (focused && ((g_ui_blink_tick / 25) % 2 == 0)) display.push_back('|');
        const bool empty_hint = display.empty() && !focused;
        const float ty = pos.y + std::max(1.0f, (h - ctx->font_sz) * 0.5f);
        g_ui.draw_text(4, pack_vec2({box_x + 6.0f, ty}),
                       empty_hint ? "Click to type..." : display.c_str(),
                       box_w - 10.0f,
                       empty_hint ? im_col32(130, 136, 146, 220) : im_col32(22, 26, 34, 255));
    }
    const ImVec2 step{w, h + ctx->font_sz * 0.22f};
    g_ui.dummy(&step);
    ctx->set_last_item(pos.x, pos.y, bmax.x, bmax.y);
    return flags;
}

bool lua_ui_keybind(void* user, const char* id_key, const char* label, std::string& combo_inout) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || !id_key || !g_ui.get_window_draw_list || !g_ui.add_rect_filled) return false;
    void* const draw_list = g_ui.get_window_draw_list();
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float w = std::max(100.0f, ctx->content_w);
    const float h = std::max(ctx->font_sz * 1.48f, 22.0f);
    const float lbl_w = (label && *label) ? std::clamp(w * 0.48f, 52.0f, w - 90.0f) : 0.0f;
    const float box_x = pos.x + lbl_w;
    const float box_w = std::max(84.0f, w - lbl_w);
    const ImVec2 bmin{box_x, pos.y};
    const ImVec2 bmax{box_x + box_w, pos.y + h};
    const bool hovered = !ctx->is_hud &&
        ctx->mouse_x >= bmin.x && ctx->mouse_x <= bmax.x &&
        ctx->mouse_y >= bmin.y && ctx->mouse_y <= bmax.y;

    bool listening = (g_listening_keybind_id == id_key);
    if (!ctx->is_hud && ctx->mouse_clicked) {
        if (hovered) {
            listening = !listening;
            g_listening_keybind_id = listening ? id_key : "";
            if (listening) g_focused_input_id.clear();
        } else if (listening) {
            g_listening_keybind_id.clear();
            listening = false;
        }
    }

    bool changed = false;
    if (listening) {
        if (g_vk_pressed_frame[VK_ESCAPE] || g_vk_pressed_frame[VK_BACK]) {
            if (!combo_inout.empty()) { combo_inout.clear(); changed = true; }
            g_listening_keybind_id.clear();
            listening = false;
        } else {
            for (int vk = 0x08; vk < 0x88; ++vk) {
                if (!g_vk_pressed_frame[vk]) continue;
                if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
                    vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
                    vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU) continue;
                const char* key_name = vk_to_keybind_name(vk);
                if (!key_name) continue;
                std::string next;
                if (g_vk_ctrl_down) next += "Ctrl+";
                if (g_vk_alt_down) next += "Alt+";
                if (g_vk_shift_down) next += "Shift+";
                next += key_name;
                if (next != combo_inout) { combo_inout = next; changed = true; }
                g_listening_keybind_id.clear();
                listening = false;
                break;
            }
        }
    }

    if (label && *label && g_ui.draw_text) {
        const float ty = pos.y + std::max(1.0f, (h - ctx->font_sz) * 0.5f);
        g_ui.draw_text(4, pack_vec2({pos.x, ty}), label, lbl_w - 6.0f, im_col32(42, 48, 58, 255));
    }
    const uint32_t bg = listening ? im_col32(182, 114, 24, 245)
                                  : (hovered ? im_col32(62, 72, 86, 232) : im_col32(44, 52, 64, 222));
    g_ui.add_rect_filled(draw_list, &bmin, &bmax, bg, 4.0f, 0);
    if (g_ui.draw_text) {
        const std::string display = listening ? "Press key (Esc=Off)..."
                                              : (combo_inout.empty() ? "Off" : combo_inout);
        float tw = box_w - 10.0f;
        if (g_ui.measure_text) {
            const ImVec2 m = unpack_vec2(g_ui.measure_text(4, display.c_str(), box_w - 8.0f));
            if (std::isfinite(m.x)) tw = std::min(box_w - 8.0f, m.x);
        }
        const float ty = pos.y + std::max(1.0f, (h - ctx->font_sz) * 0.5f);
        g_ui.draw_text(4, pack_vec2({box_x + (box_w - tw) * 0.5f, ty}),
                       display.c_str(), box_w - 6.0f, im_col32(248, 244, 234, 255));
    }
    const ImVec2 step{w, h + ctx->font_sz * 0.22f};
    g_ui.dummy(&step);
    ctx->set_last_item(pos.x, pos.y, bmax.x, bmax.y);
    return changed;
}

int lua_ui_table(void* user, const char* id_key, const char* const* headers, int col_count,
                 const float* col_weights, const char* const* cells, int row_count,
                 int selected_row, float max_height) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || col_count <= 0 || !g_ui.get_window_draw_list || !g_ui.add_rect_filled) return 0;
    const float w = std::max(100.0f, ctx->content_w);
    const float row_h = std::max(ctx->font_sz * 1.38f, 20.0f);
    float weight_sum = 0.0f;
    for (int c = 0; c < col_count; ++c) weight_sum += (col_weights && col_weights[c] > 0.0f) ? col_weights[c] : 1.0f;
    if (weight_sum <= 0.0f) weight_sum = static_cast<float>(col_count);

    const ImVec2 head_pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    void* const head_dl = g_ui.get_window_draw_list();
    const ImVec2 hmin{head_pos.x, head_pos.y};
    const ImVec2 hmax{head_pos.x + w, head_pos.y + row_h};
    g_ui.add_rect_filled(head_dl, &hmin, &hmax, im_col32(44, 52, 64, 235), 4.0f, 0);
    if (headers && g_ui.draw_text) {
        float cx = head_pos.x + 6.0f;
        const float ty = head_pos.y + std::max(1.0f, (row_h - ctx->font_sz) * 0.5f);
        for (int c = 0; c < col_count; ++c) {
            const float cw = (w - 12.0f) * (((col_weights && col_weights[c] > 0.0f) ? col_weights[c] : 1.0f) / weight_sum);
            if (headers[c] && *headers[c]) {
                g_ui.draw_text(4, pack_vec2({cx, ty}), headers[c], std::max(16.0f, cw - 4.0f), im_col32(246, 240, 224, 255));
            }
            cx += cw;
        }
    }
    const ImVec2 hstep{w, row_h + 2.0f};
    g_ui.dummy(&hstep);

    bool scrolled = false;
    if (max_height > 0.0f && g_ui.begin_child && g_ui.end_child && ctx->scroll_depth < 4) {
        const float body_h = std::clamp(max_height, 40.0f, 600.0f);
        scrolled = true;
        lua_ui_begin_scroll(user, id_key ? id_key : "##dtui.tbl", body_h);
    }
    const float body_w = std::max(80.0f, ctx->content_w);
    int clicked_row = 0;
    for (int r = 0; r < row_count; ++r) {
        void* const dl = g_ui.get_window_draw_list();
        const ImVec2 rpos = unpack_vec2(g_ui.get_cursor_screen_pos());
        const ImVec2 rmin{rpos.x, rpos.y};
        const ImVec2 rmax{rpos.x + body_w, rpos.y + row_h};
        const bool is_sel = (selected_row == r + 1);
        const bool hov = !ctx->is_hud &&
            ctx->mouse_x >= rmin.x && ctx->mouse_x <= rmax.x &&
            ctx->mouse_y >= rmin.y && ctx->mouse_y <= rmax.y;
        if (hov && ctx->mouse_clicked) clicked_row = r + 1;
        uint32_t bg = (r % 2 == 0) ? im_col32(240, 236, 226, 170) : im_col32(228, 224, 214, 170);
        if (is_sel) bg = im_col32(42, 74, 108, 230);
        else if (hov) bg = im_col32(204, 212, 224, 220);
        g_ui.add_rect_filled(dl, &rmin, &rmax, bg, 2.5f, 0);
        if (cells && g_ui.draw_text) {
            float cx = rpos.x + 6.0f;
            const float ty = rpos.y + std::max(1.0f, (row_h - ctx->font_sz) * 0.5f);
            const uint32_t fg = is_sel ? im_col32(248, 244, 234, 255) : im_col32(26, 30, 38, 255);
            for (int c = 0; c < col_count; ++c) {
                const float cw = (body_w - 12.0f) * (((col_weights && col_weights[c] > 0.0f) ? col_weights[c] : 1.0f) / weight_sum);
                const char* cell = cells[r * col_count + c];
                if (cell && *cell) {
                    g_ui.draw_text(4, pack_vec2({cx, ty}), cell, std::max(16.0f, cw - 4.0f), fg);
                }
                cx += cw;
            }
        }
        const ImVec2 rstep{body_w, row_h + 1.5f};
        g_ui.dummy(&rstep);
    }
    if (scrolled) lua_ui_end_scroll(user);
    const ImVec2 end_p = unpack_vec2(g_ui.get_cursor_screen_pos());
    ctx->set_last_item(head_pos.x, head_pos.y, head_pos.x + w, std::max(end_p.y, hmax.y));
    return clicked_row;
}

void lua_ui_begin_card(void* user, const char* title, const char* subtitle, int kind) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || ctx->card_depth >= 4 || !g_ui.get_window_draw_list || !g_ui.add_rect_filled) return;
    ++ctx->card_depth;
    void* const dl = g_ui.get_window_draw_list();
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float w = std::max(100.0f, ctx->content_w);
    uint32_t accent = im_col32(46, 98, 152, 240);
    uint32_t tint = im_col32(230, 234, 240, 210);
    if (kind == 1) { accent = im_col32(26, 138, 76, 245); tint = im_col32(224, 238, 228, 210); }
    else if (kind == 2) { accent = im_col32(190, 120, 18, 245); tint = im_col32(244, 234, 212, 215); }
    else if (kind == 3) { accent = im_col32(186, 40, 44, 245); tint = im_col32(244, 224, 224, 215); }
    else if (kind == 4) { accent = im_col32(92, 98, 108, 220); tint = im_col32(232, 228, 220, 210); }

    const float pad_y = 4.0f;
    float head_h = (title && *title) ? ctx->font_sz * 1.15f : 0.0f;
    if (subtitle && *subtitle) head_h += ctx->font_sz * 0.95f;
    head_h = std::max(head_h + pad_y * 2.0f, 10.0f);
    const ImVec2 bmin{pos.x, pos.y};
    const ImVec2 bmax{pos.x + w, pos.y + head_h};
    const ImVec2 amax{pos.x + 4.0f, pos.y + head_h};
    g_ui.add_rect_filled(dl, &bmin, &bmax, tint, 4.0f, 0);
    g_ui.add_rect_filled(dl, &bmin, &amax, accent, 2.0f, 0);
    if (g_ui.draw_text) {
        float ty = pos.y + pad_y;
        if (title && *title) {
            g_ui.draw_text(2, pack_vec2({pos.x + 10.0f, ty}), title, w - 16.0f, im_col32(22, 26, 34, 255));
            ty += ctx->font_sz * 1.10f;
        }
        if (subtitle && *subtitle) {
            g_ui.draw_text(4, pack_vec2({pos.x + 10.0f, ty}), subtitle, w - 16.0f, im_col32(76, 82, 94, 245));
        }
    }
    const ImVec2 step{w, head_h + 4.0f};
    g_ui.dummy(&step);
    ctx->set_last_item(bmin.x, bmin.y, bmax.x, bmax.y);
}

void lua_ui_end_card(void* user) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || ctx->card_depth <= 0) return;
    --ctx->card_depth;
    if (g_ui.get_window_draw_list && g_ui.add_rect_filled) {
        void* const dl = g_ui.get_window_draw_list();
        const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
        const ImVec2 lmin{pos.x, pos.y + 1.0f};
        const ImVec2 lmax{pos.x + ctx->content_w, pos.y + 2.5f};
        g_ui.add_rect_filled(dl, &lmin, &lmax, im_col32(150, 144, 132, 160), 1.0f, 0);
        const ImVec2 step{ctx->content_w, 7.0f};
        g_ui.dummy(&step);
    }
}

void lua_ui_begin_columns(void* user, int count) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || ctx->col_depth >= 2 || !g_ui.get_cursor_screen_pos || !g_ui.set_cursor_screen_pos) return;
    const int n = std::clamp(count, 1, 4);
    const ImVec2 p = unpack_vec2(g_ui.get_cursor_screen_pos());
    LuaUiColumnsFrame& f = ctx->col_stack[ctx->col_depth++];
    f.count = n;
    f.index = 0;
    f.start_x = p.x;
    f.start_y = p.y;
    f.gap = 8.0f;
    f.max_y = p.y;
    f.saved_content_w = ctx->content_w;
    f.col_w = std::max(40.0f, (ctx->content_w - f.gap * static_cast<float>(n - 1)) / static_cast<float>(n));
    ctx->content_w = f.col_w;
}

void lua_ui_next_column(void* user) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || ctx->col_depth <= 0 || !g_ui.get_cursor_screen_pos || !g_ui.set_cursor_screen_pos) return;
    LuaUiColumnsFrame& f = ctx->col_stack[ctx->col_depth - 1];
    const ImVec2 cur = unpack_vec2(g_ui.get_cursor_screen_pos());
    if (cur.y > f.max_y) f.max_y = cur.y;
    ++f.index;
    if (f.index >= f.count) {
        f.index = 0;
        f.start_y = f.max_y;
    }
    const ImVec2 next{f.start_x + static_cast<float>(f.index) * (f.col_w + f.gap), f.start_y};
    g_ui.set_cursor_screen_pos(&next);
}

void lua_ui_end_columns(void* user) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || ctx->col_depth <= 0 || !g_ui.get_cursor_screen_pos || !g_ui.set_cursor_screen_pos) return;
    LuaUiColumnsFrame& f = ctx->col_stack[--ctx->col_depth];
    const ImVec2 cur = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float end_y = std::max(f.max_y, cur.y);
    ctx->content_w = f.saved_content_w;
    const ImVec2 after{f.start_x, end_y};
    g_ui.set_cursor_screen_pos(&after);
    const ImVec2 pad{ctx->content_w, 2.0f};
    g_ui.dummy(&pad);
}

void draw_stepped_line(void* dl, float x0, float y0, float x1, float y1, uint32_t rgba, float thickness) {
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float dist = std::hypot(dx, dy);
    const float t = std::clamp(thickness, 1.0f, 10.0f);
    const float half = t * 0.5f;
    if (dist < 1.0f) {
        const ImVec2 a{x0 - half, y0 - half}, b{x0 + half, y0 + half};
        g_ui.add_rect_filled(dl, &a, &b, rgba, half, 0);
        return;
    }
    if (std::fabs(dx) < 0.5f || std::fabs(dy) < 0.5f) {
        const ImVec2 a{std::min(x0, x1) - half, std::min(y0, y1) - half};
        const ImVec2 b{std::max(x0, x1) + half, std::max(y0, y1) + half};
        g_ui.add_rect_filled(dl, &a, &b, rgba, 0.0f, 0);
        return;
    }
    const int steps = std::clamp(static_cast<int>(std::ceil(dist / std::max(1.5f, t * 0.75f))), 2, 96);
    for (int i = 0; i <= steps; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(steps);
        const float px = x0 + dx * u;
        const float py = y0 + dy * u;
        const ImVec2 a{px - half, py - half}, b{px + half, py + half};
        g_ui.add_rect_filled(dl, &a, &b, rgba, half, 0);
    }
}

struct ImDrawVertRaw {
    float x;
    float y;
    float u;
    float v;
    uint32_t col;
};
static_assert(sizeof(ImDrawVertRaw) == 20);

bool probe_draw_list_white_uv(void* dl, float cx, float cy, uint32_t reserve_vtx,
                              float& white_u_out, float& white_v_out) {
    if (!dl || !g_ui.draw_list_prim_reserve || !g_ui.add_rect_filled) return false;
    auto* const dl_bytes = static_cast<uint8_t*>(dl);
    uint32_t vtx_before = 0;
    std::memcpy(&vtx_before, dl_bytes + 0x34, sizeof(vtx_before));
    const ImVec2 probe{cx, cy};
    g_ui.add_rect_filled(dl, &probe, &probe, 0x01000000u, 0.0f, 0);
    uint32_t vtx_after = 0;
    ImDrawVertRaw* probe_vtx = nullptr;
    std::memcpy(&vtx_after, dl_bytes + 0x34, sizeof(vtx_after));
    std::memcpy(&probe_vtx, dl_bytes + 0x40, sizeof(probe_vtx));
    if (vtx_after <= vtx_before || !probe_vtx || vtx_after + reserve_vtx > 0xFFFFu) {
        return false;
    }
    white_u_out = probe_vtx[-1].u;
    white_v_out = probe_vtx[-1].v;
    return true;
}

void draw_arc_annulus(void* dl, float cx, float cy, float r_inner, float r_outer,
                      float start_deg, float end_deg, uint32_t rgba) {
    if (!dl || r_outer <= r_inner + 0.1f || ((rgba >> 24) & 0xFFu) == 0u) return;
    constexpr float kDegToRad = 0.01745329251994329577f;
    float a0_deg = start_deg;
    float a1_deg = end_deg;
    if (a1_deg < a0_deg) std::swap(a0_deg, a1_deg);
    const float span_deg = std::min(360.0f, a1_deg - a0_deg);
    if (span_deg < 0.25f) return;
    const bool closed = span_deg >= 359.85f;
    const int kSegs = closed ? 64 : std::clamp(static_cast<int>(std::ceil(span_deg / 4.5f)), 4, 64);
    const int vtx_count = closed ? (kSegs * 2) : ((kSegs + 1) * 2);
    const int idx_count = kSegs * 6;
    float white_u = 0.0f, white_v = 0.0f;
    if (probe_draw_list_white_uv(dl, cx, cy, static_cast<uint32_t>(vtx_count), white_u, white_v)) {
        auto* const dl_bytes = static_cast<uint8_t*>(dl);
        g_ui.draw_list_prim_reserve(dl, idx_count, vtx_count);
        uint32_t vtx_base = 0;
        ImDrawVertRaw* vtx_ptr = nullptr;
        uint16_t* idx_ptr = nullptr;
        std::memcpy(&vtx_base, dl_bytes + 0x34, sizeof(vtx_base));
        std::memcpy(&vtx_ptr, dl_bytes + 0x40, sizeof(vtx_ptr));
        std::memcpy(&idx_ptr, dl_bytes + 0x48, sizeof(idx_ptr));
        if (vtx_ptr && idx_ptr) {
            const int ring_pts = closed ? kSegs : (kSegs + 1);
            for (int i = 0; i < ring_pts; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(kSegs);
                const float rad = (a0_deg + span_deg * t) * kDegToRad;
                // Clockwise angles from 12 o'clock: sin -> +X, -cos -> +Y.
                const float sx = std::sin(rad);
                const float sy = -std::cos(rad);
                vtx_ptr[i * 2 + 0] = {cx + sx * r_inner, cy + sy * r_inner, white_u, white_v, rgba};
                vtx_ptr[i * 2 + 1] = {cx + sx * r_outer, cy + sy * r_outer, white_u, white_v, rgba};
            }
            for (int i = 0; i < kSegs; ++i) {
                const int next = closed ? ((i + 1) % kSegs) : (i + 1);
                const uint16_t i0 = static_cast<uint16_t>(vtx_base + static_cast<uint32_t>(i * 2));
                const uint16_t o0 = static_cast<uint16_t>(vtx_base + static_cast<uint32_t>(i * 2 + 1));
                const uint16_t i1 = static_cast<uint16_t>(vtx_base + static_cast<uint32_t>(next * 2));
                const uint16_t o1 = static_cast<uint16_t>(vtx_base + static_cast<uint32_t>(next * 2 + 1));
                idx_ptr[i * 6 + 0] = i0;
                idx_ptr[i * 6 + 1] = o0;
                idx_ptr[i * 6 + 2] = o1;
                idx_ptr[i * 6 + 3] = i0;
                idx_ptr[i * 6 + 4] = o1;
                idx_ptr[i * 6 + 5] = i1;
            }
            const uint32_t next_vtx_base = vtx_base + static_cast<uint32_t>(vtx_count);
            ImDrawVertRaw* const next_vtx_ptr = vtx_ptr + vtx_count;
            uint16_t* const next_idx_ptr = idx_ptr + idx_count;
            std::memcpy(dl_bytes + 0x34, &next_vtx_base, sizeof(next_vtx_base));
            std::memcpy(dl_bytes + 0x40, &next_vtx_ptr, sizeof(next_vtx_ptr));
            std::memcpy(dl_bytes + 0x48, &next_idx_ptr, sizeof(next_idx_ptr));
            return;
        }
    }
    if (g_ui.add_rect_filled) {
        const float r_mid = 0.5f * (r_inner + r_outer);
        const float thick = std::clamp(r_outer - r_inner, 1.0f, 10.0f);
        const int fb_segs = std::clamp(kSegs, 4, 48);
        for (int i = 0; i < fb_segs; ++i) {
            const float r0 = (a0_deg + span_deg * static_cast<float>(i) / static_cast<float>(fb_segs)) * kDegToRad;
            const float r1 = (a0_deg + span_deg * static_cast<float>(i + 1) / static_cast<float>(fb_segs)) * kDegToRad;
            draw_stepped_line(dl, cx + std::sin(r0) * r_mid, cy - std::cos(r0) * r_mid,
                              cx + std::sin(r1) * r_mid, cy - std::cos(r1) * r_mid, rgba, thick);
        }
    }
}

void draw_ring_annulus(void* dl, float cx, float cy, float r_inner, float r_outer, uint32_t rgba) {
    draw_arc_annulus(dl, cx, cy, r_inner, r_outer, 0.0f, 360.0f, rgba);
}

void draw_triangle_filled(void* dl, float x0, float y0, float x1, float y1, float x2, float y2, uint32_t rgba) {
    if (!dl || ((rgba >> 24) & 0xFFu) == 0u) return;
    float white_u = 0.0f, white_v = 0.0f;
    if (probe_draw_list_white_uv(dl, (x0 + x1 + x2) / 3.0f, (y0 + y1 + y2) / 3.0f, 3u, white_u, white_v)) {
        auto* const dl_bytes = static_cast<uint8_t*>(dl);
        g_ui.draw_list_prim_reserve(dl, 3, 3);
        uint32_t vtx_base = 0;
        ImDrawVertRaw* vtx_ptr = nullptr;
        uint16_t* idx_ptr = nullptr;
        std::memcpy(&vtx_base, dl_bytes + 0x34, sizeof(vtx_base));
        std::memcpy(&vtx_ptr, dl_bytes + 0x40, sizeof(vtx_ptr));
        std::memcpy(&idx_ptr, dl_bytes + 0x48, sizeof(idx_ptr));
        if (vtx_ptr && idx_ptr) {
            vtx_ptr[0] = {x0, y0, white_u, white_v, rgba};
            vtx_ptr[1] = {x1, y1, white_u, white_v, rgba};
            vtx_ptr[2] = {x2, y2, white_u, white_v, rgba};
            idx_ptr[0] = static_cast<uint16_t>(vtx_base);
            idx_ptr[1] = static_cast<uint16_t>(vtx_base + 1u);
            idx_ptr[2] = static_cast<uint16_t>(vtx_base + 2u);
            const uint32_t next_vtx_base = vtx_base + 3u;
            ImDrawVertRaw* const next_vtx_ptr = vtx_ptr + 3;
            uint16_t* const next_idx_ptr = idx_ptr + 3;
            std::memcpy(dl_bytes + 0x34, &next_vtx_base, sizeof(next_vtx_base));
            std::memcpy(dl_bytes + 0x40, &next_vtx_ptr, sizeof(next_vtx_ptr));
            std::memcpy(dl_bytes + 0x48, &next_idx_ptr, sizeof(next_idx_ptr));
            return;
        }
    }
    if (g_ui.add_rect_filled) {
        draw_stepped_line(dl, x0, y0, x1, y1, rgba, 1.8f);
        draw_stepped_line(dl, x1, y1, x2, y2, rgba, 1.8f);
        draw_stepped_line(dl, x2, y2, x0, y0, rgba, 1.8f);
    }
}

void render_canvas_cmds(void* dl, float ox, float oy, float w, float h,
                        const UiCanvasCmd* cmds, size_t count) {
    const auto clamp_x = [ox, w](float v) { return ox + std::clamp(v, 0.0f, w); };
    const auto clamp_y = [oy, h](float v) { return oy + std::clamp(v, 0.0f, h); };
    for (size_t i = 0; i < count; ++i) {
        const UiCanvasCmd& c = cmds[i];
        switch (c.kind) {
        case UiCanvasCmd::Clear:
            break;
        case UiCanvasCmd::Rect: {
            const ImVec2 r0{clamp_x(c.x0), clamp_y(c.y0)};
            const ImVec2 r1{clamp_x(c.x0 + c.x1), clamp_y(c.y0 + c.y1)};
            if (r1.x > r0.x && r1.y > r0.y) {
                g_ui.add_rect_filled(dl, &r0, &r1, c.rgba, std::clamp(c.param, 0.0f, 32.0f), 0);
            }
            break;
        }
        case UiCanvasCmd::Border: {
            const float t = std::clamp(c.param > 0.0f ? c.param : 1.5f, 1.0f, 8.0f);
            const float x0 = clamp_x(c.x0), y0 = clamp_y(c.y0);
            const float x1 = clamp_x(c.x0 + c.x1), y1 = clamp_y(c.y0 + c.y1);
            if (x1 > x0 && y1 > y0) {
                const ImVec2 t0{x0, y0}, t1{x1, std::min(y1, y0 + t)};
                const ImVec2 b0{x0, std::max(y0, y1 - t)}, b1{x1, y1};
                const ImVec2 l0{x0, y0}, l1{std::min(x1, x0 + t), y1};
                const ImVec2 r0{std::max(x0, x1 - t), y0}, r1{x1, y1};
                g_ui.add_rect_filled(dl, &t0, &t1, c.rgba, 0.0f, 0);
                g_ui.add_rect_filled(dl, &b0, &b1, c.rgba, 0.0f, 0);
                g_ui.add_rect_filled(dl, &l0, &l1, c.rgba, 0.0f, 0);
                g_ui.add_rect_filled(dl, &r0, &r1, c.rgba, 0.0f, 0);
            }
            break;
        }
        case UiCanvasCmd::Line:
            draw_stepped_line(dl, clamp_x(c.x0), clamp_y(c.y0), clamp_x(c.x1), clamp_y(c.y1),
                              c.rgba, c.param > 0.0f ? c.param : 1.8f);
            break;
        case UiCanvasCmd::Dot: {
            const float r = std::clamp(c.param > 0.0f ? c.param : 3.5f, 1.0f, 32.0f);
            const float cx = clamp_x(c.x0), cy = clamp_y(c.y0);
            const ImVec2 d0{cx - r, cy - r};
            const ImVec2 d1{cx + r, cy + r};
            g_ui.add_rect_filled(dl, &d0, &d1, c.rgba, r, 0);
            break;
        }
        case UiCanvasCmd::Circle: {
            const float r = std::clamp(c.param > 0.0f ? c.param : 12.0f, 1.0f, 240.0f);
            const float cx = clamp_x(c.x0), cy = clamp_y(c.y0);
            const ImVec2 d0{cx - r, cy - r};
            const ImVec2 d1{cx + r, cy + r};
            g_ui.add_rect_filled(dl, &d0, &d1, c.rgba, r, 0);
            break;
        }
        case UiCanvasCmd::Ring: {
            const float cx = clamp_x(c.x0), cy = clamp_y(c.y0);
            const float ri = std::clamp(c.x1, 0.5f, 240.0f);
            const float ro = std::clamp(c.y1, ri + 0.5f, 244.0f);
            draw_ring_annulus(dl, cx, cy, ri, ro, c.rgba);
            break;
        }
        case UiCanvasCmd::Arc: {
            const float cx = clamp_x(c.x0), cy = clamp_y(c.y0);
            const float ri = std::clamp(c.x1, 0.5f, 240.0f);
            const float ro = std::clamp(c.y1, ri + 0.5f, 244.0f);
            draw_arc_annulus(dl, cx, cy, ri, ro, c.param, c.param2, c.rgba);
            break;
        }
        case UiCanvasCmd::Tri:
            draw_triangle_filled(dl, clamp_x(c.x0), clamp_y(c.y0),
                                 clamp_x(c.x1), clamp_y(c.y1),
                                 clamp_x(c.param), clamp_y(c.param2), c.rgba);
            break;
        case UiCanvasCmd::Text:
            if (g_ui.draw_text && !c.text.empty()) {
                float tx = clamp_x(c.x0);
                float ty = clamp_y(c.y0);
                float max_tw = std::max(24.0f, (ox + w) - tx - 2.0f);
                if (c.align != 0) {
                    max_tw = std::max(24.0f, w);
                    float tw = static_cast<float>(c.text.size()) * 7.2f;
                    float th = 14.0f;
                    if (g_ui.measure_text) {
                        const ImVec2 m = unpack_vec2(g_ui.measure_text(4, c.text.c_str(), max_tw));
                        if (std::isfinite(m.x) && m.x > 0.5f) tw = m.x;
                        if (std::isfinite(m.y) && m.y > 0.5f) th = m.y;
                    }
                    if (c.align == 1) {
                        tx = std::max(ox, tx - tw * 0.5f);
                        ty = std::max(oy, ty - th * 0.5f);
                    } else if (c.align == 2) {
                        tx = std::max(ox, tx - tw);
                    }
                }
                g_ui.draw_text(4, pack_vec2({tx, ty}), c.text.c_str(), max_tw,
                               c.rgba ? c.rgba : im_col32(244, 240, 230, 245));
            }
            break;
        }
    }
}

void lua_ui_plot(void* user, const char* label, const float* values, int count, bool bars,
                 float min_v, float max_v, float height, uint32_t rgba, const char* overlay) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || !g_ui.get_window_draw_list || !g_ui.add_rect_filled) return;
    if (label && *label) {
        draw_wrapped_line(4, label, ctx->content_w, im_col32(42, 48, 58, 255), ctx->font_sz * 0.14f);
    }
    void* const dl = g_ui.get_window_draw_list();
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float w = std::max(100.0f, ctx->content_w);
    const float h = std::clamp(height > 0.0f ? height : 68.0f, 28.0f, 300.0f);
    const ImVec2 bmin{pos.x, pos.y};
    const ImVec2 bmax{pos.x + w, pos.y + h};
    g_ui.add_rect_filled(dl, &bmin, &bmax, im_col32(34, 40, 48, 232), 4.0f, 0);
    // Midline subtle grid
    const ImVec2 g0{pos.x + 4.0f, pos.y + h * 0.5f};
    const ImVec2 g1{pos.x + w - 4.0f, pos.y + h * 0.5f + 1.0f};
    g_ui.add_rect_filled(dl, &g0, &g1, im_col32(78, 86, 98, 120), 0.0f, 0);

    float lo = min_v, hi = max_v;
    if ((!std::isfinite(lo) || !std::isfinite(hi) || hi <= lo) && values && count > 0) {
        lo = values[0];
        hi = values[0];
        for (int i = 1; i < count; ++i) {
            if (std::isfinite(values[i])) {
                if (values[i] < lo) lo = values[i];
                if (values[i] > hi) hi = values[i];
            }
        }
        if (hi - lo < 1e-4f) { lo -= 1.0f; hi += 1.0f; }
    }
    const float span = std::max(1e-4f, hi - lo);
    const float pad = 5.0f;
    const float pw = std::max(12.0f, w - pad * 2.0f);
    const float ph = std::max(10.0f, h - pad * 2.0f);
    const uint32_t col = rgba ? rgba : im_col32(62, 186, 118, 248);

    const bool hovered = !ctx->is_hud &&
        ctx->mouse_x >= bmin.x && ctx->mouse_x <= bmax.x &&
        ctx->mouse_y >= bmin.y && ctx->mouse_y <= bmax.y;
    int hover_idx = -1;
    if (hovered && count > 0) {
        const float rel = std::clamp((ctx->mouse_x - (pos.x + pad)) / pw, 0.0f, 0.9999f);
        hover_idx = std::clamp(static_cast<int>(rel * static_cast<float>(count)), 0, count - 1);
    }

    if (values && count > 0) {
        if (bars) {
            const float bw = pw / static_cast<float>(count);
            for (int i = 0; i < count; ++i) {
                const float v = std::isfinite(values[i]) ? values[i] : lo;
                const float norm = std::clamp((v - lo) / span, 0.0f, 1.0f);
                const float bh = std::max(2.0f, norm * ph);
                const float x0 = pos.x + pad + bw * static_cast<float>(i);
                const float x1 = std::max(x0 + 1.5f, x0 + bw - (count <= 32 ? 2.0f : 0.5f));
                const ImVec2 rmin{x0, pos.y + h - pad - bh};
                const ImVec2 rmax{x1, pos.y + h - pad};
                g_ui.add_rect_filled(dl, &rmin, &rmax,
                                     i == hover_idx ? im_col32(246, 206, 86, 255) : col, 1.5f, 0);
            }
        } else if (count == 1) {
            const float norm = std::clamp(((std::isfinite(values[0]) ? values[0] : lo) - lo) / span, 0.0f, 1.0f);
            const float cy = pos.y + h - pad - norm * ph;
            const ImVec2 a{pos.x + pad, cy - 1.5f}, b{pos.x + w - pad, cy + 1.5f};
            g_ui.add_rect_filled(dl, &a, &b, col, 1.0f, 0);
        } else {
            const float step_x = pw / static_cast<float>(count - 1);
            for (int i = 0; i + 1 < count; ++i) {
                const float n0 = std::clamp(((std::isfinite(values[i]) ? values[i] : lo) - lo) / span, 0.0f, 1.0f);
                const float n1 = std::clamp(((std::isfinite(values[i + 1]) ? values[i + 1] : lo) - lo) / span, 0.0f, 1.0f);
                draw_stepped_line(dl,
                                  pos.x + pad + step_x * static_cast<float>(i), pos.y + h - pad - n0 * ph,
                                  pos.x + pad + step_x * static_cast<float>(i + 1), pos.y + h - pad - n1 * ph,
                                  col, 2.2f);
            }
            if (hover_idx >= 0) {
                const float hx = pos.x + pad + step_x * static_cast<float>(hover_idx);
                const float nh = std::clamp(((std::isfinite(values[hover_idx]) ? values[hover_idx] : lo) - lo) / span, 0.0f, 1.0f);
                const float hy = pos.y + h - pad - nh * ph;
                const ImVec2 c0{hx, pos.y + 3.0f}, c1{hx + 1.0f, pos.y + h - 3.0f};
                g_ui.add_rect_filled(dl, &c0, &c1, im_col32(246, 206, 86, 180), 0.0f, 0);
                const ImVec2 d0{hx - 3.0f, hy - 3.0f}, d1{hx + 3.0f, hy + 3.0f};
                g_ui.add_rect_filled(dl, &d0, &d1, im_col32(252, 220, 102, 255), 3.0f, 0);
            }
        }
    }

    if (g_ui.draw_text) {
        char hover_buf[64]{};
        const char* top_text = overlay;
        if (hover_idx >= 0 && values && std::isfinite(values[hover_idx])) {
            std::snprintf(hover_buf, sizeof(hover_buf), "#%d: %.2f", hover_idx + 1, values[hover_idx]);
            top_text = hover_buf;
        }
        if (top_text && *top_text) {
            g_ui.draw_text(4, pack_vec2({pos.x + 6.0f, pos.y + 3.0f}),
                           top_text, w - 12.0f, im_col32(246, 242, 230, 240));
        }
    }
    const ImVec2 step{w, h + ctx->font_sz * 0.24f};
    g_ui.dummy(&step);
    ctx->set_last_item(bmin.x, bmin.y, bmax.x, bmax.y);
}

bool lua_ui_canvas(void* user, const char* id_key, float width, float height,
                   const UiCanvasCmd* cmds, size_t count,
                   float* rel_x_out, float* rel_y_out, bool* hovered_out) {
    (void)id_key;
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (rel_x_out) *rel_x_out = 0.0f;
    if (rel_y_out) *rel_y_out = 0.0f;
    if (hovered_out) *hovered_out = false;
    if (!ctx || !g_ui.get_window_draw_list || !g_ui.add_rect_filled) return false;
    void* const dl = g_ui.get_window_draw_list();
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float w = std::clamp(width > 0.0f ? width : ctx->content_w, 40.0f, ctx->content_w);
    const float h = std::clamp(height > 0.0f ? height : 140.0f, 32.0f, 480.0f);
    const ImVec2 bmin{pos.x, pos.y};
    const ImVec2 bmax{pos.x + w, pos.y + h};
    if (count > 0 && cmds && cmds[0].kind == UiCanvasCmd::Clear) {
        if (((cmds[0].rgba >> 24) & 0xFFu) > 0u) {
            g_ui.add_rect_filled(dl, &bmin, &bmax, cmds[0].rgba, std::clamp(cmds[0].param, 0.0f, 32.0f), 0);
        }
    } else {
        g_ui.add_rect_filled(dl, &bmin, &bmax, im_col32(30, 36, 44, 238), 5.0f, 0);
    }

    if (cmds && count > 0) {
        render_canvas_cmds(dl, pos.x, pos.y, w, h, cmds, count);
    }

    const bool hovered = !ctx->is_hud &&
        ctx->mouse_x >= bmin.x && ctx->mouse_x <= bmax.x &&
        ctx->mouse_y >= bmin.y && ctx->mouse_y <= bmax.y;
    if (hovered_out) *hovered_out = hovered;
    if (hovered) {
        if (rel_x_out) *rel_x_out = std::clamp(ctx->mouse_x - pos.x, 0.0f, w);
        if (rel_y_out) *rel_y_out = std::clamp(ctx->mouse_y - pos.y, 0.0f, h);
    }
    const ImVec2 step{w, h + ctx->font_sz * 0.24f};
    g_ui.dummy(&step);
    ctx->set_last_item(bmin.x, bmin.y, bmax.x, bmax.y);
    return hovered && ctx->mouse_clicked;
}

void lua_ui_pixel_image(void* user, const char* label, int width, int height,
                        const uint32_t* pixels, float pixel_scale) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || width <= 0 || height <= 0 || !pixels || !g_ui.get_window_draw_list || !g_ui.add_rect_filled) return;
    if (label && *label) {
        draw_wrapped_line(4, label, ctx->content_w, im_col32(42, 48, 58, 255), ctx->font_sz * 0.14f);
    }
    void* const dl = g_ui.get_window_draw_list();
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float max_scale = std::max(1.0f, (ctx->content_w - 4.0f) / static_cast<float>(width));
    const float ps = std::clamp(pixel_scale > 0.0f ? pixel_scale : max_scale, 1.0f, max_scale);
    const float img_w = ps * static_cast<float>(width);
    const float img_h = ps * static_cast<float>(height);
    const ImVec2 bmin{pos.x, pos.y};
    const ImVec2 bmax{pos.x + img_w + 4.0f, pos.y + img_h + 4.0f};
    g_ui.add_rect_filled(dl, &bmin, &bmax, im_col32(28, 34, 42, 240), 4.0f, 0);
    const float ox = pos.x + 2.0f;
    const float oy = pos.y + 2.0f;
    for (int y = 0; y < height; ++y) {
        // Horizontal run-length batching reduces draw calls dramatically!
        int x = 0;
        while (x < width) {
            const uint32_t col = pixels[y * width + x];
            int run = 1;
            while (x + run < width && pixels[y * width + x + run] == col) ++run;
            if ((col >> 24) != 0) {
                const ImVec2 r0{ox + static_cast<float>(x) * ps, oy + static_cast<float>(y) * ps};
                const ImVec2 r1{ox + static_cast<float>(x + run) * ps, oy + static_cast<float>(y + 1) * ps};
                g_ui.add_rect_filled(dl, &r0, &r1, col, 0.0f, 0);
            }
            x += run;
        }
    }
    const ImVec2 step{img_w + 4.0f, img_h + 4.0f + ctx->font_sz * 0.24f};
    g_ui.dummy(&step);
    ctx->set_last_item(bmin.x, bmin.y, bmax.x, bmax.y);
}

int lua_ui_text_box(void* user, const char* id_key, const char* label,
                    std::string& text_inout, size_t max_len, float height,
                    bool multiline, bool read_only, const char* placeholder) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || !id_key || !g_ui.get_window_draw_list || !g_ui.add_rect_filled) return 0;
    void* const dl = g_ui.get_window_draw_list();
    const char* hint_text = (placeholder && *placeholder) ? placeholder : (read_only ? "" : "Click to type...");

    if (!multiline) {
        const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
        const float w = std::max(100.0f, ctx->content_w);
        const float h = std::max(height > 0.0f ? std::clamp(height, 22.0f, 56.0f) : ctx->font_sz * 1.50f, 23.0f);
        const float lbl_w = (label && *label) ? std::clamp(w * 0.36f, 44.0f, w - 84.0f) : 0.0f;
        const float box_x = pos.x + lbl_w;
        const float box_w = std::max(72.0f, w - lbl_w);
        const ImVec2 bmin{box_x, pos.y};
        const ImVec2 bmax{box_x + box_w, pos.y + h};
        const bool hovered = !ctx->is_hud &&
            ctx->mouse_x >= bmin.x && ctx->mouse_x <= bmax.x &&
            ctx->mouse_y >= bmin.y && ctx->mouse_y <= bmax.y;

        bool focused = !read_only && (g_focused_input_id == id_key);
        if (!ctx->is_hud && !read_only && ctx->mouse_clicked) {
            if (hovered) {
                g_focused_input_id = id_key;
                g_listening_keybind_id.clear();
                focused = true;
            } else if (focused) {
                g_focused_input_id.clear();
                focused = false;
            }
        }

        int flags = 0;
        if (focused) {
            if (g_vk_pressed_frame[VK_ESCAPE]) {
                g_focused_input_id.clear();
                focused = false;
            } else if (g_vk_pressed_frame[VK_RETURN]) {
                g_focused_input_id.clear();
                focused = false;
                flags |= 2;
            } else {
                if (g_vk_pressed_frame[VK_BACK] && !text_inout.empty()) {
                    text_inout.pop_back();
                    flags |= 1;
                }
                if (g_vk_pressed_frame[VK_DELETE] && g_vk_ctrl_down && !text_inout.empty()) {
                    text_inout.clear();
                    flags |= 1;
                }
                for (int vk = 0x20; vk < 0xDF; ++vk) {
                    if (!g_vk_pressed_frame[vk]) continue;
                    if (g_vk_ctrl_down || g_vk_alt_down) continue;
                    const char ch = vk_to_ascii_char(vk, g_vk_shift_down);
                    if (ch && text_inout.size() < max_len) {
                        text_inout.push_back(ch);
                        flags |= 1;
                    }
                }
            }
        }

        if (label && *label && g_ui.draw_text) {
            const float ty = pos.y + std::max(1.0f, (h - ctx->font_sz) * 0.5f);
            g_ui.draw_text(4, pack_vec2({pos.x, ty}), label, lbl_w - 6.0f, im_col32(42, 48, 58, 255));
        }
        const ImVec2 imin{box_x + 1.2f, pos.y + 1.2f};
        const ImVec2 imax{box_x + box_w - 1.2f, pos.y + h - 1.2f};
        const uint32_t border_col = focused ? im_col32(218, 162, 54, 250)
                                            : (read_only ? im_col32(126, 130, 138, 195) : im_col32(90, 98, 110, 215));
        const uint32_t fill_col = focused ? im_col32(252, 250, 245, 255)
                                          : (read_only ? im_col32(230, 226, 216, 235) : im_col32(242, 238, 228, 245));
        g_ui.add_rect_filled(dl, &bmin, &bmax, border_col, 4.0f, 0);
        g_ui.add_rect_filled(dl, &imin, &imax, fill_col, 3.0f, 0);
        if (g_ui.draw_text) {
            std::string display = text_inout;
            if (focused && ((g_ui_blink_tick / 25) % 2 == 0)) display.push_back('|');
            const bool empty_hint = display.empty() && !focused;
            const float ty = pos.y + std::max(1.0f, (h - ctx->font_sz) * 0.5f);
            g_ui.draw_text(4, pack_vec2({box_x + 6.0f, ty}),
                           empty_hint ? hint_text : display.c_str(),
                           box_w - 12.0f,
                           empty_hint ? im_col32(130, 136, 146, 220) : im_col32(22, 26, 34, 255));
        }
        const ImVec2 step{w, h + ctx->font_sz * 0.24f};
        g_ui.dummy(&step);
        ctx->set_last_item(pos.x, pos.y, bmax.x, bmax.y);
        return flags;
    }

    // Multiline text box
    if (label && *label) {
        draw_wrapped_line(4, label, ctx->content_w, im_col32(42, 48, 58, 255), ctx->font_sz * 0.12f);
    }
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float w = std::max(100.0f, ctx->content_w);
    const float h = std::clamp(height > 0.0f ? height : 72.0f, 42.0f, 360.0f);
    const ImVec2 bmin{pos.x, pos.y};
    const ImVec2 bmax{pos.x + w, pos.y + h};
    const bool hovered = !ctx->is_hud &&
        ctx->mouse_x >= bmin.x && ctx->mouse_x <= bmax.x &&
        ctx->mouse_y >= bmin.y && ctx->mouse_y <= bmax.y;

    bool focused = !read_only && (g_focused_input_id == id_key);
    if (!ctx->is_hud && !read_only && ctx->mouse_clicked) {
        if (hovered) {
            g_focused_input_id = id_key;
            g_listening_keybind_id.clear();
            focused = true;
        } else if (focused) {
            g_focused_input_id.clear();
            focused = false;
        }
    }

    int flags = 0;
    if (focused) {
        if (g_vk_pressed_frame[VK_ESCAPE]) {
            g_focused_input_id.clear();
            focused = false;
        } else if (g_vk_pressed_frame[VK_RETURN]) {
            if (g_vk_ctrl_down) {
                g_focused_input_id.clear();
                focused = false;
                flags |= 2;
            } else if (text_inout.size() < max_len) {
                text_inout.push_back('\n');
                flags |= 1;
            }
        } else {
            if (g_vk_pressed_frame[VK_BACK] && !text_inout.empty()) {
                text_inout.pop_back();
                flags |= 1;
            }
            if (g_vk_pressed_frame[VK_DELETE] && g_vk_ctrl_down && !text_inout.empty()) {
                text_inout.clear();
                flags |= 1;
            }
            for (int vk = 0x20; vk < 0xDF; ++vk) {
                if (!g_vk_pressed_frame[vk]) continue;
                if (g_vk_ctrl_down || g_vk_alt_down) continue;
                const char ch = vk_to_ascii_char(vk, g_vk_shift_down);
                if (ch && text_inout.size() < max_len) {
                    text_inout.push_back(ch);
                    flags |= 1;
                }
            }
        }
    }

    const ImVec2 imin{pos.x + 1.4f, pos.y + 1.4f};
    const ImVec2 imax{pos.x + w - 1.4f, pos.y + h - 1.4f};
    const uint32_t border_col = focused ? im_col32(218, 162, 54, 250)
                                        : (read_only ? im_col32(126, 130, 138, 195) : im_col32(90, 98, 110, 215));
    const uint32_t fill_col = focused ? im_col32(252, 250, 245, 255)
                                      : (read_only ? im_col32(230, 226, 216, 235) : im_col32(244, 240, 230, 245));
    g_ui.add_rect_filled(dl, &bmin, &bmax, border_col, 4.0f, 0);
    g_ui.add_rect_filled(dl, &imin, &imax, fill_col, 3.0f, 0);

    if (g_ui.draw_text) {
        std::string display = text_inout;
        if (focused && ((g_ui_blink_tick / 25) % 2 == 0)) display.push_back('|');
        const bool empty_hint = display.empty() && !focused;
        const std::string& src = empty_hint ? std::string(hint_text) : display;
        const uint32_t col = empty_hint ? im_col32(130, 136, 146, 220) : im_col32(22, 26, 34, 255);
        const float line_h = std::max(ctx->font_sz * 1.12f, 15.0f);
        const float inner_w = std::max(24.0f, w - 14.0f);
        const float max_y = pos.y + h - 5.0f;
        float cur_y = pos.y + 5.0f;
        size_t start = 0;
        while (start <= src.size() && cur_y + ctx->font_sz * 0.7f <= max_y) {
            size_t nl = src.find('\n', start);
            std::string seg = (nl == std::string::npos) ? src.substr(start) : src.substr(start, nl - start);
            if (!seg.empty()) {
                g_ui.draw_text(4, pack_vec2({pos.x + 7.0f, cur_y}), seg.c_str(), inner_w, col);
                if (g_ui.measure_text) {
                    const ImVec2 m = unpack_vec2(g_ui.measure_text(4, seg.c_str(), inner_w));
                    cur_y += std::max(line_h, (std::isfinite(m.y) && m.y > 0.0f) ? (m.y + 2.0f) : line_h);
                } else {
                    cur_y += line_h;
                }
            } else {
                cur_y += line_h;
            }
            if (nl == std::string::npos) break;
            start = nl + 1;
        }
    }
    const ImVec2 step{w, h + ctx->font_sz * 0.24f};
    g_ui.dummy(&step);
    ctx->set_last_item(bmin.x, bmin.y, bmax.x, bmax.y);
    return flags;
}

int lua_ui_combobox(void* user, const char* id_key, const char* label,
                    const char* const* items, const char* const* rights,
                    int count, int selected, float max_height, bool searchable,
                    const char* placeholder) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || !id_key || !g_ui.get_window_draw_list || !g_ui.add_rect_filled) return -1;
    void* const dl = g_ui.get_window_draw_list();
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float w = std::max(108.0f, ctx->content_w);
    const float h = std::max(ctx->font_sz * 1.54f, 24.0f);
    const float lbl_w = (label && *label) ? std::clamp(w * 0.36f, 44.0f, w - 104.0f) : 0.0f;
    const float box_x = pos.x + lbl_w;
    const float box_w = std::max(88.0f, w - lbl_w);
    const ImVec2 bmin{box_x, pos.y};
    const ImVec2 bmax{box_x + box_w, pos.y + h};
    const bool hovered = !ctx->is_hud &&
        ctx->mouse_x >= bmin.x && ctx->mouse_x <= bmax.x &&
        ctx->mouse_y >= bmin.y && ctx->mouse_y <= bmax.y;

    bool is_open = !ctx->is_hud && (g_open_combobox_id == id_key);
    if (!ctx->is_hud && ctx->mouse_clicked && hovered) {
        if (is_open) {
            g_open_combobox_id.clear();
            g_open_combobox_filter.clear();
            is_open = false;
        } else {
            g_open_combobox_id = id_key;
            g_open_combobox_filter.clear();
            g_focused_input_id.clear();
            g_listening_keybind_id.clear();
            is_open = true;
        }
    }
    if (is_open && g_vk_pressed_frame[VK_ESCAPE]) {
        g_open_combobox_id.clear();
        g_open_combobox_filter.clear();
        is_open = false;
    }

    if (label && *label && g_ui.draw_text) {
        const float ty = pos.y + std::max(1.0f, (h - ctx->font_sz) * 0.5f);
        g_ui.draw_text(4, pack_vec2({pos.x, ty}), label, lbl_w - 6.0f, im_col32(42, 48, 58, 255));
    }

    const ImVec2 imin{box_x + 1.2f, pos.y + 1.2f};
    const ImVec2 imax{box_x + box_w - 1.2f, pos.y + h - 1.2f};
    const uint32_t border_col = is_open ? im_col32(214, 152, 42, 255)
                                        : (hovered ? im_col32(168, 128, 58, 240) : im_col32(92, 100, 112, 215));
    const uint32_t fill_col = is_open ? im_col32(252, 248, 238, 255)
                                      : (hovered ? im_col32(248, 244, 234, 252) : im_col32(240, 236, 224, 245));
    g_ui.add_rect_filled(dl, &bmin, &bmax, border_col, 4.0f, 0);
    g_ui.add_rect_filled(dl, &imin, &imax, fill_col, 3.0f, 0);

    const float arrow_w = 20.0f;
    const ImVec2 amin{box_x + box_w - arrow_w, pos.y + 1.2f};
    const ImVec2 amax{box_x + box_w - 1.2f, pos.y + h - 1.2f};
    g_ui.add_rect_filled(dl, &amin, &amax,
                         is_open ? im_col32(236, 214, 168, 235) : im_col32(224, 218, 204, 225), 2.5f, 0);

    if (g_ui.draw_text) {
        const char* sel_text = (selected >= 0 && selected < count && items && items[selected])
            ? items[selected]
            : ((placeholder && *placeholder) ? placeholder : "Select...");
        const bool is_placeholder = !(selected >= 0 && selected < count && items && items[selected]);
        const float ty = pos.y + std::max(1.0f, (h - ctx->font_sz) * 0.5f);
        g_ui.draw_text(4, pack_vec2({box_x + 7.0f, ty}), sel_text, box_w - arrow_w - 10.0f,
                       is_placeholder ? im_col32(120, 126, 136, 225) : im_col32(22, 26, 34, 255));
        g_ui.draw_text(4, pack_vec2({box_x + box_w - arrow_w + 5.0f, ty}), is_open ? "^" : "v",
                       arrow_w - 4.0f, im_col32(58, 64, 76, 245));
    }

    const ImVec2 step{w, h + (is_open ? 2.0f : ctx->font_sz * 0.24f)};
    g_ui.dummy(&step);
    ctx->set_last_item(pos.x, pos.y, bmax.x, bmax.y);

    int picked = -1;
    if (is_open && count > 0 && items) {
        const float mh = std::clamp(max_height > 0.0f ? max_height : 156.0f, 56.0f, 360.0f);
        if (searchable) {
            const std::string search_id = std::string(id_key) + "##search";
            lua_ui_text_box(user, search_id.c_str(), nullptr, g_open_combobox_filter, 48, 23.0f,
                            false, false, "Filter options...");
        }
        std::string needle_lower;
        needle_lower.reserve(g_open_combobox_filter.size());
        for (unsigned char c : g_open_combobox_filter) {
            needle_lower.push_back(static_cast<char>(c >= 'A' && c <= 'Z' ? (c + 32) : c));
        }
        auto matches_filter = [&needle_lower](const char* s) {
            if (needle_lower.empty()) return true;
            if (!s) return false;
            std::string hay;
            while (*s) {
                unsigned char c = static_cast<unsigned char>(*s++);
                hay.push_back(static_cast<char>(c >= 'A' && c <= 'Z' ? (c + 32) : c));
            }
            return hay.find(needle_lower) != std::string::npos;
        };

        std::vector<int> visible_indices;
        visible_indices.reserve(static_cast<size_t>(count));
        for (int i = 0; i < count; ++i) {
            const char* r = (rights && rights[i]) ? rights[i] : nullptr;
            if (matches_filter(items[i]) || (r && matches_filter(r))) {
                visible_indices.push_back(i);
            }
        }

        const float row_h = std::max(ctx->font_sz * 1.48f, 22.0f);
        const float est_h = static_cast<float>(std::max<size_t>(1, visible_indices.size())) * (row_h + 2.0f) + 6.0f;
        const bool need_scroll = (est_h > mh) && g_ui.begin_child && g_ui.end_child;
        const ImVec2 tray_pos = unpack_vec2(g_ui.get_cursor_screen_pos());
        const float tray_h = need_scroll ? mh : est_h;
        const ImVec2 tmin{tray_pos.x, tray_pos.y};
        const ImVec2 tmax{tray_pos.x + ctx->content_w, tray_pos.y + tray_h};
        g_ui.add_rect_filled(dl, &tmin, &tmax, im_col32(236, 231, 218, 245), 4.0f, 0);

        bool scroll_open = false;
        if (need_scroll) {
            const std::string sc_id = std::string("##dtui.cb.") + id_key;
            scroll_open = lua_ui_begin_scroll(user, sc_id.c_str(), mh);
        }
        if (visible_indices.empty()) {
            draw_wrapped_line(4, "No matching items", ctx->content_w, im_col32(118, 124, 134, 230), 4.0f);
        } else {
            for (int idx : visible_indices) {
                const char* r = (rights && rights[idx]) ? rights[idx] : nullptr;
                if (lua_ui_selectable(user, items[idx] ? items[idx] : "", idx == selected,
                                      r, im_col32(84, 92, 106, 235))) {
                    picked = idx;
                    g_open_combobox_id.clear();
                    g_open_combobox_filter.clear();
                    break;
                }
            }
        }
        if (scroll_open) {
            lua_ui_end_scroll(user);
        }
        const ImVec2 gap{ctx->content_w, ctx->font_sz * 0.22f};
        g_ui.dummy(&gap);
    }
    return picked;
}

int lua_ui_begin_tab_view(void* user, const char* id_key,
                          const char* const* labels, const char* const* badges,
                          int count, int active_idx) {
    (void)id_key;
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || count <= 0 || !labels) return 0;
    int current = std::clamp(active_idx, 0, count - 1);
    if (!g_ui.get_window_draw_list || !g_ui.add_rect_filled) return current;
    void* const dl = g_ui.get_window_draw_list();
    const ImVec2 start = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float w = std::max(120.0f, ctx->content_w);
    const float tab_h = std::max(ctx->font_sz * 1.62f, 25.0f);
    const float gap_x = 3.0f;
    const float gap_y = 3.0f;

    // Lay out tabs across 1 or more crisp rows that fit panel width.
    struct TabRect { float x, y, w, h; int idx; };
    std::vector<TabRect> rects;
    rects.reserve(static_cast<size_t>(count));
    float cx = start.x;
    float cy = start.y;
    for (int i = 0; i < count; ++i) {
        const char* lbl = labels[i] ? labels[i] : "";
        const char* bdg = (badges && badges[i] && *badges[i]) ? badges[i] : nullptr;
        float tw = 44.0f;
        if (g_ui.measure_text) {
            const ImVec2 m = unpack_vec2(g_ui.measure_text(4, lbl, w));
            if (std::isfinite(m.x) && m.x > 0.0f) tw = m.x + 16.0f;
            if (bdg) {
                const ImVec2 bm = unpack_vec2(g_ui.measure_text(4, bdg, w));
                tw += (std::isfinite(bm.x) && bm.x > 0.0f ? bm.x : 18.0f) + 12.0f;
            }
        } else {
            tw = static_cast<float>(std::strlen(lbl)) * ctx->font_sz * 0.56f + 16.0f + (bdg ? 26.0f : 0.0f);
        }
        tw = std::clamp(tw, 46.0f, w);
        if (cx > start.x && (cx + tw) > (start.x + w + 0.5f)) {
            cx = start.x;
            cy += tab_h + gap_y;
        }
        rects.push_back({cx, cy, tw, tab_h, i});
        cx += tw + gap_x;
    }
    const float strip_bottom = cy + tab_h;

    for (const auto& r : rects) {
        const ImVec2 tmin{r.x, r.y};
        const ImVec2 tmax{r.x + r.w, r.y + r.h};
        const bool hovered = !ctx->is_hud &&
            ctx->mouse_x >= tmin.x && ctx->mouse_x <= tmax.x &&
            ctx->mouse_y >= tmin.y && ctx->mouse_y <= tmax.y;
        if (hovered && ctx->mouse_clicked) {
            current = r.idx;
        }
        const bool active_now = (r.idx == current);
        const uint32_t bg = active_now
            ? im_col32(252, 248, 238, 255)
            : (hovered ? im_col32(236, 231, 218, 245) : im_col32(218, 213, 200, 228));
        g_ui.add_rect_filled(dl, &tmin, &tmax, bg, 4.0f, 0);
        if (active_now) {
            const ImVec2 accent_max{r.x + r.w, r.y + 3.0f};
            g_ui.add_rect_filled(dl, &tmin, &accent_max, im_col32(212, 146, 36, 255), 2.0f, 0);
        }
        if (g_ui.draw_text) {
            const char* lbl = labels[r.idx] ? labels[r.idx] : "";
            const char* bdg = (badges && badges[r.idx] && *badges[r.idx]) ? badges[r.idx] : nullptr;
            const float ty = r.y + std::max(2.0f, (r.h - ctx->font_sz) * 0.5f);
            float bdg_w = 0.0f;
            if (bdg) {
                ImVec2 bm{20.0f, ctx->font_sz};
                if (g_ui.measure_text) {
                    const ImVec2 m = unpack_vec2(g_ui.measure_text(4, bdg, r.w));
                    if (std::isfinite(m.x) && m.x > 0.0f) bm = m;
                }
                bdg_w = bm.x + 8.0f;
                const ImVec2 pmin{r.x + r.w - bdg_w - 4.0f, r.y + 4.0f};
                const ImVec2 pmax{r.x + r.w - 4.0f, r.y + r.h - 4.0f};
                g_ui.add_rect_filled(dl, &pmin, &pmax,
                                     active_now ? im_col32(212, 146, 36, 245) : im_col32(96, 108, 126, 215), 3.0f, 0);
                g_ui.draw_text(4, pack_vec2({pmin.x + 4.0f, ty}), bdg, bdg_w, im_col32(252, 250, 245, 255));
            }
            const float lbl_max = std::max(12.0f, r.w - 12.0f - (bdg ? (bdg_w + 6.0f) : 0.0f));
            g_ui.draw_text(active_now ? 2 : 4, pack_vec2({r.x + 7.0f, ty}), lbl, lbl_max,
                           active_now ? im_col32(20, 24, 32, 255) : im_col32(64, 70, 82, 245));
        }
    }

    // Connected accent rule under tab bar
    const ImVec2 rmin{start.x, strip_bottom + 1.0f};
    const ImVec2 rmax{start.x + w, strip_bottom + 3.2f};
    g_ui.add_rect_filled(dl, &rmin, &rmax, im_col32(212, 146, 36, 225), 1.0f, 0);

    const ImVec2 step{w, (strip_bottom - start.y) + 8.0f};
    g_ui.dummy(&step);
    ctx->set_last_item(start.x, start.y, start.x + w, strip_bottom + 3.2f);
    if (ctx->tab_view_depth < 2) {
        ++ctx->tab_view_depth;
    }
    return current;
}

void lua_ui_end_tab_view(void* user) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!ctx || ctx->tab_view_depth <= 0) return;
    --ctx->tab_view_depth;
    if (g_ui.get_window_draw_list && g_ui.add_rect_filled) {
        void* const dl = g_ui.get_window_draw_list();
        const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
        const ImVec2 lmin{pos.x, pos.y + 2.0f};
        const ImVec2 lmax{pos.x + ctx->content_w, pos.y + 3.5f};
        g_ui.add_rect_filled(dl, &lmin, &lmax, im_col32(150, 144, 132, 165), 1.0f, 0);
        const ImVec2 step{ctx->content_w, 7.0f};
        g_ui.dummy(&step);
    }
}

bool lua_ui_dynamic_image(void* user, const char* id_key, const char* label,
                          int img_w, int img_h, const uint32_t* pixels,
                          float display_w, float display_h,
                          const UiCanvasCmd* overlays, size_t overlay_count,
                          float* rel_x_out, float* rel_y_out, bool* hovered_out) {
    (void)id_key;
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (rel_x_out) *rel_x_out = 0.0f;
    if (rel_y_out) *rel_y_out = 0.0f;
    if (hovered_out) *hovered_out = false;
    if (!ctx || img_w <= 0 || img_h <= 0 || !pixels || !g_ui.get_window_draw_list || !g_ui.add_rect_filled) {
        return false;
    }
    if (label && *label) {
        draw_wrapped_line(4, label, ctx->content_w, im_col32(42, 48, 58, 255), ctx->font_sz * 0.14f);
    }
    void* const dl = g_ui.get_window_draw_list();
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float max_w = std::max(32.0f, ctx->content_w - 4.0f);
    const float dw = std::clamp(display_w > 0.0f ? display_w : max_w, 24.0f, max_w);
    const float default_h = dw * static_cast<float>(img_h) / static_cast<float>(img_w);
    const float dh = std::clamp(display_h > 0.0f ? display_h : default_h, 24.0f, 480.0f);

    const ImVec2 bmin{pos.x, pos.y};
    const ImVec2 bmax{pos.x + dw + 4.0f, pos.y + dh + 4.0f};
    g_ui.add_rect_filled(dl, &bmin, &bmax, im_col32(28, 34, 42, 245), 5.0f, 0);

    const float ox = pos.x + 2.0f;
    const float oy = pos.y + 2.0f;
    const float sx = dw / static_cast<float>(img_w);
    const float sy = dh / static_cast<float>(img_h);
    for (int y = 0; y < img_h; ++y) {
        int x = 0;
        const float y0 = oy + static_cast<float>(y) * sy;
        const float y1 = oy + static_cast<float>(y + 1) * sy + 0.25f;
        while (x < img_w) {
            const uint32_t col = pixels[y * img_w + x];
            int run = 1;
            while (x + run < img_w && pixels[y * img_w + x + run] == col) ++run;
            if ((col >> 24) != 0) {
                const ImVec2 r0{ox + static_cast<float>(x) * sx, y0};
                const ImVec2 r1{ox + static_cast<float>(x + run) * sx + 0.25f, y1};
                g_ui.add_rect_filled(dl, &r0, &r1, col, 0.0f, 0);
            }
            x += run;
        }
    }

    // Draw optional vector overlays in display coordinates (0..dw, 0..dh)
    if (overlays && overlay_count > 0) {
        render_canvas_cmds(dl, ox, oy, dw, dh, overlays, overlay_count);
    }

    const bool hovered = !ctx->is_hud &&
        ctx->mouse_x >= ox && ctx->mouse_x <= ox + dw &&
        ctx->mouse_y >= oy && ctx->mouse_y <= oy + dh;
    if (hovered) {
        if (rel_x_out) *rel_x_out = std::clamp(ctx->mouse_x - ox, 0.0f, dw);
        if (rel_y_out) *rel_y_out = std::clamp(ctx->mouse_y - oy, 0.0f, dh);
        if (hovered_out) *hovered_out = true;
    }
    const ImVec2 step{dw + 4.0f, dh + 4.0f + ctx->font_sz * 0.24f};
    g_ui.dummy(&step);
    ctx->set_last_item(bmin.x, bmin.y, bmax.x, bmax.y);
    return hovered && ctx->mouse_clicked;
}

uint32_t apply_ui_opacity(uint32_t rgba, float opacity) {
    const uint32_t orig_a = (rgba >> 24) & 0xFFu;
    const uint32_t scaled_a = static_cast<uint32_t>(std::clamp(static_cast<float>(orig_a) * opacity, 0.0f, 255.0f));
    return (rgba & 0x00FFFFFFu) | (scaled_a << 24);
}

bool draw_textured_circle_fan(void* dl, float cx, float cy, float radius,
                              float center_x, float center_z, float px_per_meter,
                              float rot_rad, const MapBoundsSnapshot& bounds,
                              const MapTextureSlotSnapshot& tex, uint32_t tint_rgba) {
    if (!dl || !g_ui.draw_list_on_changed_texture || !g_ui.draw_list_prim_reserve) return false;
    if (!tex.available || (tex.tex_data == nullptr && tex.tex_id == 0)) return false;
    if (!bounds.valid || bounds.size_x <= 1e-3f || bounds.size_z <= 1e-3f || px_per_meter <= 1e-4f) return false;

    struct ClipVert {
        float x;
        float y;
        float nu;
        float nv;
    };

    constexpr int kSegs = 64;
    constexpr float kTwoPi = 6.28318530717958647692f;
    const float cos_r = std::cos(rot_rad);
    const float sin_r = std::sin(rot_rad);

    std::vector<ClipVert> poly;
    poly.reserve(kSegs + 8);
    for (int i = 0; i < kSegs; ++i) {
        const float ang = kTwoPi * (static_cast<float>(i) / static_cast<float>(kSegs));
        const float vx = radius * std::cos(ang);
        const float vy = radius * std::sin(ang);
        const float dx = (vx * cos_r - vy * sin_r) / px_per_meter;
        const float dz = (vx * sin_r + vy * cos_r) / px_per_meter;
        const float nu = (center_x + dx - bounds.min_x) / bounds.size_x;
        const float nv = (center_z + dz - bounds.min_z) / bounds.size_z;
        poly.push_back({cx + vx, cy + vy, nu, nv});
    }

    // Clip the convex circle polygon against the 4 normalized map boundary half-planes [0, 1] x [0, 1].
    // This eliminates UV clamping streaks and pincushion distortion near map edges or high zoom spans.
    std::vector<ClipVert> clipped;
    clipped.reserve(kSegs + 8);
    const auto clip_half_plane = [&](auto&& coord_fn, bool keep_ge, float limit) {
        clipped.clear();
        if (poly.empty()) return;
        const auto inside = [&](const ClipVert& v) {
            const float c = coord_fn(v);
            return keep_ge ? (c >= limit) : (c <= limit);
        };
        const auto intersect = [&](const ClipVert& a, const ClipVert& b) {
            const float ca = coord_fn(a);
            const float cb = coord_fn(b);
            const float denom = cb - ca;
            const float t = (std::abs(denom) > 1e-8f) ? std::clamp((limit - ca) / denom, 0.0f, 1.0f) : 0.0f;
            return ClipVert{
                a.x + (b.x - a.x) * t,
                a.y + (b.y - a.y) * t,
                a.nu + (b.nu - a.nu) * t,
                a.nv + (b.nv - a.nv) * t
            };
        };
        ClipVert prev = poly.back();
        bool prev_in = inside(prev);
        for (const ClipVert& cur : poly) {
            const bool cur_in = inside(cur);
            if (cur_in) {
                if (!prev_in) clipped.push_back(intersect(prev, cur));
                clipped.push_back(cur);
            } else if (prev_in) {
                clipped.push_back(intersect(prev, cur));
            }
            prev = cur;
            prev_in = cur_in;
        }
        poly.swap(clipped);
    };

    clip_half_plane([](const ClipVert& v) { return v.nu; }, true, 0.0f);
    clip_half_plane([](const ClipVert& v) { return v.nu; }, false, 1.0f);
    clip_half_plane([](const ClipVert& v) { return v.nv; }, true, 0.0f);
    clip_half_plane([](const ClipVert& v) { return v.nv; }, false, 1.0f);

    if (poly.size() < 3) {
        // Entire circle lies outside map bounds: leave uniform/transparent disc background cleanly.
        return true;
    }

    auto* const dl_bytes = static_cast<uint8_t*>(dl);
    void* prev_tex_data = nullptr;
    uint64_t prev_tex_id = 0;
    std::memcpy(&prev_tex_data, dl_bytes + 0x70, sizeof(prev_tex_data));
    std::memcpy(&prev_tex_id, dl_bytes + 0x78, sizeof(prev_tex_id));

    const int vtx_count = static_cast<int>(poly.size());
    const int idx_count = (vtx_count - 2) * 3;
    uint32_t vtx_base_check = 0;
    std::memcpy(&vtx_base_check, dl_bytes + 0x34, sizeof(vtx_base_check));
    if (vtx_base_check + static_cast<uint32_t>(vtx_count) > 0xFFFFu) {
        return false;
    }

    std::memcpy(dl_bytes + 0x70, &tex.tex_data, sizeof(tex.tex_data));
    std::memcpy(dl_bytes + 0x78, &tex.tex_id, sizeof(tex.tex_id));
    g_ui.draw_list_on_changed_texture(dl);

    g_ui.draw_list_prim_reserve(dl, idx_count, vtx_count);

    uint32_t vtx_base = 0;
    ImDrawVertRaw* vtx_ptr = nullptr;
    uint16_t* idx_ptr = nullptr;
    std::memcpy(&vtx_base, dl_bytes + 0x34, sizeof(vtx_base));
    std::memcpy(&vtx_ptr, dl_bytes + 0x40, sizeof(vtx_ptr));
    std::memcpy(&idx_ptr, dl_bytes + 0x48, sizeof(idx_ptr));
    if (!vtx_ptr || !idx_ptr) {
        std::memcpy(dl_bytes + 0x70, &prev_tex_data, sizeof(prev_tex_data));
        std::memcpy(dl_bytes + 0x78, &prev_tex_id, sizeof(prev_tex_id));
        g_ui.draw_list_on_changed_texture(dl);
        return false;
    }

    const float uv_span_x = (tex.uv1_x - tex.uv0_x);
    const float uv_span_y = (tex.uv1_y - tex.uv0_y);
    for (int i = 0; i < vtx_count; ++i) {
        const float nu = std::clamp(poly[i].nu, 0.0f, 1.0f);
        const float nv = std::clamp(poly[i].nv, 0.0f, 1.0f);
        vtx_ptr[i] = {
            poly[i].x,
            poly[i].y,
            tex.uv0_x + nu * uv_span_x,
            tex.uv0_y + nv * uv_span_y,
            tint_rgba
        };
    }
    for (int i = 0; i < vtx_count - 2; ++i) {
        idx_ptr[i * 3 + 0] = static_cast<uint16_t>(vtx_base);
        idx_ptr[i * 3 + 1] = static_cast<uint16_t>(vtx_base + 1 + i);
        idx_ptr[i * 3 + 2] = static_cast<uint16_t>(vtx_base + 2 + i);
    }

    const uint32_t next_vtx_base = vtx_base + static_cast<uint32_t>(vtx_count);
    ImDrawVertRaw* const next_vtx_ptr = vtx_ptr + vtx_count;
    uint16_t* const next_idx_ptr = idx_ptr + idx_count;
    std::memcpy(dl_bytes + 0x34, &next_vtx_base, sizeof(next_vtx_base));
    std::memcpy(dl_bytes + 0x40, &next_vtx_ptr, sizeof(next_vtx_ptr));
    std::memcpy(dl_bytes + 0x48, &next_idx_ptr, sizeof(next_idx_ptr));

    std::memcpy(dl_bytes + 0x70, &prev_tex_data, sizeof(prev_tex_data));
    std::memcpy(dl_bytes + 0x78, &prev_tex_id, sizeof(prev_tex_id));
    g_ui.draw_list_on_changed_texture(dl);
    return true;
}

bool lua_ui_map_circle(void* user, const char* id_key, const UiMapCircleOpts& opts,
                       const MapMarkerEntry* markers, size_t marker_count,
                       const char** source_used_out, float* rel_x_out, float* rel_y_out,
                       bool* hovered_out) {
    (void)id_key;
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (source_used_out) *source_used_out = "none";
    if (rel_x_out) *rel_x_out = 0.0f;
    if (rel_y_out) *rel_y_out = 0.0f;
    if (hovered_out) *hovered_out = false;
    if (!ctx || !g_ui.get_window_draw_list || !g_ui.add_rect_filled) return false;

    void* const dl = g_ui.get_window_draw_list();
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const float bezel = opts.show_compass ? 15.0f : 4.0f;
    const float top_extra = opts.top_label.empty() ? 0.0f : 22.0f;
    const float max_r = std::max(36.0f, (ctx->content_w - bezel * 2.0f) * 0.5f);
    const float r = std::clamp(opts.radius, 36.0f, std::min(220.0f, max_r));
    const float cx = pos.x + bezel + r;
    const float cy = pos.y + top_extra + bezel + r;
    const float opacity = std::clamp(opts.opacity, 0.15f, 1.0f);

    const uint32_t raw_bg = opts.has_bg_rgba ? opts.bg_rgba : im_col32(22, 27, 34, 215);
    const uint32_t bg_col = apply_ui_opacity(raw_bg, opacity);
    const bool draw_bg = ((bg_col >> 24) & 0xFFu) > 0u;
    const uint32_t border_col = apply_ui_opacity(
        opts.border_rgba ? opts.border_rgba : im_col32(236, 210, 148, 240), opacity);

    if (draw_bg) {
        const float sh_r = opts.show_compass ? (r + 14.0f) : (r + 2.0f);
        const ImVec2 sh0{cx - sh_r, cy - sh_r + 2.0f}, sh1{cx + sh_r, cy + sh_r + 4.0f};
        g_ui.add_rect_filled(dl, &sh0, &sh1, im_col32(6, 9, 14, static_cast<uint8_t>(110.0f * opacity)), sh_r, 0);
    } else if (opts.show_compass) {
        draw_ring_annulus(dl, cx, cy + 2.0f, r - 0.5f, r + 14.5f,
                          im_col32(6, 9, 14, static_cast<uint8_t>(95.0f * opacity)));
    }

    if (draw_bg) {
        const ImVec2 disc0{cx - r, cy - r}, disc1{cx + r, cy + r};
        g_ui.add_rect_filled(dl, &disc0, &disc1, bg_col, r, 0);
    }

    MapBoundsSnapshot bounds{};
    const bool have_bounds = world_hud_get_map_bounds(bounds) && bounds.valid &&
        bounds.size_x > 1e-3f && bounds.size_z > 1e-3f;
    MapTexturesSnapshot textures{};
    world_hud_get_map_textures(textures);

    const float zoom_m = std::clamp(opts.zoom_meters, 25.0f, 1200.0f);
    const float px_per_meter = (r * 2.0f) / zoom_m;
    const float map_rot = opts.rotate_with_heading ? opts.map_heading_rad : 0.0f;

    float center_x = opts.center_x;
    float center_z = opts.center_z;
    if (!opts.has_center && have_bounds) {
        center_x = bounds.min_x + bounds.size_x * 0.5f;
        center_z = bounds.min_z + bounds.size_z * 0.5f;
    }

    const MapTextureSlotSnapshot* chosen_tex = nullptr;
    const char* chosen_name = "none";
    if (opts.prefer_site_map && textures.site_map.available) {
        chosen_tex = &textures.site_map;
        chosen_name = "site_map";
    } else if (opts.fallback_to_minimap && textures.minimap.available) {
        chosen_tex = &textures.minimap;
        chosen_name = "minimap";
    } else if (!opts.prefer_site_map && textures.site_map.available && opts.fallback_to_minimap) {
        chosen_tex = &textures.site_map;
        chosen_name = "site_map";
    }

    bool textured = false;
    MapCurrentSnapshot cur_map{};
    const bool map_loaded = world_hud_get_map_current(cur_map) && cur_map.valid && cur_map.loaded;
    if (map_loaded && chosen_tex && world_hud_validate_live_map_texture(*chosen_tex) &&
        have_bounds && g_map_circle_textured_active.load(std::memory_order_acquire)) {
        const uint32_t tex_tint = im_col32(255, 255, 255, static_cast<uint8_t>(255.0f * opacity));
        textured = draw_textured_circle_fan(dl, cx, cy, std::max(12.0f, r - 0.5f),
                                            center_x, center_z, px_per_meter, map_rot,
                                            bounds, *chosen_tex, tex_tint);
    }
    if (textured) {
        if (source_used_out) *source_used_out = chosen_name;
    } else {
        // Subtle radar grid & inner ring fallback when waiting for texture capture or in menu preview.
        const ImVec2 mid0{cx - r * 0.56f, cy - r * 0.56f}, mid1{cx + r * 0.56f, cy + r * 0.56f};
        g_ui.add_rect_filled(dl, &mid0, &mid1,
                             apply_ui_opacity(im_col32(52, 62, 74, 96), opacity), r * 0.56f, 0);
        const ImVec2 hx0{cx - r + 10.0f, cy - 0.5f}, hx1{cx + r - 10.0f, cy + 0.5f};
        const ImVec2 hy0{cx - 0.5f, cy - r + 10.0f}, hy1{cx + 0.5f, cy + r - 10.0f};
        const uint32_t grid_col = apply_ui_opacity(im_col32(132, 146, 166, 76), opacity);
        g_ui.add_rect_filled(dl, &hx0, &hx1, grid_col, 0.0f, 0);
        g_ui.add_rect_filled(dl, &hy0, &hy1, grid_col, 0.0f, 0);
    }

    if (opts.show_compass) {
        draw_ring_annulus(dl, cx, cy, r + 1.5f, r + 12.2f,
                          apply_ui_opacity(im_col32(18, 22, 29, 236), opacity));
        draw_ring_annulus(dl, cx, cy, r + 12.0f, r + 13.7f, border_col);
    }
    draw_ring_annulus(dl, cx, cy, r - 1.0f, r + 1.8f, border_col);

    const float cos_r = std::cos(map_rot);
    const float sin_r = std::sin(map_rot);
    const auto world_to_circle = [&](float wx, float wz, float max_dist, float& ox, float& oy, bool clamp_rim) -> bool {
        const float dx = wx - center_x;
        const float dz = wz - center_z;
        float sx = (dx * cos_r + dz * sin_r) * px_per_meter;
        float sy = (-dx * sin_r + dz * cos_r) * px_per_meter;
        const float d = std::hypot(sx, sy);
        if (d > max_dist) {
            if (!clamp_rim) return false;
            const float s = max_dist / d;
            sx *= s;
            sy *= s;
        }
        ox = cx + sx;
        oy = cy + sy;
        return true;
    };

    if (opts.show_vehicles) {
        const std::vector<VehicleSnapshot> vehicles = world_hud_get_vehicles();
        const uint32_t vcol = apply_ui_opacity(
            opts.vehicle_rgba ? opts.vehicle_rgba : im_col32(250, 198, 72, 240), opacity);
        for (const VehicleSnapshot& v : vehicles) {
            if (!std::isfinite(v.pos_x) || !std::isfinite(v.pos_z)) continue;
            if (std::hypot(v.pos_x - center_x, v.pos_z - center_z) < 2.2f && v.active) continue;
            float px = 0.0f, py = 0.0f;
            if (world_to_circle(v.pos_x, v.pos_z, r - 6.0f, px, py, false)) {
                const ImVec2 o0{px - 4.0f, py - 4.0f}, o1{px + 4.0f, py + 4.0f};
                const ImVec2 i0{px - 2.6f, py - 2.6f}, i1{px + 2.6f, py + 2.6f};
                g_ui.add_rect_filled(dl, &o0, &o1, im_col32(14, 18, 24, 210), 4.0f, 0);
                g_ui.add_rect_filled(dl, &i0, &i1, vcol, 2.6f, 0);
            }
        }
    }

    if (opts.show_markers && markers && marker_count > 0) {
        for (size_t i = 0; i < marker_count; ++i) {
            const MapMarkerEntry& m = markers[i];
            if (!std::isfinite(m.x) || !std::isfinite(m.z)) continue;
            float px = 0.0f, py = 0.0f;
            if (world_to_circle(m.x, m.z, r - 6.0f, px, py, true)) {
                const uint32_t mcol = apply_ui_opacity(m.rgba ? m.rgba : im_col32(246, 86, 86, 255), opacity);
                const ImVec2 o0{px - 4.5f, py - 4.5f}, o1{px + 4.5f, py + 4.5f};
                const ImVec2 i0{px - 3.0f, py - 3.0f}, i1{px + 3.0f, py + 3.0f};
                g_ui.add_rect_filled(dl, &o0, &o1, im_col32(16, 18, 22, 230), 4.5f, 0);
                g_ui.add_rect_filled(dl, &i0, &i1, mcol, 3.0f, 0);
            }
        }
    }

    if (opts.show_player_arrow) {
        const float arrow_ang = (opts.has_player_yaw ? opts.player_yaw_rad : 0.0f) - map_rot;
        const float fx = std::sin(arrow_ang);
        const float fy = -std::cos(arrow_ang);
        const float rx = -fy;
        const float ry = fx;
        const float tip_x = cx + fx * 9.5f;
        const float tip_y = cy + fy * 9.5f;
        const float lw_x = cx - fx * 6.0f - rx * 5.8f;
        const float lw_y = cy - fy * 6.0f - ry * 5.8f;
        const float rw_x = cx - fx * 6.0f + rx * 5.8f;
        const float rw_y = cy - fy * 6.0f + ry * 5.8f;
        const float tail_x = cx - fx * 3.0f;
        const float tail_y = cy - fy * 3.0f;
        const uint32_t outline_col = apply_ui_opacity(im_col32(14, 18, 24, 240), opacity);
        const uint32_t arrow_col = apply_ui_opacity(
            opts.player_rgba ? opts.player_rgba : im_col32(94, 224, 255, 255), opacity);
        draw_stepped_line(dl, tip_x, tip_y, lw_x, lw_y, outline_col, 4.2f);
        draw_stepped_line(dl, tip_x, tip_y, rw_x, rw_y, outline_col, 4.2f);
        draw_stepped_line(dl, lw_x, lw_y, tail_x, tail_y, outline_col, 3.6f);
        draw_stepped_line(dl, rw_x, rw_y, tail_x, tail_y, outline_col, 3.6f);
        draw_stepped_line(dl, tip_x, tip_y, lw_x, lw_y, arrow_col, 2.2f);
        draw_stepped_line(dl, tip_x, tip_y, rw_x, rw_y, arrow_col, 2.2f);
        draw_stepped_line(dl, lw_x, lw_y, tail_x, tail_y, arrow_col, 1.8f);
        draw_stepped_line(dl, rw_x, rw_y, tail_x, tail_y, arrow_col, 1.8f);
        const ImVec2 c0{cx - 2.8f, cy - 2.8f}, c1{cx + 2.8f, cy + 2.8f};
        g_ui.add_rect_filled(dl, &c0, &c1, arrow_col, 2.8f, 0);
    }

    if (opts.show_compass) {
        constexpr float kDegToRad = 0.01745329251994329577f;
        const uint32_t major_tick_col = apply_ui_opacity(im_col32(236, 210, 148, 220), opacity);
        const uint32_t minor_tick_col = apply_ui_opacity(im_col32(158, 168, 182, 165), opacity);
        for (int deg = 0; deg < 360; deg += 15) {
            if (deg % 90 == 0) continue;
            const float a = static_cast<float>(deg) * kDegToRad - map_rot;
            const float sx = std::sin(a);
            const float sy = -std::cos(a);
            const bool intercardinal = (deg % 45 == 0);
            const float r0 = intercardinal ? (r + 3.2f) : (r + 5.8f);
            const float r1 = r + 11.2f;
            draw_stepped_line(dl, cx + sx * r0, cy + sy * r0, cx + sx * r1, cy + sy * r1,
                              intercardinal ? major_tick_col : minor_tick_col, intercardinal ? 1.8f : 1.2f);
        }
        if (g_ui.draw_text) {
            constexpr float kPi = 3.14159265358979323846f;
            struct CardinalSpec { const char* label; float az; uint32_t col; };
            const CardinalSpec cardinals[4] = {
                {"N", 0.0f,        apply_ui_opacity(im_col32(252, 92, 74, 255), opacity)},
                {"E", kPi * 0.5f,  apply_ui_opacity(im_col32(236, 226, 200, 245), opacity)},
                {"S", kPi,         apply_ui_opacity(im_col32(236, 226, 200, 245), opacity)},
                {"W", -kPi * 0.5f, apply_ui_opacity(im_col32(236, 226, 200, 245), opacity)},
            };
            const float r_lbl = r + 7.2f;
            const float fsz = std::max(11.0f, ctx->font_sz * 0.85f);
            for (const auto& c : cardinals) {
                const float a = c.az - map_rot;
                const float lx = cx + std::sin(a) * r_lbl;
                const float ly = cy - std::cos(a) * r_lbl;
                float tw = fsz * 0.56f;
                float th = fsz;
                if (g_ui.measure_text) {
                    const ImVec2 m = unpack_vec2(g_ui.measure_text(4, c.label, 24.0f));
                    if (std::isfinite(m.x) && m.x > 1.0f) tw = m.x;
                    if (std::isfinite(m.y) && m.y > 1.0f) th = m.y;
                }
                g_ui.draw_text(4, pack_vec2({lx - tw * 0.5f, ly - th * 0.52f}), c.label, 24.0f, c.col);
            }
        }
        if (opts.rotate_with_heading) {
            draw_stepped_line(dl, cx, cy - r - 14.5f, cx, cy - r - 10.5f,
                              apply_ui_opacity(im_col32(252, 212, 96, 255), opacity), 2.4f);
        }
    } else if (opts.show_north) {
        const float nx = cx - sin_r * (r - 2.0f);
        const float ny = cy - cos_r * (r - 2.0f);
        const ImVec2 np0{nx - 9.0f, ny - 9.0f}, np1{nx + 9.0f, ny + 9.0f};
        const ImVec2 ni0{nx - 7.5f, ny - 7.5f}, ni1{nx + 7.5f, ny + 7.5f};
        g_ui.add_rect_filled(dl, &np0, &np1, border_col, 9.0f, 0);
        g_ui.add_rect_filled(dl, &ni0, &ni1, apply_ui_opacity(im_col32(22, 26, 34, 248), opacity), 7.5f, 0);
        if (g_ui.draw_text) {
            const float fsz = std::max(12.0f, ctx->font_sz);
            g_ui.draw_text(4, pack_vec2({nx - fsz * 0.28f, ny - fsz * 0.56f}), "N", 16.0f,
                           apply_ui_opacity(im_col32(252, 92, 74, 255), opacity));
        }
    }

    if (!opts.top_label.empty()) {
        const float fsz = std::max(12.0f, ctx->font_sz * 0.92f);
        float tw = static_cast<float>(opts.top_label.size()) * fsz * 0.54f;
        float th = fsz;
        if (g_ui.measure_text) {
            const ImVec2 m = unpack_vec2(g_ui.measure_text(4, opts.top_label.c_str(), r * 1.45f));
            if (std::isfinite(m.x) && m.x > 1.0f) tw = m.x;
            if (std::isfinite(m.y) && m.y > 1.0f) th = m.y;
        }
        const float pill_w = std::clamp(tw + 18.0f, 54.0f, std::max(60.0f, r * 1.45f));
        const float pill_h = 19.0f;
        const float px0 = cx - pill_w * 0.5f;
        const float py0 = pos.y + 1.0f;
        const ImVec2 pb0{px0, py0}, pb1{px0 + pill_w, py0 + pill_h};
        const ImVec2 pi0{px0 + 1.2f, py0 + 1.2f}, pi1{px0 + pill_w - 1.2f, py0 + pill_h - 1.2f};
        g_ui.add_rect_filled(dl, &pb0, &pb1, border_col, pill_h * 0.5f, 0);
        g_ui.add_rect_filled(dl, &pi0, &pi1, apply_ui_opacity(im_col32(18, 22, 29, 244), opacity),
                             (pill_h - 2.4f) * 0.5f, 0);
        if (g_ui.draw_text) {
            g_ui.draw_text(4, pack_vec2({cx - tw * 0.5f, py0 + (pill_h - th) * 0.48f}),
                           opts.top_label.c_str(), pill_w - 8.0f,
                           apply_ui_opacity(im_col32(246, 236, 208, 255), opacity));
        }
    }

    const float total_w = (r + bezel) * 2.0f;
    const float total_h = top_extra + (r + bezel) * 2.0f + 2.0f;
    const bool hovered = !ctx->is_hud &&
        std::hypot(ctx->mouse_x - cx, ctx->mouse_y - cy) <= r + bezel;
    if (hovered) {
        if (rel_x_out) *rel_x_out = ctx->mouse_x - (cx - r);
        if (rel_y_out) *rel_y_out = ctx->mouse_y - (cy - r);
        if (hovered_out) *hovered_out = true;
    }
    const ImVec2 step{total_w, total_h};
    g_ui.dummy(&step);
    ctx->set_last_item(pos.x, pos.y, pos.x + total_w, pos.y + total_h);
    return hovered && ctx->mouse_clicked;
}

bool lua_ui_begin_scroll(void* user, const char* id, float height) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (!g_ui.begin_child || !g_ui.end_child || ctx->scroll_depth >= 4) return false;
    const float h = std::clamp(height, 40.0f, 900.0f);
    float clip_min = -1.0e6f;
    float clip_max = 1.0e6f;
    if (g_ui.get_cursor_screen_pos) {
        const ImVec2 scroll_pos = unpack_vec2(g_ui.get_cursor_screen_pos());
        clip_min = scroll_pos.y;
        clip_max = scroll_pos.y + h;
    }
    if (ctx->scroll_depth > 0) {
        clip_min = std::max(clip_min, ctx->scroll_clip_min_y[ctx->scroll_depth - 1]);
        clip_max = std::min(clip_max, ctx->scroll_clip_max_y[ctx->scroll_depth - 1]);
    }
    ctx->scroll_clip_min_y[ctx->scroll_depth] = clip_min;
    ctx->scroll_clip_max_y[ctx->scroll_depth] = clip_max;
    const ImVec2 sz{ctx->content_w, h};
    const bool visible = g_ui.begin_child(id ? id : "##dtui.scroll", &sz, 0, 0);
    ctx->saved_content_w[ctx->scroll_depth] = ctx->content_w;
    ++ctx->scroll_depth;
    ctx->content_w = std::max(120.0f, ctx->content_w - 14.0f);
    return visible;
}

void lua_ui_end_scroll(void* user) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    if (ctx->scroll_depth <= 0) return;
    --ctx->scroll_depth;
    ctx->content_w = ctx->saved_content_w[ctx->scroll_depth];
    if (g_ui.end_child) g_ui.end_child();
}

void lua_ui_separator(void* user) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    void* const draw_list = g_ui.get_window_draw_list();
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    const ImVec2 min_p{pos.x, pos.y + 3.0f};
    const ImVec2 max_p{pos.x + ctx->content_w, pos.y + 4.5f};
    g_ui.add_rect_filled(draw_list, &min_p, &max_p, im_col32(105, 126, 155, 140), 0.0f, 0);
    const ImVec2 step{ctx->content_w, 8.0f};
    g_ui.dummy(&step);
}

void lua_ui_same_line(void* user, float spacing) {
    (void)user;
    if (g_menu_same_line) g_menu_same_line(0.0f, spacing);
}

void lua_ui_spacer(void* user, float height) {
    auto* ctx = static_cast<LuaUiRenderContext*>(user);
    const ImVec2 step{ctx->content_w, std::max(0.0f, height)};
    g_ui.dummy(&step);
}

void render_lua_toasts(float view_w, float view_h) {
    (void)view_h;
    if (script_host_toast_count() == 0) return;
    const std::vector<UiToastEntry> toasts = script_host_active_toasts();
    if (toasts.empty() || !g_ui.imgui_begin || !g_ui.imgui_end || !g_ui.get_window_draw_list) return;

    const float vw = view_w > 0.0f ? view_w : 1920.0f;
    const ImVec2 pos{vw * 0.5f, 18.0f};
    const ImVec2 pivot{0.5f, 0.0f};
    if (g_ui.set_next_window_pos) g_ui.set_next_window_pos(&pos, 1, &pivot);

    if (g_ui.imgui_begin("##dtmod.toasts", nullptr, 0xE7)) {
        const float font_sz = std::max(12.0f, g_ui.get_font_size());
        const float card_w = std::clamp(vw * 0.26f, 280.0f, 440.0f);
        const float pad_x = font_sz * 0.75f;
        const float pad_y = font_sz * 0.42f;
        const float accent_w = 5.0f;
        const float text_w = std::max(140.0f, card_w - pad_x * 2.0f - accent_w);
        void* const draw_list = g_ui.get_window_draw_list();

        for (const UiToastEntry& toast : toasts) {
            const float fade = (toast.remaining_sec < 0.45f)
                ? std::clamp(toast.remaining_sec / 0.45f, 0.0f, 1.0f)
                : 1.0f;
            const unsigned int bg_alpha = static_cast<unsigned int>(235.0f * fade);
            const unsigned int fg_alpha = static_cast<unsigned int>(255.0f * fade);

            uint32_t accent = im_col32(46, 98, 152, fg_alpha);   // info
            if (toast.kind == 1) accent = im_col32(34, 148, 86, fg_alpha);       // ok
            else if (toast.kind == 2) accent = im_col32(196, 128, 22, fg_alpha); // warn
            else if (toast.kind == 3) accent = im_col32(188, 42, 42, fg_alpha);  // error

            const ImVec2 card_pos = unpack_vec2(g_ui.get_cursor_screen_pos());
            const float text_h = std::max(font_sz, unpack_vec2(g_ui.measure_text(4, toast.message.c_str(), text_w)).y);
            const float card_h = pad_y * 2.0f + text_h;

            const ImVec2 bg_min{card_pos.x, card_pos.y};
            const ImVec2 bg_max{card_pos.x + card_w, card_pos.y + card_h};
            const ImVec2 bar_max{card_pos.x + accent_w, card_pos.y + card_h};

            g_ui.add_rect_filled(draw_list, &bg_min, &bg_max, im_col32(238, 232, 212, bg_alpha), 5.0f, 0);
            g_ui.add_rect_filled(draw_list, &bg_min, &bar_max, accent, 2.0f, 0);
            g_ui.draw_text(4, pack_vec2({card_pos.x + accent_w + pad_x * 0.8f, card_pos.y + pad_y}),
                           toast.message.c_str(), text_w, im_col32(24, 28, 36, fg_alpha));

            const ImVec2 step{card_w, card_h + font_sz * 0.35f};
            g_ui.dummy(&step);
        }
    }
    g_ui.imgui_end();
}

void render_mod_toolbar(float view_w, float view_h) {
    if (script_host_toolbar_count() == 0) return;
    const std::vector<UiToolbarEntry> items = script_host_list_toolbar_items();
    if (items.empty() || !g_ui.imgui_begin || !g_ui.imgui_end) return;
    MenuButton btn_fn = active_menu_button_fn();
    if (!btn_fn) return;

    const float vw = view_w > 0.0f ? view_w : 1920.0f;
    const float vh = view_h > 0.0f ? view_h : 1080.0f;
    const ImVec2 pos{vw * 0.5f, vh - 14.0f};
    const ImVec2 pivot{0.5f, 1.0f};
    if (g_ui.set_next_window_pos) g_ui.set_next_window_pos(&pos, 1, &pivot);

    if (g_ui.imgui_begin("##dtmod.toolbar", nullptr, 0xE7)) {
        const float font_sz = std::max(12.0f, g_ui.get_font_size());
        const int theme_kind = g_ui.panel_theme_kind();
        alignas(16) unsigned char frame_state[256]{};
        g_ui.panel_frame_begin(frame_state, theme_kind, 0.92f, false, false);
        for (size_t i = 0; i < items.size(); ++i) {
            if (i > 0 && g_menu_same_line) g_menu_same_line(0.0f, font_sz * 0.35f);
            const std::string lbl = items[i].label + "##dtmod.tb." + encode_hex(items[i].key);
            if (btn_fn(lbl.c_str(), theme_kind, items[i].active, 0.80f, nullptr)) {
                script_host_click_toolbar_item(items[i].key);
            }
        }
        g_ui.panel_frame_end(frame_state);
    }
    g_ui.imgui_end();
}

bool g_onboarding_dismissed = false;
bool g_onboarding_telemetry_checked = true;  // Checked by default in First-Run UI; actual telemetry stays off until user clicks Continue.

void render_onboarding_modal(float view_w, float view_h) {
    if (g_onboarding_dismissed || g_onboarding_mode.empty()) return;
    if (!g_ui.imgui_begin || !g_ui.imgui_end || !g_ui.panel_frame_begin || !g_ui.panel_frame_end ||
        !g_ui.draw_text || !g_ui.measure_text || !g_ui.get_font_size || !g_ui.dummy) {
        return;
    }
    MenuButton btn_fn = active_menu_button_fn();
    if (!btn_fn) return;

    const float vw = view_w > 0.0f ? view_w : 1920.0f;
    const float vh = view_h > 0.0f ? view_h : 1080.0f;
    const float modal_w = std::clamp(vw * 0.44f, 480.0f, 680.0f);
    const ImVec2 pos{vw * 0.5f, vh * 0.5f};
    const ImVec2 pivot{0.5f, 0.5f};
    if (g_ui.set_next_window_pos) g_ui.set_next_window_pos(&pos, 1, &pivot);
    const ImVec2 sz{modal_w, 0.0f};
    if (g_ui.set_next_window_size) g_ui.set_next_window_size(&sz, 1);

    // Non-moving, auto-resizing, titlebarless warm-paper modal centered in Main Menu.
    if (g_ui.imgui_begin("##dtmod.onboarding_modal", nullptr, 0xE7)) {
        const float font_sz = std::max(13.0f, g_ui.get_font_size());
        const int theme_kind = g_ui.panel_theme_kind();
        alignas(16) unsigned char frame_state[256]{};
        g_ui.panel_frame_begin(frame_state, theme_kind, 0.98f, false, false);

        const float content_w = std::max(380.0f, modal_w - font_sz * 2.8f);
        const bool is_first_run = (g_onboarding_mode == "FIRST_RUN");
        const std::string ver = !g_onboarding_version.empty()
            ? g_onboarding_version
            : std::string(MODLOADER_VERSION);
        const std::string heading = is_first_run
            ? ("DIRTTOWN MODLOADER v" + ver + " — WELCOME")
            : ("DIRTTOWN MODLOADER — WHAT'S NEW IN v" + ver);

        draw_wrapped_line(2, heading, content_w, im_col32(28, 22, 17), font_sz * 0.45f);

        for (const std::string& bullet : g_onboarding_bullets) {
            draw_wrapped_line(4, "  - " + bullet, content_w, im_col32(42, 34, 27), font_sz * 0.25f);
        }

        if (is_first_run) {
            const ImVec2 sp1{content_w, font_sz * 0.45f};
            g_ui.dummy(&sp1);
            draw_wrapped_line(
                2,
                "Anonymous Crash Reporting & Telemetry (Optional)",
                content_w,
                im_col32(28, 22, 17),
                font_sz * 0.25f
            );
            draw_wrapped_line(
                4,
                "Off by default until you continue. When enabled, sends only ModLoader crashes, internal hook errors, and anonymous session health (version, mode, mod count). Never collects usernames, file paths, mod names, or saves.",
                content_w,
                im_col32(82, 72, 62),
                font_sz * 0.40f
            );
            const std::string chk_label = std::string(g_onboarding_telemetry_checked ? "[x] " : "[ ] ") +
                "Enable anonymous crash reporting & telemetry (optional)##dtmod.onb_chk";
            if (btn_fn(chk_label.c_str(), theme_kind, g_onboarding_telemetry_checked, 0.85f, nullptr)) {
                g_onboarding_telemetry_checked = !g_onboarding_telemetry_checked;
            }
            const ImVec2 sp2{content_w, font_sz * 0.45f};
            g_ui.dummy(&sp2);
            if (btn_fn("Continue##dtmod.onb_continue", theme_kind, true, 0.92f, nullptr)) {
                g_telemetry_enabled = g_onboarding_telemetry_checked;
                g_onboarding_dismissed = true;
                write_onboarding_choice_file(g_telemetry_enabled);
            }
        } else {
            const ImVec2 sp2{content_w, font_sz * 0.45f};
            g_ui.dummy(&sp2);
            if (btn_fn("Got it##dtmod.onb_ok", theme_kind, true, 0.92f, nullptr)) {
                g_onboarding_dismissed = true;
                write_onboarding_choice_file(g_telemetry_enabled, true);
            }
        }

        g_ui.panel_frame_end(frame_state);
    }
    g_ui.imgui_end();
}

void imgui_render_detour() {
    static thread_local bool in_detour = false;
    if (in_detour || !g_original_imgui_render) {
        if (g_original_imgui_render) g_original_imgui_render();
        return;
    }
    in_detour = true;
    try {
        float view_w = 0.0f;
        float view_h = 0.0f;
        const void* current_io = nullptr;
        if (g_ui.get_io) {
            current_io = g_ui.get_io();
            if (current_io) {
                const auto* io_bytes = static_cast<const unsigned char*>(current_io);
                float raw_w = 0.0f, raw_h = 0.0f;
                std::memcpy(&raw_w, io_bytes + 0x08, sizeof(float));
                std::memcpy(&raw_h, io_bytes + 0x0C, sizeof(float));
                if (std::isfinite(raw_w)) view_w = std::clamp(raw_w, 0.0f, 16384.0f);
                if (std::isfinite(raw_h)) view_h = std::clamp(raw_h, 0.0f, 16384.0f);
            }
        }

        // Skip secondary / offscreen ImGui contexts (e.g. paper textures) so Lua UI and dt
        // only run on the primary game viewport context.
        if (current_io) {
            const float area = view_w * view_h;
            if (!g_primary_imgui_io) {
                if (area >= 640.0f * 360.0f) {
                    g_primary_imgui_io = current_io;
                    g_primary_viewport_area = area;
                }
            } else if (current_io != g_primary_imgui_io) {
                in_detour = false;
                g_original_imgui_render();
                return;
            } else if (area > g_primary_viewport_area) {
                g_primary_viewport_area = area;
            }
        }

        // Deduplicate multiple ImGui::Render() passes within the same ImGui frame using
        // ImGuiContext::FrameCount (current_io == GImGui + 0x30) instead of a wall-clock threshold,
        // so high-FPS frames (< 1 ms) never skip drawing Lua panels or drop mouse clicks.
        if (current_io) {
            const auto* ctx_bytes = static_cast<const unsigned char*>(current_io) - 0x30;
            int32_t imgui_frame = 0;
            int32_t imgui_ended = -1;
            int32_t imgui_rendered = -1;
            std::memcpy(&imgui_frame, ctx_bytes + 0x04, sizeof(int32_t));
            std::memcpy(&imgui_ended, ctx_bytes + 0x08, sizeof(int32_t));
            std::memcpy(&imgui_rendered, ctx_bytes + 0x10, sizeof(int32_t));
            if (imgui_frame == g_last_imgui_frame_count ||
                imgui_ended == imgui_frame ||
                imgui_rendered == imgui_frame) {
                in_detour = false;
                g_original_imgui_render();
                return;
            }
            g_last_imgui_frame_count = imgui_frame;
        }

        // Compute build-independent frame delta via QueryPerformanceCounter without dropping frames.
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        float frame_dt = 1.0f / 60.0f;
        if (!g_qpc_initialized) {
            QueryPerformanceFrequency(&g_qpc_freq);
            g_qpc_last = now;
            g_qpc_initialized = true;
        } else if (g_qpc_freq.QuadPart > 0) {
            const double delta = static_cast<double>(now.QuadPart - g_qpc_last.QuadPart) /
                                 static_cast<double>(g_qpc_freq.QuadPart);
            g_qpc_last = now;
            if (std::isfinite(delta) && delta > 0.0) {
                frame_dt = std::clamp(static_cast<float>(delta), 0.0001f, 1.0f);
            }
        }

        ++g_frame_counter;
        FrameContext frame{};
        frame.frame = g_frame_counter;
        frame.in_menu = (g_last_main_menu_frame == g_frame_counter);
        frame.dt = frame_dt;
        frame.width = view_w;
        frame.height = view_h;

        const unsigned int panel_count = script_host_panel_count();
        const bool game_fg = is_game_foreground();
        frame.focused = game_fg;
        if (panel_count > 0) {
            const bool lua_hotkey = game_fg &&
                (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 &&
                (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
            if (lua_hotkey && !g_prev_lua_ui_hotkey) {
                script_host_toggle_ui_visible();
                if (!script_host_is_ui_visible()) {
                    g_ui_cursor_mode.store(false, std::memory_order_release);
                }
            }
            g_prev_lua_ui_hotkey = lua_hotkey;
        } else {
            g_prev_lua_ui_hotkey = false;
        }

        // Ctrl+F12 toggles in-game UI cursor mode during gameplay (releases SDL relative mouse mode
        // so players can click/drag Lua panels without pausing via Esc).
        if (g_cursor_hook_active.load(std::memory_order_acquire)) {
            if (frame.in_menu || !game_fg) {
                g_ui_cursor_mode.store(false, std::memory_order_release);
                g_prev_cursor_hotkey = false;
                g_prev_cursor_esc = false;
            } else {
                const bool cursor_hotkey =
                    (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 &&
                    (GetAsyncKeyState(VK_F12) & 0x8000) != 0;
                if (cursor_hotkey && !g_prev_cursor_hotkey) {
                    const bool next = !g_ui_cursor_mode.load(std::memory_order_acquire);
                    g_ui_cursor_mode.store(next, std::memory_order_release);
                    log_line("INFO", "in-game cursor mode %s (Ctrl+F12)", next ? "ON" : "OFF");
                }
                g_prev_cursor_hotkey = cursor_hotkey;

                const bool esc_now = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
                if (esc_now && !g_prev_cursor_esc && g_ui_cursor_mode.load(std::memory_order_acquire)) {
                    g_ui_cursor_mode.store(false, std::memory_order_release);
                }
                g_prev_cursor_esc = esc_now;
            }
        }

        bool want_text_input = false;
        float ui_mouse_x = -1.0e6f;
        float ui_mouse_y = -1.0e6f;
        bool ui_mouse_down = false;
        if (current_io) {
            const auto* io_bytes = static_cast<const uint8_t*>(current_io);
            want_text_input = (io_bytes[0xCB] != 0);
            float mx = -1.0e6f, my = -1.0e6f;
            std::memcpy(&mx, io_bytes + 0xF8, sizeof(float));
            std::memcpy(&my, io_bytes + 0xFC, sizeof(float));
            if (std::isfinite(mx) && std::isfinite(my)) {
                ui_mouse_x = mx;
                ui_mouse_y = my;
            }
            ui_mouse_down = (io_bytes[0x100] != 0);
        }
        const bool ui_mouse_clicked = ui_mouse_down && !g_prev_ui_mouse_down;
        g_prev_ui_mouse_down = ui_mouse_down;
        g_last_ui_mouse_x = ui_mouse_x;
        g_last_ui_mouse_y = ui_mouse_y;
        g_last_ui_mouse_down = ui_mouse_down;
        g_last_ui_mouse_clicked = ui_mouse_clicked;
        g_last_ui_view_w = view_w;
        g_last_ui_view_h = view_h;
        if (!ui_mouse_down) {
            g_active_slider_id.clear();
            g_active_drag_id.clear();
        }
        ++g_ui_blink_tick;
        g_vk_shift_down = game_fg && ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);
        g_vk_ctrl_down = game_fg && ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0);
        g_vk_alt_down = game_fg && ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0);
        const bool poll_keys = game_fg && (!g_focused_input_id.empty() || !g_listening_keybind_id.empty());
        g_vk_pressed_frame.fill(false);
        if (poll_keys) {
            for (int vk = 0x08; vk < 0xE0; ++vk) {
                const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
                if (down && !g_prev_vk_down[vk]) g_vk_pressed_frame[vk] = true;
                g_prev_vk_down[vk] = down;
            }
            want_text_input = true;
        } else {
            g_prev_vk_down.fill(false);
        }
        script_host_poll_panel_hotkeys(game_fg, frame.in_menu, want_text_input);

        sim_input_on_frame_begin(frame.in_menu);
        world_hud_on_frame_begin(frame.in_menu, view_w, view_h);
        script_host_dispatch_frame(frame);

        const bool ui_active = g_in_game_ui_active.load(std::memory_order_acquire);
        if (panel_count > 0 && ui_active && script_host_is_ui_visible()) {
            LuaUiRenderContext render_ctx{};
            render_ctx.view_w = view_w;
            render_ctx.view_h = view_h;
            render_ctx.mouse_x = ui_mouse_x;
            render_ctx.mouse_y = ui_mouse_y;
            render_ctx.mouse_down = ui_mouse_down;
            render_ctx.mouse_clicked = ui_mouse_clicked;
            UiDrawBridge bridge{};
            bridge.user = &render_ctx;
            bridge.begin_panel = &lua_ui_begin_panel;
            bridge.end_panel = &lua_ui_end_panel;
            bridge.text = &lua_ui_text;
            bridge.header = &lua_ui_header;
            bridge.button = &lua_ui_button;
            bridge.small_button = &lua_ui_small_button;
            bridge.progress = &lua_ui_progress;
            bridge.progress_colored = &lua_ui_progress_colored;
            bridge.slider_track = &lua_ui_slider_track;
            bridge.selectable = &lua_ui_selectable;
            bridge.segmented = &lua_ui_segmented;
            bridge.drag_number = &lua_ui_drag_number;
            bridge.input_text = &lua_ui_input_text;
            bridge.text_box = &lua_ui_text_box;
            bridge.combobox = &lua_ui_combobox;
            bridge.begin_tab_view = &lua_ui_begin_tab_view;
            bridge.end_tab_view = &lua_ui_end_tab_view;
            bridge.keybind = &lua_ui_keybind;
            bridge.table = &lua_ui_table;
            bridge.begin_card = &lua_ui_begin_card;
            bridge.end_card = &lua_ui_end_card;
            bridge.begin_columns = &lua_ui_begin_columns;
            bridge.next_column = &lua_ui_next_column;
            bridge.end_columns = &lua_ui_end_columns;
            bridge.plot = &lua_ui_plot;
            bridge.canvas = &lua_ui_canvas;
            bridge.pixel_image = &lua_ui_pixel_image;
            bridge.dynamic_image = &lua_ui_dynamic_image;
            bridge.map_circle = &lua_ui_map_circle;
            bridge.row = &lua_ui_row;
            bridge.badge = &lua_ui_badge;
            bridge.banner = &lua_ui_banner;
            bridge.color_swatch = &lua_ui_color_swatch;
            bridge.begin_scroll = &lua_ui_begin_scroll;
            bridge.end_scroll = &lua_ui_end_scroll;
            bridge.is_hovered = &lua_ui_is_hovered;
            bridge.tooltip = &lua_ui_tooltip;
            bridge.separator = &lua_ui_separator;
            bridge.same_line = &lua_ui_same_line;
            bridge.spacer = &lua_ui_spacer;
            script_host_render_ui_panels(bridge);
        }
        if (ui_active && script_host_is_ui_visible()) {
            render_mod_toolbar(view_w, view_h);
        }
        if (ui_active && frame.in_menu) {
            render_onboarding_modal(view_w, view_h);
        }
        if (ui_active && !frame.in_menu && g_native_menu_active.load(std::memory_order_acquire)) {
            const bool esc_open_now = (g_last_esc_menu_frame == g_frame_counter);
            if (esc_open_now) {
                const bool hotkey_down = game_fg &&
                    (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 &&
                    (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
                if (hotkey_down && !g_prev_hotkey_down) {
                    g_panel_open = !g_panel_open;
                    g_panel_opened_from_esc = g_panel_open;
                    if (!g_panel_open) g_config_mod_id.clear();
                }
                g_prev_hotkey_down = hotkey_down;
                if (g_panel_open) {
                    render_native_mods_panel();
                }
            } else if (g_panel_opened_from_esc) {
                g_panel_open = false;
                g_panel_opened_from_esc = false;
                g_config_mod_id.clear();
            }
        }
        if (ui_active) {
            render_lua_toasts(view_w, view_h);
        }
    } catch (...) {
        // Keep the game's render pass resilient to any unexpected failure.
    }
    in_detour = false;
    g_original_imgui_render();
}

bool native_hud_ui_ready() {
    return g_in_game_ui_active.load(std::memory_order_acquire) &&
        g_ui.get_cursor_screen_pos && g_ui.get_window_draw_list && g_ui.add_rect_filled &&
        g_ui.draw_text && g_ui.measure_text && g_ui.get_font_size && g_ui.dummy &&
        g_ui.get_content_region_avail && g_ui.panel_theme_kind;
}

void fill_native_hud_bridge(UiDrawBridge& bridge, LuaUiRenderContext& ctx, bool with_panel) {
    bridge.user = &ctx;
    bridge.begin_panel = with_panel ? &lua_ui_begin_panel : nullptr;
    bridge.end_panel = with_panel ? &lua_ui_end_panel : nullptr;
    bridge.text = &lua_ui_text;
    bridge.header = &lua_ui_header;
    bridge.button = &lua_ui_button;
    bridge.small_button = &lua_ui_small_button;
    bridge.progress = &lua_ui_progress;
    bridge.progress_colored = &lua_ui_progress_colored;
    bridge.slider_track = &lua_ui_slider_track;
    bridge.selectable = &lua_ui_selectable;
    bridge.segmented = &lua_ui_segmented;
    bridge.drag_number = &lua_ui_drag_number;
    bridge.input_text = &lua_ui_input_text;
    bridge.text_box = &lua_ui_text_box;
    bridge.combobox = &lua_ui_combobox;
    bridge.begin_tab_view = &lua_ui_begin_tab_view;
    bridge.end_tab_view = &lua_ui_end_tab_view;
    bridge.keybind = &lua_ui_keybind;
    bridge.table = &lua_ui_table;
    bridge.begin_card = &lua_ui_begin_card;
    bridge.end_card = &lua_ui_end_card;
    bridge.begin_columns = &lua_ui_begin_columns;
    bridge.next_column = &lua_ui_next_column;
    bridge.end_columns = &lua_ui_end_columns;
    bridge.plot = &lua_ui_plot;
    bridge.canvas = &lua_ui_canvas;
    bridge.pixel_image = &lua_ui_pixel_image;
    bridge.dynamic_image = &lua_ui_dynamic_image;
    bridge.map_circle = &lua_ui_map_circle;
    bridge.row = &lua_ui_row;
    bridge.badge = &lua_ui_badge;
    bridge.banner = &lua_ui_banner;
    bridge.color_swatch = &lua_ui_color_swatch;
    bridge.begin_scroll = &lua_ui_begin_scroll;
    bridge.end_scroll = &lua_ui_end_scroll;
    bridge.is_hovered = &lua_ui_is_hovered;
    bridge.tooltip = &lua_ui_tooltip;
    bridge.separator = &lua_ui_separator;
    bridge.same_line = &lua_ui_same_line;
    bridge.spacer = &lua_ui_spacer;
}

void render_mod_config_view(float avail_w, float font_sz, int theme_kind) {
    const ImVec2 gap{avail_w, font_sz * 0.28f};
    g_ui.dummy(&gap);
    const std::string heading = "CONFIG  •  " + (g_config_mod_title.empty() ? to_utf8_lossy(g_config_mod_id) : g_config_mod_title);
    draw_wrapped_line(2, heading, avail_w, kInkPrimary, font_sz * 0.14f);
    draw_wrapped_line(4, "Changes save automatically and apply live.", avail_w, kInkMuted, font_sz * 0.30f);

    const float list_h = std::clamp(font_sz * 17.0f, 220.0f, 440.0f);
    const ImVec2 child_sz{avail_w, list_h};
    if (g_ui.begin_child("##modloader.mod_cfg_scroll", &child_sz, 0, 0)) {
        const ImVec2 inner = unpack_vec2(g_ui.get_content_region_avail());
        const ImVec2 start_pos = unpack_vec2(g_ui.get_cursor_screen_pos());
        LuaUiRenderContext ctx{};
        ctx.is_hud = false;
        ctx.theme_kind = theme_kind;
        ctx.font_sz = font_sz;
        ctx.content_w = std::max(200.0f, inner.x - 10.0f);
        ctx.view_w = g_last_ui_view_w;
        ctx.view_h = g_last_ui_view_h;
        ctx.mouse_x = g_last_ui_mouse_x;
        ctx.mouse_y = g_last_ui_mouse_y;
        ctx.mouse_down = g_last_ui_mouse_down;
        ctx.mouse_clicked = g_last_ui_mouse_clicked;
        ctx.panel_min_x = start_pos.x;
        ctx.panel_min_y = start_pos.y;
        ctx.panel_max_x = start_pos.x + ctx.content_w;
        ctx.panel_max_y = start_pos.y + list_h;
        UiDrawBridge bridge{};
        fill_native_hud_bridge(bridge, ctx, false);
        script_host_render_mod_config(g_config_mod_id, bridge);
        while (ctx.col_depth > 0) lua_ui_end_columns(&ctx);
        while (ctx.card_depth > 0) lua_ui_end_card(&ctx);
        while (ctx.tab_view_depth > 0) lua_ui_end_tab_view(&ctx);
        while (ctx.scroll_depth > 0) {
            --ctx.scroll_depth;
            ctx.content_w = ctx.saved_content_w[ctx.scroll_depth];
            if (g_ui.end_child) g_ui.end_child();
        }
    }
    g_ui.end_child();
}

} // namespace

bool ui_get_cursor_screen_pos(float& x_out, float& y_out) {
    if (!g_in_game_ui_active.load(std::memory_order_acquire) || !g_ui.get_cursor_screen_pos) return false;
    const ImVec2 pos = unpack_vec2(g_ui.get_cursor_screen_pos());
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y)) return false;
    x_out = pos.x;
    y_out = pos.y;
    return true;
}

void* ui_get_window_draw_list() {
    if (!g_in_game_ui_active.load(std::memory_order_acquire) || !g_ui.get_window_draw_list) return nullptr;
    return g_ui.get_window_draw_list();
}

void ui_draw_map_marker(void* draw_list, float px, float py, uint32_t rgba, const char* label) {
    if (!draw_list || !g_ui.add_rect_filled) return;
    const float r = 5.0f;
    const float o = r + 1.5f;
    const ImVec2 out_min{px - o, py - o};
    const ImVec2 out_max{px + o, py + o};
    g_ui.add_rect_filled(draw_list, &out_min, &out_max, im_col32(18, 20, 24, 230), o, 0);
    const ImVec2 dot_min{px - r, py - r};
    const ImVec2 dot_max{px + r, py + r};
    g_ui.add_rect_filled(draw_list, &dot_min, &dot_max, rgba, r, 0);
    if (!label || !*label || !g_ui.measure_text || !g_ui.draw_text) return;
    const ImVec2 sz = unpack_vec2(g_ui.measure_text(4, label, 220.0f));
    if (!std::isfinite(sz.x) || !std::isfinite(sz.y)) return;
    const float pad_x = 4.0f;
    const float pad_y = 1.5f;
    const ImVec2 pill_min{px + o + 3.0f, py - sz.y * 0.5f - pad_y};
    const ImVec2 pill_max{pill_min.x + sz.x + pad_x * 2.0f, pill_min.y + sz.y + pad_y * 2.0f};
    g_ui.add_rect_filled(draw_list, &pill_min, &pill_max, im_col32(238, 232, 212, 225), 3.0f, 0);
    g_ui.draw_text(4, pack_vec2({pill_min.x + pad_x, pill_min.y + pad_y}), label, 220.0f, im_col32(24, 28, 36));
}

void ui_run_native_hud_extend(int slot, float view_w, float view_h) {
    if (!native_hud_ui_ready()) return;
    LuaUiRenderContext ctx{};
    ctx.view_w = view_w;
    ctx.view_h = view_h;
    ctx.is_hud = true;
    ctx.font_sz = std::max(12.0f, g_ui.get_font_size());
    ctx.theme_kind = g_ui.panel_theme_kind();
    const ImVec2 avail = unpack_vec2(g_ui.get_content_region_avail());
    ctx.content_w = std::isfinite(avail.x) ? std::clamp(avail.x, 180.0f, 420.0f) : 240.0f;
    UiDrawBridge bridge{};
    fill_native_hud_bridge(bridge, ctx, false);
    script_host_render_hud_extensions(slot, bridge);
}

bool ui_run_native_hud_replace(int slot, float view_w, float view_h,
                               uint8_t default_anchor, float default_x, float default_y, float default_width) {
    if (!native_hud_ui_ready() || !g_ui.imgui_begin || !g_ui.imgui_end ||
        !g_ui.panel_frame_begin || !g_ui.panel_frame_end || !g_ui.panel_header) {
        return false;
    }
    LuaUiRenderContext ctx{};
    ctx.view_w = view_w;
    ctx.view_h = view_h;
    UiDrawBridge bridge{};
    fill_native_hud_bridge(bridge, ctx, true);
    return script_host_render_hud_replacement(slot, bridge, default_anchor, default_x, default_y, default_width);
}

const RuntimeEvent* latest_resource_event_locked(const ActiveResource& resource) {
    for (auto event = g_api_events.rbegin(); event != g_api_events.rend(); ++event) {
        if (event->path == resource.path && event->mod_id == resource.mod_id &&
            event->mod == resource.mod) return &*event;
    }
    return nullptr;
}

std::wstring runtime_event_text(const RuntimeEvent* event) {
    if (!event) return L"Not accessed yet";
    const auto widen = [](const std::string& value) {
        std::wstring converted;
        if (!utf8_to_wide(value, converted)) converted = L"?";
        return converted;
    };
    std::wstring text = L"#" + std::to_wstring(event->sequence) + L" " + widen(event->type) +
        L" | " + widen(event->result) + L"/" + widen(event->source) + L" | " +
        std::to_wstring(event->bytes) + L" B | t+" +
        std::to_wstring(event->elapsed_ms / 1000) + L"s";
    if (!event->detail.empty()) {
        std::wstring detail = widen(event->detail);
        for (wchar_t& character : detail) {
            if (character < 32) character = L' ';
        }
        text += L" | " + detail;
    }
    return text;
}

COLORREF runtime_event_color(const RuntimeEvent* event) {
    if (!event) return RGB(128, 151, 176);
    if (event->result == "OVERRIDDEN" || event->result == "READ_OK") return RGB(119, 220, 165);
    if (event->result == "FALLBACK") return RGB(235, 190, 111);
    if (event->result == "READ_ERROR" || event->result == "ERROR") return RGB(255, 126, 126);
    return RGB(161, 178, 199);
}

LiveUiSnapshot capture_live_ui_snapshot() {
    LiveUiSnapshot snapshot;
    snapshot.mod_resource_calls = g_mod_resource_open_calls.load(std::memory_order_acquire);
    std::lock_guard<std::mutex> guard(g_state_mutex);
    snapshot.mod_data_valid = g_mod_data_valid;
    snapshot.api_state = g_resource_api_state;
    snapshot.parser_hook_state = g_parser_hook_state;
    snapshot.overlay_mode = g_overlay_mode;
    snapshot.mods = g_mods;
    for (ActiveMod& mod : snapshot.mods) {
        mod.confirmed = 0;
        mod.errors = 0;
        mod.pending = 0;
        mod.observed = 0;
        mod.parser_errors = 0;
    }
    snapshot.resources.reserve(g_resources.size());
    for (const ActiveResource& resource : g_resources) {
        LiveResourceSnapshot entry;
        entry.resource = resource;
        if (const RuntimeEvent* latest = latest_resource_event_locked(resource)) {
            entry.has_event = true;
            entry.latest_event = *latest;
        }
        snapshot.resources.push_back(std::move(entry));

        ++snapshot.counts.total;
        if (resource.successes) ++snapshot.counts.confirmed;
        if (resource.failures) ++snapshot.counts.errors;
        if (!resource.attempts) ++snapshot.counts.pending;
        else ++snapshot.counts.observed;
        snapshot.parser_errors_total += resource.parser_errors;

        const auto mod = std::find_if(snapshot.mods.begin(), snapshot.mods.end(),
            [&resource](const ActiveMod& item) {
                return item.name == resource.mod && item.id == resource.mod_id;
            });
        if (mod != snapshot.mods.end()) {
            if (resource.successes) ++mod->confirmed;
            if (resource.failures) ++mod->errors;
            if (!resource.attempts) ++mod->pending;
            else ++mod->observed;
            mod->parser_errors += resource.parser_errors;
        }
    }
    return snapshot;
}

static bool snapshot_resource_matches_filter(const LiveUiSnapshot& snapshot, const ActiveResource& resource, int filter) {
    if (filter != 0 && snapshot.api_state != "ACTIVE") return false;
    switch (filter) {
    case 1: return resource.state == "READ_ERROR" || resource.state == "READ_OK_WITH_ERRORS" ||
        resource.parser_errors > 0;
    case 2: return resource.state == "NOT_ACCESSED";
    case 3: return resource.state == "READ_OK" || resource.state == "READ_OK_WITH_ERRORS";
    default: return true;
    }
}

static bool snapshot_mod_matches_filter(const LiveUiSnapshot& snapshot, const ActiveMod& mod, int filter) {
    if (filter != 0 && snapshot.api_state != "ACTIVE") return false;
    switch (filter) {
    case 1: return mod.errors > 0 || mod.parser_errors > 0;
    case 2: return mod.pending > 0;
    case 3: return mod.confirmed > 0;
    default: return true;
    }
}

std::vector<int> filtered_snapshot_rows(const LiveUiSnapshot& snapshot, int filter) {
    std::vector<int> rows;
    for (size_t mod_index = 0; mod_index < snapshot.mods.size(); ++mod_index) {
        const ActiveMod& mod = snapshot.mods[mod_index];
        if (snapshot_mod_matches_filter(snapshot, mod, filter)) {
            rows.push_back(static_cast<int>(mod_index));
        }
        for (size_t resource_index = 0; resource_index < snapshot.resources.size(); ++resource_index) {
            const ActiveResource& resource = snapshot.resources[resource_index].resource;
            if (resource.mod_id == mod.id && resource.mod == mod.name &&
                snapshot_resource_matches_filter(snapshot, resource, filter)) {
                rows.push_back(static_cast<int>(snapshot.mods.size() + resource_index));
            }
        }
    }
    return rows;
}

namespace {

template <size_t N>
struct UiTarget {
    uintptr_t rva;
    unsigned char signature[N];
};

struct UiBuildProfile {
    UiTarget<8> menu_button;
    UiTarget<8> same_line;
    UiTarget<8> settings_setup;
    UiTarget<12> get_io;
    UiTarget<10> set_next_pos;
    UiTarget<10> set_next_size;
    UiTarget<8> imgui_begin;
    UiTarget<8> imgui_end;
    UiTarget<8> begin_child;
    UiTarget<8> end_child;
    UiTarget<8> panel_frame_begin;
    UiTarget<8> panel_frame_end;
    UiTarget<8> panel_theme_kind;
    UiTarget<8> panel_header;
    UiTarget<8> close_button;
    UiTarget<8> measure_text;
    UiTarget<8> draw_text;
    UiTarget<8> panel_footer;
    UiTarget<8> get_draw_list;
    UiTarget<8> get_font_size;
    UiTarget<8> get_cursor;
    UiTarget<8> set_cursor;
    UiTarget<8> get_avail;
    UiTarget<8> dummy;
    UiTarget<8> add_rect_filled;
    UiTarget<9> quit_branch;
    UiTarget<9> esc_menu_branch{};
};

constexpr UiBuildProfile kDemoUi{
    .menu_button = {0x00CDAD80, {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54}},
    .same_line = {0x0114E600, {0x48,0x8B,0x15,0xE1,0x9E,0xCB,0x00,0x48}},
    .settings_setup = {0x00CB7A00, {0x56,0x53,0x48,0x83,0xEC,0x48,0xC5,0xF8}},
    .get_io = {0x01145620, {0x48,0x8B,0x05,0xC1,0x2E,0xCC,0x00,0x48,0x83,0xC0,0x30,0xC3}},
    .set_next_pos = {0x01149090, {0x48,0x8B,0x05,0x51,0xF4,0xCB,0x00,0x48,0x8B,0x09}},
    .set_next_size = {0x011490D0, {0x48,0x8B,0x05,0x11,0xF4,0xCB,0x00,0x48,0x8B,0x09}},
    .imgui_begin = {0x01170050, {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54}},
    .imgui_end = {0x0117C970, {0x57,0x56,0x53,0x48,0x83,0xEC,0x30,0x48}},
    .begin_child = {0x0117FB90, {0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83}},
    .end_child = {0x0117CE00, {0x57,0x56,0x53,0x48,0x81,0xEC,0xA0,0x00}},
    .panel_frame_begin = {0x00CD8CD0, {0x53,0x48,0x83,0xEC,0x20,0x83,0x05,0x18}},
    .panel_frame_end = {0x00CDA600, {0x48,0x83,0xEC,0x28,0x80,0x39,0x00,0xC6}},
    .panel_theme_kind = {0x00CD86C0, {0x8B,0x05,0x2E,0xF8,0xF0,0x00,0x85,0xC0}},
    .panel_header = {0x00CB97D0, {0x41,0x56,0x41,0x55,0x41,0x54,0x55,0x57}},
    .close_button = {0x00CDBB40, {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54}},
    .measure_text = {0x00CB9640, {0x53,0x48,0x83,0xEC,0x50,0x48,0x89,0xD3}},
    .draw_text = {0x00CB9730, {0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83}},
    .panel_footer = {0x00CBA150, {0x56,0x53,0x48,0x81,0xEC,0xE8,0x00,0x00}},
    .get_draw_list = {0x01149290, {0x48,0x8B,0x05,0x51,0xF2,0xCB,0x00,0x48}},
    .get_font_size = {0x011492F0, {0x48,0x8B,0x05,0xF1,0xF1,0xCB,0x00,0xF3}},
    .get_cursor = {0x0114E6D0, {0x48,0x8B,0x05,0x11,0x9E,0xCB,0x00,0x48}},
    .set_cursor = {0x0114E6F0, {0x48,0x8B,0x05,0xF1,0x9D,0xCB,0x00,0x48}},
    .get_avail = {0x0114F230, {0x48,0x8B,0x15,0xB1,0x92,0xCB,0x00,0x48}},
    .dummy = {0x011DE9D0, {0x48,0x83,0xEC,0x38,0x48,0x8B,0x05,0x35}},
    .add_rect_filled = {0x011A8720, {0x53,0x48,0x83,0xEC,0x30,0x48,0x89,0xCB}},
    .quit_branch = {0x00C8CDB1, {0xE8,0xCA,0xDF,0x04,0x00,0x84,0xC0,0x74,0x0E}},
};

constexpr UiBuildProfile kFullUi27140130{
    .menu_button = {0x01296150, {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54}},
    .same_line = {0x0176E9C0, {0x48,0x8B,0x15,0x21,0x53,0xFB,0x00,0x48}},
    .settings_setup = {0x01266500, {0x56,0x53,0x48,0x83,0xEC,0x48,0xC5,0xF8}},
    .get_io = {0x017659E0, {0x48,0x8B,0x05,0x01,0xE3,0xFB,0x00,0x48,0x83,0xC0,0x30,0xC3}},
    .set_next_pos = {0x01769450, {0x48,0x8B,0x05,0x91,0xA8,0xFB,0x00,0x48,0x8B,0x09}},
    .set_next_size = {0x01769490, {0x48,0x8B,0x05,0x51,0xA8,0xFB,0x00,0x48,0x8B,0x09}},
    .imgui_begin = {0x01790410, {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54}},
    .imgui_end = {0x0179CD30, {0x57,0x56,0x53,0x48,0x83,0xEC,0x30,0x48}},
    .begin_child = {0x0179FF50, {0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83}},
    .end_child = {0x0179D1C0, {0x57,0x56,0x53,0x48,0x81,0xEC,0xA0,0x00}},
    .panel_frame_begin = {0x012941B0, {0x53,0x48,0x83,0xEC,0x20,0x83,0x05,0x04}},
    .panel_frame_end = {0x01295080, {0x48,0x83,0xEC,0x28,0x80,0x39,0x00,0xC6}},
    .panel_theme_kind = {0x01292660, {0x8B,0x05,0x5A,0xE2,0x26,0x01,0x85,0xC0}},
    .panel_header = {0x0126B890, {0x41,0x56,0x41,0x55,0x41,0x54,0x55,0x57}},
    .close_button = {0x01296BA0, {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54}},
    .measure_text = {0x0126B5F0, {0x53,0x48,0x83,0xEC,0x50,0x48,0x89,0xD3}},
    .draw_text = {0x0126B6E0, {0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83}},
    .panel_footer = {0x0126C210, {0x56,0x53,0x48,0x81,0xEC,0xE8,0x00,0x00}},
    .get_draw_list = {0x01769650, {0x48,0x8B,0x05,0x91,0xA6,0xFB,0x00,0x48}},
    .get_font_size = {0x017696B0, {0x48,0x8B,0x05,0x31,0xA6,0xFB,0x00,0xF3}},
    .get_cursor = {0x0176EA90, {0x48,0x8B,0x05,0x51,0x52,0xFB,0x00,0x48}},
    .set_cursor = {0x0176EAB0, {0x48,0x8B,0x05,0x31,0x52,0xFB,0x00,0x48}},
    .get_avail = {0x0176F5F0, {0x48,0x8B,0x15,0xF1,0x46,0xFB,0x00,0x48}},
    .dummy = {0x017FED90, {0x48,0x83,0xEC,0x38,0x48,0x8B,0x05,0x95}},
    .add_rect_filled = {0x017C8AE0, {0x53,0x48,0x83,0xEC,0x30,0x48,0x89,0xCB}},
    .quit_branch = {0x0121D94C, {0xE8,0xFF,0x87,0x07,0x00,0x84,0xC0,0x74,0x06}},
};

constexpr UiBuildProfile kFullUi27184849{
    .menu_button = {0x01308B90, {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54}},
    .same_line = {0x017E1D00, {0x48,0x8B,0x15,0x01,0xD8,0xFC,0x00,0x48}},
    .settings_setup = {0x012D8120, {0x56,0x53,0x48,0x83,0xEC,0x48,0xC5,0xF8}},
    .get_io = {0x017D8D20, {0x48,0x8B,0x05,0xE1,0x67,0xFD,0x00,0x48,0x83,0xC0,0x30,0xC3}},
    .set_next_pos = {0x017DC790, {0x48,0x8B,0x05,0x71,0x2D,0xFD,0x00,0x48,0x8B,0x09}},
    .set_next_size = {0x017DC7D0, {0x48,0x8B,0x05,0x31,0x2D,0xFD,0x00,0x48,0x8B,0x09}},
    .imgui_begin = {0x01803750, {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54}},
    .imgui_end = {0x01810070, {0x57,0x56,0x53,0x48,0x83,0xEC,0x30,0x48}},
    .begin_child = {0x01813290, {0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83}},
    .end_child = {0x01810500, {0x57,0x56,0x53,0x48,0x81,0xEC,0xA0,0x00}},
    .panel_frame_begin = {0x01306BF0, {0x53,0x48,0x83,0xEC,0x20,0x83,0x05,0xE4}},
    .panel_frame_end = {0x01307AC0, {0x48,0x83,0xEC,0x28,0x80,0x39,0x00,0xC6}},
    .panel_theme_kind = {0x013050A0, {0x8B,0x05,0x3A,0x70,0x28,0x01,0x85,0xC0}},
    .panel_header = {0x012DDD50, {0x41,0x56,0x41,0x55,0x41,0x54,0x55,0x57}},
    .close_button = {0x013095E0, {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54}},
    .measure_text = {0x012DDAB0, {0x53,0x48,0x83,0xEC,0x50,0x48,0x89,0xD3}},
    .draw_text = {0x012DDBA0, {0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83}},
    .panel_footer = {0x012DE6D0, {0x56,0x53,0x48,0x81,0xEC,0xE8,0x00,0x00}},
    .get_draw_list = {0x017DC990, {0x48,0x8B,0x05,0x71,0x2B,0xFD,0x00,0x48}},
    .get_font_size = {0x017DC9F0, {0x48,0x8B,0x05,0x11,0x2B,0xFD,0x00,0xF3}},
    .get_cursor = {0x017E1DD0, {0x48,0x8B,0x05,0x31,0xD7,0xFC,0x00,0x48}},
    .set_cursor = {0x017E1DF0, {0x48,0x8B,0x05,0x11,0xD7,0xFC,0x00,0x48}},
    .get_avail = {0x017E2930, {0x48,0x8B,0x15,0xD1,0xCB,0xFC,0x00,0x48}},
    .dummy = {0x018720D0, {0x48,0x83,0xEC,0x38,0x48,0x8B,0x05,0xF5}},
    .add_rect_filled = {0x0183BE20, {0x53,0x48,0x83,0xEC,0x30,0x48,0x89,0xCB}},
    .quit_branch = {0x0128F9F5, {0xE8,0x96,0x91,0x07,0x00,0x84,0xC0,0x74,0x08}},
    .esc_menu_branch = {0x0125CAC4, {0xE8,0xC7,0xC0,0x0A,0x00,0x84,0xC0,0x74,0xAA}},
};

constexpr const char* kEscMenuButtonLoopAob =
    "80 7B 0C 00 74 05 E8 ?? ?? ?? ?? "
    "C5 FA 7E 43 10 48 8D 8C 24 ?? ?? ?? ?? C5 F8 58 C6 "
    "C5 F8 13 84 24 ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "48 8B 0B C5 F8 10 DF 45 31 C0 BA 01 00 00 00 "
    "48 C7 44 24 20 00 00 00 00 E8 ?? ?? ?? ?? 84 C0 74";

bool g_external_ui_checked = false;
bool g_external_ui_loaded = false;
UiBuildProfile g_external_ui_profile{};

bool parse_compat_target_field(const std::string& json, const char* field, uintptr_t& rva_out, unsigned char* sig_out, size_t sig_len) {
    const std::string needle = std::string("\"") + field + "\"";
    const size_t pos = json.find(needle);
    if (pos == std::string::npos) return false;
    const size_t brace = json.find('{', pos);
    const size_t end_brace = (brace != std::string::npos) ? json.find('}', brace) : std::string::npos;
    if (brace == std::string::npos || end_brace == std::string::npos) return false;
    const std::string obj = json.substr(brace, end_brace - brace + 1);
    const size_t rva_k = obj.find("\"rva\"");
    const size_t bytes_k = obj.find("\"bytes\"");
    if (rva_k == std::string::npos || bytes_k == std::string::npos) return false;
    auto extract_str = [](const std::string& s, size_t key_pos) -> std::string {
        const size_t colon = s.find(':', key_pos);
        const size_t q1 = (colon != std::string::npos) ? s.find('"', colon + 1) : std::string::npos;
        const size_t q2 = (q1 != std::string::npos) ? s.find('"', q1 + 1) : std::string::npos;
        return (q1 != std::string::npos && q2 != std::string::npos) ? s.substr(q1 + 1, q2 - q1 - 1) : std::string{};
    };
    const std::string rva_s = extract_str(obj, rva_k);
    const std::string bytes_s = extract_str(obj, bytes_k);
    if (rva_s.empty() || bytes_s.empty()) return false;
    try {
        rva_out = static_cast<uintptr_t>(std::stoull(rva_s, nullptr, 16));
    } catch (...) {
        return false;
    }
    if (rva_out == 0 || rva_out >= 0x10000000) return false;
    std::vector<unsigned char> parsed;
    for (size_t i = 0; i < bytes_s.size(); ) {
        while (i < bytes_s.size() && bytes_s[i] == ' ') ++i;
        if (i + 1 >= bytes_s.size()) break;
        auto hex_val = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        };
        const int hi = hex_val(bytes_s[i]);
        const int lo = hex_val(bytes_s[i + 1]);
        if (hi < 0 || lo < 0) return false;
        parsed.push_back(static_cast<unsigned char>((hi << 4) | lo));
        i += 2;
    }
    if (parsed.size() < sig_len) return false;
    std::memcpy(sig_out, parsed.data(), sig_len);
    return true;
}

const UiBuildProfile* try_load_external_ui_profile() {
    if (g_external_ui_checked) return g_external_ui_loaded ? &g_external_ui_profile : nullptr;
    g_external_ui_checked = true;
    if (g_module_directory.empty() || g_game_executable_hash.size() != 64) return nullptr;
    std::wstring hash_w(g_game_executable_hash.begin(), g_game_executable_hash.end());
    const std::wstring path = g_module_directory + L"\\compat\\" + hash_w + L".json";
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return nullptr;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(file, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 65536) {
        CloseHandle(file);
        return nullptr;
    }
    std::string raw(static_cast<size_t>(sz.QuadPart), '\0');
    DWORD got = 0;
    const BOOL ok = ReadFile(file, raw.data(), static_cast<DWORD>(raw.size()), &got, nullptr);
    CloseHandle(file);
    if (!ok || got != raw.size()) return nullptr;
    if (raw.find(g_game_executable_hash) == std::string::npos) return nullptr;

    UiBuildProfile p{};
    const bool all_core =
        parse_compat_target_field(raw, "menu_button", p.menu_button.rva, p.menu_button.signature, 8) &&
        parse_compat_target_field(raw, "same_line", p.same_line.rva, p.same_line.signature, 8) &&
        parse_compat_target_field(raw, "settings_setup", p.settings_setup.rva, p.settings_setup.signature, 8) &&
        parse_compat_target_field(raw, "get_io", p.get_io.rva, p.get_io.signature, 12) &&
        parse_compat_target_field(raw, "set_next_pos", p.set_next_pos.rva, p.set_next_pos.signature, 10) &&
        parse_compat_target_field(raw, "set_next_size", p.set_next_size.rva, p.set_next_size.signature, 10) &&
        parse_compat_target_field(raw, "imgui_begin", p.imgui_begin.rva, p.imgui_begin.signature, 8) &&
        parse_compat_target_field(raw, "imgui_end", p.imgui_end.rva, p.imgui_end.signature, 8) &&
        parse_compat_target_field(raw, "begin_child", p.begin_child.rva, p.begin_child.signature, 8) &&
        parse_compat_target_field(raw, "end_child", p.end_child.rva, p.end_child.signature, 8) &&
        parse_compat_target_field(raw, "panel_frame_begin", p.panel_frame_begin.rva, p.panel_frame_begin.signature, 8) &&
        parse_compat_target_field(raw, "panel_frame_end", p.panel_frame_end.rva, p.panel_frame_end.signature, 8) &&
        parse_compat_target_field(raw, "panel_theme_kind", p.panel_theme_kind.rva, p.panel_theme_kind.signature, 8) &&
        parse_compat_target_field(raw, "panel_header", p.panel_header.rva, p.panel_header.signature, 8) &&
        parse_compat_target_field(raw, "close_button", p.close_button.rva, p.close_button.signature, 8) &&
        parse_compat_target_field(raw, "measure_text", p.measure_text.rva, p.measure_text.signature, 8) &&
        parse_compat_target_field(raw, "draw_text", p.draw_text.rva, p.draw_text.signature, 8) &&
        parse_compat_target_field(raw, "panel_footer", p.panel_footer.rva, p.panel_footer.signature, 8) &&
        parse_compat_target_field(raw, "get_draw_list", p.get_draw_list.rva, p.get_draw_list.signature, 8) &&
        parse_compat_target_field(raw, "get_font_size", p.get_font_size.rva, p.get_font_size.signature, 8) &&
        parse_compat_target_field(raw, "get_cursor", p.get_cursor.rva, p.get_cursor.signature, 8) &&
        parse_compat_target_field(raw, "set_cursor", p.set_cursor.rva, p.set_cursor.signature, 8) &&
        parse_compat_target_field(raw, "get_avail", p.get_avail.rva, p.get_avail.signature, 8) &&
        parse_compat_target_field(raw, "dummy", p.dummy.rva, p.dummy.signature, 8) &&
        parse_compat_target_field(raw, "add_rect_filled", p.add_rect_filled.rva, p.add_rect_filled.signature, 8) &&
        parse_compat_target_field(raw, "quit_branch", p.quit_branch.rva, p.quit_branch.signature, 9);
    if (!all_core) {
        log_line("WARN", "external compat profile %s incomplete; ignored", g_game_executable_hash.c_str());
        return nullptr;
    }
    parse_compat_target_field(raw, "esc_menu_branch", p.esc_menu_branch.rva, p.esc_menu_branch.signature, 9);
    g_external_ui_profile = p;
    g_external_ui_loaded = true;
    log_line("INFO", "loaded external UI compatibility profile for %s", g_game_executable_hash.c_str());
    return &g_external_ui_profile;
}

const UiBuildProfile* verified_ui_profile() {
    if (g_game_executable_hash == kSupportedGameSha256) return &kDemoUi;
    if (is_full_game_27140130(g_game_executable_hash)) return &kFullUi27140130;
    if (is_full_game_27184849(g_game_executable_hash)) return &kFullUi27184849;
    return try_load_external_ui_profile();
}

} // namespace

bool resolve_core_imgui_api() {
    if (g_ui.resolved) return true;
    const auto* profile = verified_ui_profile();
    auto* base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    if (!profile || !base) return false;

    const bool signatures_ok =
        verify_signature(base, profile->menu_button.rva, profile->menu_button.signature) &&
        verify_signature(base, profile->same_line.rva, profile->same_line.signature) &&
        verify_signature(base, profile->settings_setup.rva, profile->settings_setup.signature) &&
        verify_signature(base, profile->get_io.rva, profile->get_io.signature) &&
        verify_signature(base, profile->set_next_pos.rva, profile->set_next_pos.signature) &&
        verify_signature(base, profile->set_next_size.rva, profile->set_next_size.signature) &&
        verify_signature(base, profile->imgui_begin.rva, profile->imgui_begin.signature) &&
        verify_signature(base, profile->imgui_end.rva, profile->imgui_end.signature) &&
        verify_signature(base, profile->begin_child.rva, profile->begin_child.signature) &&
        verify_signature(base, profile->end_child.rva, profile->end_child.signature) &&
        verify_signature(base, profile->panel_frame_begin.rva, profile->panel_frame_begin.signature) &&
        verify_signature(base, profile->panel_frame_end.rva, profile->panel_frame_end.signature) &&
        verify_signature(base, profile->panel_theme_kind.rva, profile->panel_theme_kind.signature) &&
        verify_signature(base, profile->panel_header.rva, profile->panel_header.signature) &&
        verify_signature(base, profile->close_button.rva, profile->close_button.signature) &&
        verify_signature(base, profile->measure_text.rva, profile->measure_text.signature) &&
        verify_signature(base, profile->draw_text.rva, profile->draw_text.signature) &&
        verify_signature(base, profile->panel_footer.rva, profile->panel_footer.signature) &&
        verify_signature(base, profile->get_draw_list.rva, profile->get_draw_list.signature) &&
        verify_signature(base, profile->get_font_size.rva, profile->get_font_size.signature) &&
        verify_signature(base, profile->get_cursor.rva, profile->get_cursor.signature) &&
        verify_signature(base, profile->set_cursor.rva, profile->set_cursor.signature) &&
        verify_signature(base, profile->get_avail.rva, profile->get_avail.signature) &&
        verify_signature(base, profile->dummy.rva, profile->dummy.signature) &&
        verify_signature(base, profile->add_rect_filled.rva, profile->add_rect_filled.signature);
    if (!signatures_ok) return false;

    g_ui.raw_menu_button = reinterpret_cast<MenuButton>(base + profile->menu_button.rva);
    g_menu_same_line = reinterpret_cast<MenuSameLine>(base + profile->same_line.rva);
    g_ui.settings_setup = reinterpret_cast<SettingsWindowSetup>(base + profile->settings_setup.rva);
    g_ui.get_io = reinterpret_cast<ImGuiGetIOFn>(base + profile->get_io.rva);
    g_ui.set_next_window_pos = reinterpret_cast<ImGuiSetNextWindowPosFn>(base + profile->set_next_pos.rva);
    g_ui.set_next_window_size = reinterpret_cast<ImGuiSetNextWindowSizeFn>(base + profile->set_next_size.rva);
    g_ui.imgui_begin = reinterpret_cast<ImGuiBeginFn>(base + profile->imgui_begin.rva);
    g_ui.imgui_end = reinterpret_cast<ImGuiEndFn>(base + profile->imgui_end.rva);
    g_ui.begin_child = reinterpret_cast<ImGuiBeginChildFn>(base + profile->begin_child.rva);
    g_ui.end_child = reinterpret_cast<ImGuiEndChildFn>(base + profile->end_child.rva);
    g_ui.panel_frame_begin = reinterpret_cast<PanelFrameBeginFn>(base + profile->panel_frame_begin.rva);
    g_ui.panel_frame_end = reinterpret_cast<PanelFrameEndFn>(base + profile->panel_frame_end.rva);
    g_ui.panel_theme_kind = reinterpret_cast<PanelThemeKindFn>(base + profile->panel_theme_kind.rva);
    g_ui.panel_header = reinterpret_cast<PanelHeaderFn>(base + profile->panel_header.rva);
    g_ui.close_button = reinterpret_cast<CloseButtonFn>(base + profile->close_button.rva);
    g_ui.measure_text = reinterpret_cast<MeasureStyledTextFn>(base + profile->measure_text.rva);
    g_ui.draw_text = reinterpret_cast<DrawStyledTextFn>(base + profile->draw_text.rva);
    g_ui.panel_footer = reinterpret_cast<PanelFooterFn>(base + profile->panel_footer.rva);
    g_ui.get_window_draw_list = reinterpret_cast<GetWindowDrawListFn>(base + profile->get_draw_list.rva);
    g_ui.get_font_size = reinterpret_cast<GetFontSizeFn>(base + profile->get_font_size.rva);
    g_ui.get_cursor_screen_pos = reinterpret_cast<GetCursorScreenPosFn>(base + profile->get_cursor.rva);
    g_ui.set_cursor_screen_pos = reinterpret_cast<SetCursorScreenPosFn>(base + profile->set_cursor.rva);
    g_ui.get_content_region_avail = reinterpret_cast<GetContentRegionAvailFn>(base + profile->get_avail.rva);
    g_ui.dummy = reinterpret_cast<ImGuiDummyFn>(base + profile->dummy.rva);
    g_ui.add_rect_filled = reinterpret_cast<AddRectFilledFn>(base + profile->add_rect_filled.rva);
    g_ui.resolved = true;
    return true;
}

bool install_native_menu() {
    auto* base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    if (!base || !resolve_core_imgui_api()) {
        log_line("WARN", "native menu disabled: UI signature mismatch");
        return false;
    }

    const auto* profile = verified_ui_profile();
    if (!profile || !verify_signature(base, profile->quit_branch.rva, profile->quit_branch.signature)) {
        log_line("WARN", "native menu disabled: quit-branch signature mismatch");
        return false;
    }
    g_main_menu_quit_return = base + profile->quit_branch.rva + 5;
    g_esc_menu_button_return = nullptr;
    if (profile->esc_menu_branch.rva != 0 &&
        verify_signature(base, profile->esc_menu_branch.rva, profile->esc_menu_branch.signature)) {
        g_esc_menu_button_return = base + profile->esc_menu_branch.rva + 5;
        log_line("INFO", "in-game ESC pause menu MODS entry active (profile)");
    } else {
        uintptr_t esc_loop_rva = 0;
        size_t esc_hits = 0;
        if (scan_module_text_unique(GetModuleHandleW(nullptr), kEscMenuButtonLoopAob, esc_loop_rva, &esc_hits)) {
            const uintptr_t call_rva = esc_loop_rva + 0x42;
            if (base[call_rva] == 0xE8) {
                g_esc_menu_button_return = base + call_rva + 5;
                log_line("INFO", "in-game ESC pause menu MODS entry active (aob 0x%llX)",
                         static_cast<unsigned long long>(call_rva));
            }
        }
    }

    void* const button = base + profile->menu_button.rva;
    MH_STATUS status = MH_CreateHook(button, reinterpret_cast<void*>(&draw_menu_button),
                                     reinterpret_cast<void**>(&g_game_menu_button));
    if (status == MH_OK) {
        status = MH_EnableHook(button);
        if (status != MH_OK) MH_RemoveHook(button);
    }
    if (status != MH_OK) {
        log_line("WARN", "native menu hook failed (%d)", static_cast<int>(status));
        return false;
    }
    log_line("INFO", "native menu active");
    return true;
}

bool install_frame_ui_hook() {
    HMODULE module = GetModuleHandleW(nullptr);
    if (!module) return false;

    uintptr_t render_rva = 0;
    size_t match_count = 0;
    if (!scan_module_text_unique(module, kImGuiRenderAobPattern, render_rva, &match_count)) {
        log_line("WARN", "in-game frame hook unavailable (ImGui::Render AOB matches=%zu)", match_count);
        return false;
    }

    void* const render_target = reinterpret_cast<unsigned char*>(module) + render_rva;
    MH_STATUS status = MH_CreateHook(render_target, reinterpret_cast<void*>(&imgui_render_detour),
                                     reinterpret_cast<void**>(&g_original_imgui_render));
    if (status == MH_OK) {
        status = MH_EnableHook(render_target);
        if (status != MH_OK) MH_RemoveHook(render_target);
    }
    if (status != MH_OK) {
        log_line("WARN", "in-game frame hook failed (%d)", static_cast<int>(status));
        return false;
    }

    g_frame_hook_active.store(true, std::memory_order_release);
    const bool ui_ok = resolve_core_imgui_api();
    if (!g_ui.get_io) {
        uintptr_t get_io_rva = 0;
        if (scan_module_text_unique(module, kImGuiGetIOAobPattern, get_io_rva)) {
            g_ui.get_io = reinterpret_cast<ImGuiGetIOFn>(reinterpret_cast<unsigned char*>(module) + get_io_rva);
            log_line("INFO", "resolved ImGui::GetIO via AOB (RVA=0x%08llX)",
                     static_cast<unsigned long long>(get_io_rva));
        }
    }
    if (!g_ui.draw_list_on_changed_texture || !g_ui.draw_list_prim_reserve) {
        uintptr_t add_img_rva = 0;
        const uint8_t* text_start = nullptr;
        size_t text_size = 0;
        const size_t image_size = module_pe_image_size(module);
        const auto* base = reinterpret_cast<const uint8_t*>(module);
        if (scan_module_text_unique(module, kImGuiAddImageAobPattern, add_img_rva) &&
            find_pe_section(module, ".text", text_start, text_size) && image_size > 0) {
            constexpr uint8_t kPrimReservePattern[] = {
                0x41, 0xB8, 0x04, 0x00, 0x00, 0x00,
                0xBA, 0x06, 0x00, 0x00, 0x00,
                0x48, 0x89, 0xD9, 0xE8
            };
            const size_t scan_limit = std::min<size_t>(0x100, image_size > add_img_rva + 24 ? image_size - add_img_rva - 20 : 0);
            for (size_t off = 5; off < scan_limit; ++off) {
                const uintptr_t sig_rva = add_img_rva + off;
                if (base[sig_rva - 5] == 0xE8 &&
                    std::memcmp(base + sig_rva, kPrimReservePattern, sizeof(kPrimReservePattern)) == 0) {
                    uintptr_t on_changed_rva = 0;
                    uintptr_t prim_reserve_rva = 0;
                    if (decode_rip_relative_rva(base, image_size, sig_rva - 5, 1, 5, on_changed_rva) &&
                        decode_rip_relative_rva(base, image_size, sig_rva + 14, 1, 5, prim_reserve_rva)) {
                        const uint8_t* p_on_changed = base + on_changed_rva;
                        const uint8_t* p_prim = base + prim_reserve_rva;
                        if (p_on_changed >= text_start && p_on_changed < text_start + text_size &&
                            p_prim >= text_start && p_prim < text_start + text_size) {
                            g_ui.draw_list_on_changed_texture =
                                reinterpret_cast<DrawListOnChangedTextureFn>(const_cast<uint8_t*>(p_on_changed));
                            g_ui.draw_list_prim_reserve =
                                reinterpret_cast<DrawListPrimReserveFn>(const_cast<uint8_t*>(p_prim));
                            g_map_circle_textured_active.store(true, std::memory_order_release);
                            log_line("INFO", "resolved ImDrawList circle primitives (on_changed=0x%08llX, prim_reserve=0x%08llX)",
                                     static_cast<unsigned long long>(on_changed_rva),
                                     static_cast<unsigned long long>(prim_reserve_rva));
                            break;
                        }
                    }
                }
            }
        }
    }
    g_in_game_ui_active.store(ui_ok, std::memory_order_release);
    log_line("INFO", "in-game frame hook active (ImGui::Render RVA=0x%08llX, in_game_ui=%s)",
             static_cast<unsigned long long>(render_rva), ui_ok ? "ACTIVE" : "INACTIVE");
    return true;
}

bool ui_is_imgui_capturing_input() {
    const void* io = g_primary_imgui_io
        ? g_primary_imgui_io
        : (g_ui.get_io ? g_ui.get_io() : nullptr);
    if (!io) return false;
    const auto* io_bytes = reinterpret_cast<const uint8_t*>(io);
    // Dear ImGui 1.92.9 ImGuiIO output flags: +0xCA WantCaptureKeyboard, +0xCB WantTextInput.
    return io_bytes[0xCA] != 0 || io_bytes[0xCB] != 0;
}

} // namespace dt_hook
