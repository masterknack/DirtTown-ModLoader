#include "state.hpp"
#include "scanner.hpp"
#include "script_host.hpp"

#include <cmath>

namespace dt_hook {

namespace {

struct ImVec2Raw {
    float x = 0.0f;
    float y = 0.0f;
};
static_assert(sizeof(ImVec2Raw) == 8);

struct SimLayoutOffsets {
    bool verified_build = false;
    bool world_ready = false;
    bool camera_ready = false;
    bool cam_mode_ready = false;
    bool map_bounds_ready = false;
    bool vehicle_ready = false;
    bool features_ready = false;
    uintptr_t module_base = 0;
    size_t module_size = 0;
    // Terrain heightmap grid (decoded from kHeightAtGridAobPattern)
    uint32_t cell_size_off = 0x1DC0;
    uint32_t grid_ox_off = 0x1DD0;
    uint32_t grid_oz_off = 0x1DD4;
    uint32_t grid_nx_off = 0x1DB0;
    uint32_t grid_nz_off = 0x1DB4;
    uint32_t heights_ptr_off = 0x1E28;
    uint32_t fallback_h_off = 0x3EC0;
    // Site/map bounds, site display name & world tick / weather (verified on supported build)
    uint32_t map_ox_off = 0x127C;
    uint32_t map_oz_off = 0x1280;
    uint32_t map_nx_off = 0x1284;
    uint32_t map_nz_off = 0x1288;
    uint32_t site_name_off = 0x3B70;
    uint32_t sim_tick_off = 0xF804;
    uint32_t weather_snow_off = 0x0784;
    uint32_t weather_temp_off = 0x078C;
    uint32_t weather_rain_off = 0x07E0;
    // Vehicles & active seat (verified on supported build: seat 0x00CB1FC0 / minimap 0x00475820)
    uint32_t machines_begin_off = 0xE8C0;
    uint32_t machines_end_off = 0xE8C8;
    uint32_t active_machine_idx_off = 0xEAA0;
    uint32_t player_mode_off = 0xEAA4;
    // Reversible allowlisted gameplay feature flags (verified on supported build)
    uint32_t weather_cycle_off = 0x0898;
    uint32_t weather_precip_off = 0x08A0;
    uint32_t open_edge_a_off = 0x3BB8;
    uint32_t open_edge_b_off = 0x1D0C;
    uint32_t drive_right_off = 0x3BB0;
    uint32_t hide_native_hud_rva = 0x0147E130;
    // Camera block (decoded from kCameraDumpAobPattern)
    uint32_t cam_mode_off = 0x19A40;
    uint32_t cam_eye_off = 0x19EC0;
    uint32_t cam_yaw_off = 0x19EE0;
    uint32_t cam_pitch_off = 0x19EE4;
    uint32_t cam_fov_off = 0x19EE8;
    uint32_t cam_roll_off = 0x19EEC;
    uint32_t cam_z_near_off = 0x19EF0;
};

struct MapScreenRect {
    bool valid = false;
    float min_x = 0.0f;
    float min_y = 0.0f;
    float max_x = 0.0f;
    float max_y = 0.0f;
    float uv0_x = 0.0f;
    float uv0_y = 0.0f;
    float uv1_x = 1.0f;
    float uv1_y = 1.0f;
};

enum HudSlot : int {
    kHudNone = -1,
    kHudVehicle = 0,
    kHudMissionNote = 1,
    kHudMinimap = 2,
    kHudStickCard = 3,
    kHudBrief = 4,
    kHudSiteMap = 5,
    kHudSlotCount = 6,
};

struct HudSlotMeta {
    const char* name;
    uint8_t default_anchor;
    float default_x;
    float default_y;
    float default_width;
};

constexpr HudSlotMeta kHudSlotMeta[kHudSlotCount] = {
    {"vehicle_hud",  static_cast<uint8_t>(UiAnchor::BottomRight), -16.0f, -16.0f, 280.0f},
    {"mission_note", static_cast<uint8_t>(UiAnchor::TopRight),    -16.0f,  16.0f, 300.0f},
    {"minimap",      static_cast<uint8_t>(UiAnchor::BottomLeft),   16.0f, -16.0f, 240.0f},
    {"stick_card",   static_cast<uint8_t>(UiAnchor::BottomCenter),  0.0f, -16.0f, 260.0f},
    {"brief",        static_cast<uint8_t>(UiAnchor::TopCenter),     0.0f,  16.0f, 360.0f},
    {"site_map",     static_cast<uint8_t>(UiAnchor::TopLeft),      40.0f,  40.0f, 420.0f},
};

using HudMinimapFn = void(__fastcall*)(void*, const void*, uint64_t, int);
using HudSiteMapFn = uint8_t(__fastcall*)(void*, void*, void*);
using HudMissionFn = uint64_t(__fastcall*)(void*, uint8_t, void*, void*, uint64_t, uint64_t,
                                           uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
using HudSeatFn = uint64_t(__fastcall*)(void*, void*, uint8_t, uint8_t, uint64_t);
using HudStickCardFn = void(__fastcall*)(void*, uint8_t, float);
using HudBriefFn = uint64_t(__fastcall*)(const char*, uint8_t);

using ImGuiSetNextWindowPosHookFn = void(*)(const ImVec2Raw*, int, const ImVec2Raw*);
using ImGuiEndHookFn = void(*)();
using ImGuiImageHookFn = void(__fastcall*)(const void*, const ImVec2Raw*, const ImVec2Raw*, const ImVec2Raw*);
using ImGuiAddImageHookFn = void(__fastcall*)(void*, const void*, const ImVec2Raw*, const ImVec2Raw*,
                                              const ImVec2Raw*, const ImVec2Raw*, uint32_t);

struct KnownSiteResource {
    std::string id;
    std::string resource;
    std::string parsed_name;
};

struct PrevVehiclePos {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

enum GameFeatureIndex : int {
    kFeatWeatherCycle = 0,
    kFeatWeatherPrecip = 1,
    kFeatOpenEdgeWater = 2,
    kFeatDriveRight = 3,
    kFeatHideNativeHud = 4,
    kGameFeatureCount = 5,
};

struct GameFeatureMeta {
    const char* id;
    const char* label;
    bool is_global; // true = process-global flag outside Sim*, false = Sim* member
};

constexpr GameFeatureMeta kGameFeatureMeta[kGameFeatureCount] = {
    {"weather_cycle",         "Dynamic weather cycle",                  false},
    {"weather_precipitation", "Precipitation phase (rain/snow vs dry)", false},
    {"open_edge_water",       "Open map edges for water outflow",       false},
    {"drive_right",           "Right-hand traffic side",                false},
    {"hide_native_hud",       "Hide all native game HUD (photo mode)",  true},
};

struct GameFeatureState {
    bool observed = false;
    bool live_value = false;
    bool has_saved_original = false;
    bool saved_original = false;
    bool pending_restore = false;
    std::vector<std::pair<std::wstring, bool>> overrides;
};

using MachinePosFn = void(__fastcall*)(double*, const void*);
using MachineFwdFn = void(__fastcall*)(float*, const void*);
using MachineDriveCfgFn = const void*(__fastcall*)(const void*);

SimLayoutOffsets g_layout{};
std::mutex g_world_mutex;
WorldTimeSnapshot g_world_time{};
WorldWeatherSnapshot g_world_weather{};
CameraSnapshot g_camera{};
MapBoundsSnapshot g_map_bounds{};
MapCurrentSnapshot g_map_current{};
const void* g_active_sim_ptr = nullptr;
const void* g_vehicle_sim_ptr = nullptr;
std::unordered_map<std::string, KnownSiteResource> g_known_sites;
std::string g_last_opened_site_id;
std::vector<VehicleSnapshot> g_vehicles;
std::unordered_map<const void*, uint32_t> g_vehicle_ptr_to_id;
std::unordered_map<const void*, PrevVehiclePos> g_prev_vehicle_pos;
uint32_t g_next_vehicle_id = 1;
GameFeatureState g_features[kGameFeatureCount]{};
thread_local const void* tl_live_sim_ptr = nullptr;
float g_view_w = 1920.0f;
float g_view_h = 1080.0f;

// Frame-latched visibility of minimap & site_map.
std::atomic<bool> g_minimap_seen_this_frame{false};
std::atomic<bool> g_minimap_visible_latched{false};
std::atomic<bool> g_site_map_seen_this_frame{false};
std::atomic<bool> g_site_map_open_latched{false};

// Optional test-override heightmap grid (used exclusively by C++ unit tests).
bool g_test_override_active = false;
std::vector<float> g_test_height_grid;
int32_t g_test_grid_nx = 0;
int32_t g_test_grid_nz = 0;
int32_t g_test_grid_ox = 0;
int32_t g_test_grid_oz = 0;
float g_test_cell_size = 1.0f;
float g_test_fallback_h = 0.0f;

// Original pointers for MinHook detours.
HudMinimapFn g_orig_minimap = nullptr;
HudSiteMapFn g_orig_site_map = nullptr;
HudMissionFn g_orig_mission = nullptr;
HudSeatFn g_orig_seat = nullptr;
HudStickCardFn g_orig_stick_card = nullptr;
HudBriefFn g_orig_brief = nullptr;
bool g_hud_slot_hooked[kHudSlotCount] = {};

ImGuiSetNextWindowPosHookFn g_orig_set_next_pos = nullptr;
ImGuiEndHookFn g_orig_imgui_end = nullptr;
ImGuiImageHookFn g_orig_imgui_image = nullptr;
ImGuiAddImageHookFn g_orig_imgui_add_image = nullptr;

// Thread-local active native HUD context while executing inside one of the 6 HUD detours.
thread_local int tl_active_hud_slot = kHudNone;
thread_local bool tl_pos_override_armed = false;
thread_local NativeHudPosOverride tl_pos_override{};
thread_local MapScreenRect tl_map_rect{};

uint32_t read_u32_le(const uint8_t* ptr) {
    uint32_t val = 0;
    std::memcpy(&val, ptr, sizeof(val));
    return val;
}

bool memory_readable(const void* address, size_t size) {
    if (!address || !size) return false;
    uintptr_t current = reinterpret_cast<uintptr_t>(address);
    const uintptr_t end = current + size;
    if (end < current) return false;
    while (current < end) {
        MEMORY_BASIC_INFORMATION info{};
        if (!VirtualQuery(reinterpret_cast<const void*>(current), &info, sizeof(info))) return false;
        if (info.State != MEM_COMMIT) return false;
        const DWORD protect = info.Protect & 0xFFu;
        if ((info.Protect & PAGE_GUARD) || protect == PAGE_NOACCESS) return false;
        const uintptr_t region_end = reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
        if (region_end <= current) return false;
        current = region_end;
    }
    return true;
}

template <typename T>
bool try_read_sim_field(const uint8_t* sim_bytes, uint32_t offset, T& out) {
    if (!sim_bytes || !memory_readable(sim_bytes + offset, sizeof(T))) return false;
    std::memcpy(&out, sim_bytes + offset, sizeof(T));
    return true;
}

bool memory_writable(const void* address, size_t size) {
    if (!address || !size) return false;
    uintptr_t current = reinterpret_cast<uintptr_t>(address);
    const uintptr_t end = current + size;
    if (end < current) return false;
    while (current < end) {
        MEMORY_BASIC_INFORMATION info{};
        if (!VirtualQuery(reinterpret_cast<const void*>(current), &info, sizeof(info))) return false;
        if (info.State != MEM_COMMIT) return false;
        const DWORD protect = info.Protect & 0xFFu;
        if (info.Protect & PAGE_GUARD) return false;
        if (protect != PAGE_READWRITE && protect != PAGE_WRITECOPY &&
            protect != PAGE_EXECUTE_READWRITE && protect != PAGE_EXECUTE_WRITECOPY) {
            return false;
        }
        const uintptr_t region_end = reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
        if (region_end <= current) return false;
        current = region_end;
    }
    return true;
}

bool is_module_ptr(uintptr_t addr) {
    return g_layout.module_base != 0 && g_layout.module_size > 0 &&
           addr >= g_layout.module_base &&
           addr < (g_layout.module_base + g_layout.module_size);
}

int find_game_feature_index(const std::string& id) {
    for (int i = 0; i < kGameFeatureCount; ++i) {
        if (id == kGameFeatureMeta[i].id) return i;
    }
    return -1;
}

bool read_sim_feature_flag(const uint8_t* sim_bytes, int idx, bool& val_out) {
    uint8_t raw = 0;
    switch (idx) {
    case kFeatWeatherCycle:
        if (!try_read_sim_field(sim_bytes, g_layout.weather_cycle_off, raw)) return false;
        val_out = (raw != 0);
        return true;
    case kFeatWeatherPrecip:
        if (!try_read_sim_field(sim_bytes, g_layout.weather_precip_off, raw)) return false;
        val_out = (raw != 0);
        return true;
    case kFeatOpenEdgeWater:
        if (!try_read_sim_field(sim_bytes, g_layout.open_edge_a_off, raw)) return false;
        val_out = (raw != 0);
        return true;
    case kFeatDriveRight:
        if (!try_read_sim_field(sim_bytes, g_layout.drive_right_off, raw)) return false;
        val_out = (raw != 0);
        return true;
    case kFeatHideNativeHud: {
        if (!g_layout.verified_build || !is_module_ptr(g_layout.module_base + g_layout.hide_native_hud_rva)) {
            return false;
        }
        const auto* ptr = reinterpret_cast<const uint8_t*>(g_layout.module_base + g_layout.hide_native_hud_rva);
        if (!memory_readable(ptr, 1)) return false;
        val_out = (*ptr != 0);
        return true;
    }
    default:
        return false;
    }
}

bool write_sim_feature_flag(uint8_t* sim_bytes, int idx, bool value) {
    const uint8_t b = value ? 1u : 0u;
    auto write_byte = [](uint8_t* p, uint8_t v) -> bool {
        if (!p || !memory_writable(p, 1)) return false;
        *p = v;
        return true;
    };
    switch (idx) {
    case kFeatWeatherCycle:
        return sim_bytes && write_byte(sim_bytes + g_layout.weather_cycle_off, b);
    case kFeatWeatherPrecip:
        return sim_bytes && write_byte(sim_bytes + g_layout.weather_precip_off, b);
    case kFeatOpenEdgeWater:
        return sim_bytes &&
               write_byte(sim_bytes + g_layout.open_edge_a_off, b) &&
               write_byte(sim_bytes + g_layout.open_edge_b_off, b);
    case kFeatDriveRight:
        return sim_bytes && write_byte(sim_bytes + g_layout.drive_right_off, b);
    case kFeatHideNativeHud: {
        if (!g_layout.verified_build || !is_module_ptr(g_layout.module_base + g_layout.hide_native_hud_rva)) {
            return false;
        }
        auto* ptr = reinterpret_cast<uint8_t*>(g_layout.module_base + g_layout.hide_native_hud_rva);
        return write_byte(ptr, b);
    }
    default:
        return false;
    }
}

void sync_global_feature_locked(int idx) {
    if (idx < 0 || idx >= kGameFeatureCount || !kGameFeatureMeta[idx].is_global) return;
    GameFeatureState& st = g_features[idx];
    if (g_test_override_active) {
        if (!st.overrides.empty()) {
            if (!st.has_saved_original) {
                st.saved_original = st.live_value;
                st.has_saved_original = true;
            }
            st.live_value = st.overrides.back().second;
            st.observed = true;
            st.pending_restore = false;
        } else if (st.pending_restore && st.has_saved_original) {
            st.live_value = st.saved_original;
            st.has_saved_original = false;
            st.pending_restore = false;
        }
        return;
    }
    if (!g_layout.features_ready) return;
    bool cur = false;
    if (!read_sim_feature_flag(nullptr, idx, cur)) return;
    st.observed = true;
    if (!st.overrides.empty()) {
        if (!st.has_saved_original) {
            st.saved_original = cur;
            st.has_saved_original = true;
        }
        const bool target = st.overrides.back().second;
        if (cur != target && write_sim_feature_flag(nullptr, idx, target)) {
            cur = target;
        }
        st.pending_restore = false;
    } else if (st.pending_restore && st.has_saved_original) {
        if (cur != st.saved_original && write_sim_feature_flag(nullptr, idx, st.saved_original)) {
            cur = st.saved_original;
        }
        st.has_saved_original = false;
        st.pending_restore = false;
    }
    st.live_value = cur;
}

bool try_read_sim_string(const uint8_t* sim_bytes, uint32_t offset, std::string& out) {
    out.clear();
    if (!sim_bytes) return false;
    const auto* str_addr = sim_bytes + offset;
    if (!memory_readable(str_addr, sizeof(GameByteString))) return false;
    GameByteString raw{};
    std::memcpy(&raw, str_addr, sizeof(raw));
    const char* const inline_ptr = reinterpret_cast<const char*>(str_addr + offsetof(GameByteString, storage));
    const bool is_inline = (raw.data == inline_ptr);
    if (is_inline) {
        if (raw.size > 15) return false;
        out.assign(raw.storage.inline_data, raw.size);
    } else {
        if (!raw.data || raw.size > 256 || raw.size > raw.storage.capacity || raw.storage.capacity > 65536) {
            return false;
        }
        if (raw.size > 0 && !memory_readable(raw.data, raw.size)) return false;
        out.assign(raw.data, raw.size);
    }
    // Strip any embedded NULs or trailing whitespace/control chars defensively.
    const size_t nul = out.find('\0');
    if (nul != std::string::npos) out.resize(nul);
    while (!out.empty() && static_cast<unsigned char>(out.back()) < 32) out.pop_back();
    return true;
}

std::string ascii_lower_copy(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return s;
}

bool extract_site_id_from_resource(const std::string& path_utf8, std::string& id_out) {
    id_out.clear();
    const std::string lower = ascii_lower_copy(path_utf8);
    if (!lower.starts_with("sites/") || !lower.ends_with(".toml")) return false;
    const size_t dir_start = 6; // strlen("sites/")
    const size_t slash = lower.find('/', dir_start);
    if (slash == std::string::npos || slash <= dir_start) return false;
    if (lower.find('/', slash + 1) != std::string::npos) return false;
    const std::string dir = lower.substr(dir_start, slash - dir_start);
    const std::string file = lower.substr(slash + 1);
    if (file.size() <= 5) return false;
    const std::string stem = file.substr(0, file.size() - 5);
    if (dir != stem || dir.empty() || dir.size() > 64) return false;
    for (unsigned char ch : dir) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
                        ch == '_' || ch == '-' || ch == '.';
        if (!ok) return false;
    }
    id_out = dir;
    return true;
}

std::string extract_top_level_toml_name(const char* data, size_t size) {
    if (!data || size == 0) return {};
    const size_t limit = std::min<size_t>(size, 8192);
    size_t pos = 0;
    if (limit >= 3 && static_cast<unsigned char>(data[0]) == 0xEF &&
        static_cast<unsigned char>(data[1]) == 0xBB &&
        static_cast<unsigned char>(data[2]) == 0xBF) {
        pos = 3;
    }
    while (pos < limit) {
        size_t eol = pos;
        while (eol < limit && data[eol] != '\n' && data[eol] != '\r') ++eol;
        size_t a = pos;
        while (a < eol && (data[a] == ' ' || data[a] == '\t')) ++a;
        if (a < eol && data[a] != '#') {
            if (data[a] == '[') break; // Reached first TOML section header.
            if (eol - a >= 5 && std::memcmp(data + a, "name", 4) == 0) {
                size_t p = a + 4;
                while (p < eol && (data[p] == ' ' || data[p] == '\t')) ++p;
                if (p < eol && data[p] == '=') {
                    ++p;
                    while (p < eol && (data[p] == ' ' || data[p] == '\t')) ++p;
                    if (p < eol && (data[p] == '"' || data[p] == '\'')) {
                        const char quote = data[p++];
                        std::string out;
                        bool escaped = false;
                        while (p < eol) {
                            const char ch = data[p++];
                            if (quote == '"' && escaped) {
                                if (ch == 'n') out.push_back('\n');
                                else if (ch == 't') out.push_back('\t');
                                else out.push_back(ch);
                                escaped = false;
                            } else if (quote == '"' && ch == '\\') {
                                escaped = true;
                            } else if (ch == quote) {
                                return out;
                            } else if (out.size() < 256) {
                                out.push_back(ch);
                            }
                        }
                    }
                }
            }
        }
        pos = eol;
        while (pos < limit && (data[pos] == '\r' || data[pos] == '\n')) ++pos;
    }
    return {};
}

std::string slugify_map_id(const std::string& name) {
    std::string out;
    out.reserve(std::min<size_t>(name.size(), 64));
    bool last_sep = true;
    for (unsigned char ch : name) {
        if (out.size() >= 64) break;
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) {
            out.push_back(static_cast<char>(ch));
            last_sep = false;
        } else if (ch >= 'A' && ch <= 'Z') {
            out.push_back(static_cast<char>(ch - 'A' + 'a'));
            last_sep = false;
        } else if (!last_sep) {
            out.push_back('_');
            last_sep = true;
        }
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    return out;
}

void compute_anchored_pos(const NativeHudPosOverride& ov, float vw, float vh,
                          ImVec2Raw& pos_out, ImVec2Raw& pivot_out) {
    const float w = vw > 0.0f ? vw : 1920.0f;
    const float h = vh > 0.0f ? vh : 1080.0f;
    switch (ov.anchor) {
    case UiAnchor::TopLeft:
        pos_out = {ov.x, ov.y}; pivot_out = {0.0f, 0.0f}; break;
    case UiAnchor::TopCenter:
        pos_out = {w * 0.5f + ov.x, ov.y}; pivot_out = {0.5f, 0.0f}; break;
    case UiAnchor::TopRight:
        pos_out = {w + ov.x, ov.y}; pivot_out = {1.0f, 0.0f}; break;
    case UiAnchor::BottomLeft:
        pos_out = {ov.x, h + ov.y}; pivot_out = {0.0f, 1.0f}; break;
    case UiAnchor::BottomCenter:
        pos_out = {w * 0.5f + ov.x, h + ov.y}; pivot_out = {0.5f, 1.0f}; break;
    case UiAnchor::BottomRight:
        pos_out = {w + ov.x, h + ov.y}; pivot_out = {1.0f, 1.0f}; break;
    case UiAnchor::None:
    default:
        pos_out = {ov.x, ov.y}; pivot_out = {0.0f, 0.0f}; break;
    }
}

void render_markers_on_active_map(const MapScreenRect& rect) {
    if (!rect.valid || script_host_map_marker_count() == 0) return;
    if (rect.max_x <= rect.min_x + 2.0f || rect.max_y <= rect.min_y + 2.0f) return;
    const float uv_span_x = rect.uv1_x - rect.uv0_x;
    const float uv_span_y = rect.uv1_y - rect.uv0_y;
    if (std::abs(uv_span_x) <= 1e-6f || std::abs(uv_span_y) <= 1e-6f) return;

    MapBoundsSnapshot bounds{};
    if (!world_hud_get_map_bounds(bounds) || !bounds.valid ||
        bounds.size_x <= 1e-4f || bounds.size_z <= 1e-4f) {
        return;
    }

    void* const draw_list = ui_get_window_draw_list();
    if (!draw_list) return;

    const std::vector<MapMarkerEntry> markers = script_host_list_map_markers();
    for (const MapMarkerEntry& m : markers) {
        const float u = (m.x - bounds.min_x) / bounds.size_x;
        const float v = (m.z - bounds.min_z) / bounds.size_z;
        const float fx = (u - rect.uv0_x) / uv_span_x;
        const float fy = (v - rect.uv0_y) / uv_span_y;
        if (!(fx >= 0.0f && fx <= 1.0f && fy >= 0.0f && fy <= 1.0f)) {
            continue;
        }
        const float px = rect.min_x + fx * (rect.max_x - rect.min_x);
        const float py = rect.min_y + fy * (rect.max_y - rect.min_y);
        if (std::isfinite(px) && std::isfinite(py)) {
            ui_draw_map_marker(draw_list, px, py, m.rgba, m.label.empty() ? nullptr : m.label.c_str());
        }
    }
}

struct ActiveHudScopeGuard {
    int prev_slot = kHudNone;
    bool prev_armed = false;
    NativeHudPosOverride prev_override{};
    MapScreenRect prev_rect{};

    explicit ActiveHudScopeGuard(int slot)
        : prev_slot(tl_active_hud_slot),
          prev_armed(tl_pos_override_armed),
          prev_override(tl_pos_override),
          prev_rect(tl_map_rect) {
        tl_active_hud_slot = slot;
        tl_map_rect = MapScreenRect{};
        NativeHudPosOverride ov{};
        if (script_host_hud_get_pos_override(slot, ov) && ov.active) {
            tl_pos_override = ov;
            tl_pos_override_armed = true;
        } else {
            tl_pos_override = NativeHudPosOverride{};
            tl_pos_override_armed = false;
        }
    }

    ~ActiveHudScopeGuard() {
        tl_active_hud_slot = prev_slot;
        tl_pos_override_armed = prev_armed;
        tl_pos_override = prev_override;
        tl_map_rect = prev_rect;
    }
};

bool try_handle_hud_hide_or_replace(int slot) {
    if (slot < 0 || slot >= kHudSlotCount) return false;
    if (!script_host_hud_is_visible(slot)) {
        return true;
    }
    if (script_host_hud_has_replace(slot)) {
        const HudSlotMeta& meta = kHudSlotMeta[slot];
        // Never let replacement windows inherit an outer native HUD scope (prevents re-entrant
        // extension dispatch from the replacement's own ImGui::End while the script lock is held).
        ActiveHudScopeGuard no_native_scope(kHudNone);
        return ui_run_native_hud_replace(slot, g_view_w, g_view_h,
                                         meta.default_anchor, meta.default_x, meta.default_y, meta.default_width);
    }
    return false;
}

void imgui_set_next_window_pos_detour(const ImVec2Raw* pos, int cond, const ImVec2Raw* pivot) {
    if (!g_orig_set_next_pos) return;
    if (tl_active_hud_slot != kHudNone && tl_pos_override_armed) {
        tl_pos_override_armed = false;
        ImVec2Raw custom_pos{};
        ImVec2Raw custom_pivot{};
        compute_anchored_pos(tl_pos_override, g_view_w, g_view_h, custom_pos, custom_pivot);
        g_orig_set_next_pos(&custom_pos, 1 /* ImGuiCond_Always */, &custom_pivot);
        return;
    }
    g_orig_set_next_pos(pos, cond, pivot);
}

void imgui_end_detour() {
    if (!g_orig_imgui_end) return;
    static thread_local bool in_end_detour = false;
    if (!in_end_detour && tl_active_hud_slot >= 0 && tl_active_hud_slot < kHudSlotCount) {
        in_end_detour = true;
        const int slot = tl_active_hud_slot;
        const MapScreenRect rect_copy = tl_map_rect;
        // Clear active slot before invoking Lua/UI so nested ImGui::End calls never re-enter.
        tl_active_hud_slot = kHudNone;
        try {
            if ((slot == kHudMinimap || slot == kHudSiteMap) && rect_copy.valid) {
                render_markers_on_active_map(rect_copy);
            }
            if (script_host_hud_has_extend(slot)) {
                ui_run_native_hud_extend(slot, g_view_w, g_view_h);
            }
        } catch (...) {
        }
        in_end_detour = false;
    }
    g_orig_imgui_end();
}

void __fastcall imgui_image_detour(const void* tex_ref, const ImVec2Raw* size,
                                   const ImVec2Raw* uv0, const ImVec2Raw* uv1) {
    if (tl_active_hud_slot == kHudMinimap && size && uv0 && uv1) {
        float cx = 0.0f, cy = 0.0f;
        if (ui_get_cursor_screen_pos(cx, cy)) {
            tl_map_rect.valid = true;
            tl_map_rect.min_x = cx;
            tl_map_rect.min_y = cy;
            tl_map_rect.max_x = cx + size->x;
            tl_map_rect.max_y = cy + size->y;
            tl_map_rect.uv0_x = uv0->x;
            tl_map_rect.uv0_y = uv0->y;
            tl_map_rect.uv1_x = uv1->x;
            tl_map_rect.uv1_y = uv1->y;
        }
    }
    if (g_orig_imgui_image) g_orig_imgui_image(tex_ref, size, uv0, uv1);
}

void __fastcall imgui_add_image_detour(void* draw_list, const void* tex_ref,
                                       const ImVec2Raw* p_min, const ImVec2Raw* p_max,
                                       const ImVec2Raw* uv0, const ImVec2Raw* uv1, uint32_t col) {
    if (tl_active_hud_slot == kHudSiteMap && p_min && p_max && uv0 && uv1) {
        tl_map_rect.valid = true;
        tl_map_rect.min_x = p_min->x;
        tl_map_rect.min_y = p_min->y;
        tl_map_rect.max_x = p_max->x;
        tl_map_rect.max_y = p_max->y;
        tl_map_rect.uv0_x = uv0->x;
        tl_map_rect.uv0_y = uv0->y;
        tl_map_rect.uv1_x = uv1->x;
        tl_map_rect.uv1_y = uv1->y;
    }
    if (g_orig_imgui_add_image) g_orig_imgui_add_image(draw_list, tex_ref, p_min, p_max, uv0, uv1, col);
}

void __fastcall hud_minimap_detour(void* sim, const void* look, uint64_t tex, int zoom) {
    if (try_handle_hud_hide_or_replace(kHudMinimap)) {
        return;
    }
    g_minimap_seen_this_frame.store(true, std::memory_order_release);
    g_minimap_visible_latched.store(true, std::memory_order_release);
    ActiveHudScopeGuard scope(kHudMinimap);
    if (g_orig_minimap) g_orig_minimap(sim, look, tex, zoom);
}

uint8_t __fastcall hud_site_map_detour(void* sim, void* a2, void* a3) {
    if (try_handle_hud_hide_or_replace(kHudSiteMap)) {
        return 0;
    }
    g_site_map_seen_this_frame.store(true, std::memory_order_release);
    g_site_map_open_latched.store(true, std::memory_order_release);
    ActiveHudScopeGuard scope(kHudSiteMap);
    return g_orig_site_map ? g_orig_site_map(sim, a2, a3) : 0;
}

uint64_t __fastcall hud_mission_detour(void* a1, uint8_t a2, void* a3, void* a4,
                                       uint64_t a5, uint64_t a6, uint64_t a7,
                                       uint64_t a8, uint64_t a9, uint64_t a10, uint64_t a11) {
    if (try_handle_hud_hide_or_replace(kHudMissionNote)) {
        return 0;
    }
    ActiveHudScopeGuard scope(kHudMissionNote);
    return g_orig_mission ? g_orig_mission(a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11) : 0;
}

uint64_t __fastcall hud_seat_detour(void* sim, void* a2, uint8_t a3, uint8_t a4, uint64_t a5) {
    if (try_handle_hud_hide_or_replace(kHudVehicle)) {
        return 0;
    }
    ActiveHudScopeGuard scope(kHudVehicle);
    return g_orig_seat ? g_orig_seat(sim, a2, a3, a4, a5) : 0;
}

void __fastcall hud_stick_card_detour(void* sim, uint8_t a2, float a3) {
    if (try_handle_hud_hide_or_replace(kHudStickCard)) {
        return;
    }
    ActiveHudScopeGuard scope(kHudStickCard);
    if (g_orig_stick_card) g_orig_stick_card(sim, a2, a3);
}

uint64_t __fastcall hud_brief_detour(const char* a1, uint8_t a2) {
    if (try_handle_hud_hide_or_replace(kHudBrief)) {
        return 0;
    }
    ActiveHudScopeGuard scope(kHudBrief);
    return g_orig_brief ? g_orig_brief(a1, a2) : 0;
}

bool create_and_enable_hook(void* target, void* detour, void** original) {
    MH_STATUS status = MH_CreateHook(target, detour, original);
    if (status == MH_OK) {
        status = MH_EnableHook(target);
        if (status != MH_OK) MH_RemoveHook(target);
    }
    return status == MH_OK;
}

} // namespace

bool install_world_camera_hooks() {
    HMODULE module = GetModuleHandleW(nullptr);
    if (!module) return false;
    const auto* base = reinterpret_cast<const uint8_t*>(module);
    const size_t image_size = module_pe_image_size(module);
    if (image_size == 0) return false;
    g_layout.module_base = reinterpret_cast<uintptr_t>(base);
    g_layout.module_size = image_size;

    const bool tick_ready = g_tick_hook_active.load(std::memory_order_acquire) &&
        g_frame_hook_active.load(std::memory_order_acquire);
    // Tick/weather/site-map/vehicle/feature offsets are not fully AOB-decodable; only trust them on the verified build hash.
    g_layout.verified_build = (g_game_executable_hash == kSupportedGameSha256);
    if (!tick_ready) {
        log_line("WARN", "world_api/camera_api unavailable: requires tick hook + frame hook");
        return false;
    }

    // 1) Resolve terrain heightmap offsets dynamically from kHeightAtGridAobPattern.
    uintptr_t height_rva = 0;
    if (tick_ready && scan_module_text_unique(module, kHeightAtGridAobPattern, height_rva) &&
        height_rva + 112 <= image_size) {
        const uint8_t* fn = base + height_rva;
        // Validate tail opcodes for grid_nz (+68: 39 91), heights_ptr (+82: 48 8B 81), fallback (+104: C5 FA 10 81).
        if (fn[68] == 0x39 && fn[69] == 0x91 &&
            fn[82] == 0x48 && fn[83] == 0x8B && fn[84] == 0x81 &&
            fn[104] == 0xC5 && fn[105] == 0xFA && fn[106] == 0x10 && fn[107] == 0x81) {
            g_layout.cell_size_off = read_u32_le(fn + 4);
            g_layout.grid_oz_off = read_u32_le(fn + 28);
            g_layout.grid_ox_off = read_u32_le(fn + 47);
            g_layout.grid_nx_off = read_u32_le(fn + 59);
            g_layout.grid_nz_off = read_u32_le(fn + 70);
            g_layout.heights_ptr_off = read_u32_le(fn + 85);
            g_layout.fallback_h_off = read_u32_le(fn + 108);
            g_layout.world_ready = true;
            g_layout.map_bounds_ready = g_layout.verified_build;
            g_world_api_active.store(true, std::memory_order_release);
            log_line("INFO", "world_api active (height_at RVA=0x%08llX, cell_size=+0x%X, heights=+0x%X)",
                     static_cast<unsigned long long>(height_rva),
                     g_layout.cell_size_off, g_layout.heights_ptr_off);
            if (g_layout.verified_build) {
                g_layout.vehicle_ready = true;
                g_layout.features_ready = true;
                g_vehicle_api_active.store(true, std::memory_order_release);
                g_game_features_active.store(true, std::memory_order_release);
                log_line("INFO", "vehicle_api=ACTIVE, game_features=ACTIVE (verified build)");
            }
        }
    }

    // 2) Resolve camera offsets dynamically from kCameraDumpAobPattern.
    uintptr_t cam_rva = 0;
    if (tick_ready && scan_module_text_unique(module, kCameraDumpAobPattern, cam_rva) &&
        cam_rva + 0x7A <= image_size) {
        const uint8_t* blk = base + cam_rva;
        const uint32_t yaw_off = read_u32_le(blk + 4);
        const uint32_t pitch_off = read_u32_le(blk + 37);
        if (yaw_off >= 0x20 && pitch_off == yaw_off + 4) {
            g_layout.cam_yaw_off = yaw_off;
            g_layout.cam_pitch_off = pitch_off;
            g_layout.cam_eye_off = yaw_off - 0x20;
            g_layout.cam_fov_off = yaw_off + 8;
            g_layout.cam_roll_off = yaw_off + 0x0C;
            g_layout.cam_z_near_off = yaw_off + 0x10;
            if (blk[0x74] == 0x8B && blk[0x75] == 0x83) {
                g_layout.cam_mode_off = read_u32_le(blk + 0x76);
                g_layout.cam_mode_ready = true;
            } else {
                g_layout.cam_mode_ready = g_layout.verified_build;
            }
            g_layout.camera_ready = true;
            g_camera_api_active.store(true, std::memory_order_release);
            log_line("INFO", "camera_api active (dump RVA=0x%08llX, eye=+0x%X, yaw=+0x%X, mode=+0x%X)",
                     static_cast<unsigned long long>(cam_rva),
                     g_layout.cam_eye_off, g_layout.cam_yaw_off, g_layout.cam_mode_off);
        }
    }

    return g_layout.world_ready || g_layout.camera_ready;
}

bool install_map_and_hud_hooks() {
    HMODULE module = GetModuleHandleW(nullptr);
    if (!module) return false;
    auto* base = reinterpret_cast<unsigned char*>(module);

    if (!g_in_game_ui_active.load(std::memory_order_acquire)) {
        log_line("WARN", "native HUD/map hooks unavailable: in-game UI helpers not resolved");
        return false;
    }
    // Native HUD control requires in_game_ui (resolved ImGui helpers) plus unique SetNextWindowPos & End AOBs.
    uintptr_t set_pos_rva = 0;
    uintptr_t end_rva = 0;
    const bool core_imgui_hooks_found =
        scan_module_text_unique(module, kImGuiSetNextWindowPosAobPattern, set_pos_rva) &&
        scan_module_text_unique(module, kImGuiEndAobPattern, end_rva);
    if (!core_imgui_hooks_found) {
        log_line("WARN", "native HUD/map hooks unavailable: ImGui::SetNextWindowPos or ImGui::End AOB mismatch");
        return false;
    }

    if (!create_and_enable_hook(base + set_pos_rva,
                                reinterpret_cast<void*>(&imgui_set_next_window_pos_detour),
                                reinterpret_cast<void**>(&g_orig_set_next_pos))) {
        log_line("WARN", "failed to hook ImGui::SetNextWindowPos");
        return false;
    }
    if (!create_and_enable_hook(base + end_rva,
                                reinterpret_cast<void*>(&imgui_end_detour),
                                reinterpret_cast<void**>(&g_orig_imgui_end))) {
        log_line("WARN", "failed to hook ImGui::End");
        return false;
    }

    // Hook each native HUD renderer independently (fail-closed per slot).
    uintptr_t rva = 0;
    unsigned int hooked_count = 0;

    if (scan_module_text_unique(module, kHudSeatAobPattern, rva) &&
        create_and_enable_hook(base + rva, reinterpret_cast<void*>(&hud_seat_detour),
                               reinterpret_cast<void**>(&g_orig_seat))) {
        g_hud_slot_hooked[kHudVehicle] = true;
        ++hooked_count;
    }
    if (scan_module_text_unique(module, kHudMissionAobPattern, rva) &&
        create_and_enable_hook(base + rva, reinterpret_cast<void*>(&hud_mission_detour),
                               reinterpret_cast<void**>(&g_orig_mission))) {
        g_hud_slot_hooked[kHudMissionNote] = true;
        ++hooked_count;
    }
    if (scan_module_text_unique(module, kHudMinimapAobPattern, rva) &&
        create_and_enable_hook(base + rva, reinterpret_cast<void*>(&hud_minimap_detour),
                               reinterpret_cast<void**>(&g_orig_minimap))) {
        g_hud_slot_hooked[kHudMinimap] = true;
        ++hooked_count;
    }
    if (scan_module_text_unique(module, kHudStickCardAobPattern, rva) &&
        create_and_enable_hook(base + rva, reinterpret_cast<void*>(&hud_stick_card_detour),
                               reinterpret_cast<void**>(&g_orig_stick_card))) {
        g_hud_slot_hooked[kHudStickCard] = true;
        ++hooked_count;
    }
    if (scan_module_text_unique(module, kHudBriefAobPattern, rva) &&
        create_and_enable_hook(base + rva, reinterpret_cast<void*>(&hud_brief_detour),
                               reinterpret_cast<void**>(&g_orig_brief))) {
        g_hud_slot_hooked[kHudBrief] = true;
        ++hooked_count;
    }
    if (scan_module_text_unique(module, kHudSiteMapAobPattern, rva) &&
        create_and_enable_hook(base + rva, reinterpret_cast<void*>(&hud_site_map_detour),
                               reinterpret_cast<void**>(&g_orig_site_map))) {
        g_hud_slot_hooked[kHudSiteMap] = true;
        ++hooked_count;
    }

    // Optional marker projection hooks for minimap & site_map.
    bool image_hooked = false;
    bool add_image_hooked = false;
    if (scan_module_text_unique(module, kImGuiImageAobPattern, rva)) {
        image_hooked = create_and_enable_hook(base + rva, reinterpret_cast<void*>(&imgui_image_detour),
                                              reinterpret_cast<void**>(&g_orig_imgui_image));
    }
    if (scan_module_text_unique(module, kImGuiAddImageAobPattern, rva)) {
        add_image_hooked = create_and_enable_hook(base + rva, reinterpret_cast<void*>(&imgui_add_image_detour),
                                                  reinterpret_cast<void**>(&g_orig_imgui_add_image));
    }

    if (hooked_count > 0) {
        g_native_hud_api_active.store(true, std::memory_order_release);
    }
    if (((g_hud_slot_hooked[kHudMinimap] && image_hooked) ||
         (g_hud_slot_hooked[kHudSiteMap] && add_image_hooked)) && g_layout.map_bounds_ready) {
        g_map_api_active.store(true, std::memory_order_release);
    }
    log_line("INFO", "native_hud_api=%s (%u/6 slots), map_api=%s (image=%s, add_image=%s)",
             g_native_hud_api_active.load(std::memory_order_acquire) ? "ACTIVE" : "INACTIVE",
             hooked_count,
             g_map_api_active.load(std::memory_order_acquire) ? "ACTIVE" : "INACTIVE",
             image_hooked ? "ON" : "OFF",
             add_image_hooked ? "ON" : "OFF");
    return hooked_count > 0;
}

void world_hud_note_site_resource(const std::wstring& relative_path, const char* data, size_t size) {
    std::string path_utf8;
    if (!wide_to_utf8(relative_path, path_utf8) || path_utf8.empty()) return;
    std::replace(path_utf8.begin(), path_utf8.end(), '\\', '/');
    std::string site_id;
    if (!extract_site_id_from_resource(path_utf8, site_id)) return;
    const std::string parsed_name = extract_top_level_toml_name(data, size);

    std::lock_guard<std::mutex> guard(g_world_mutex);
    KnownSiteResource entry{};
    entry.id = site_id;
    entry.resource = path_utf8;
    entry.parsed_name = parsed_name;
    g_known_sites[site_id] = std::move(entry);
    g_last_opened_site_id = site_id;
}

void world_hud_capture_sim_snapshot(const void* sim, float sim_dt) {
    if (!sim || (!g_world_api_active.load(std::memory_order_acquire) &&
                 !g_camera_api_active.load(std::memory_order_acquire))) return;
    const auto* bytes = static_cast<const uint8_t*>(sim);
    const float safe_dt = (std::isfinite(sim_dt) && sim_dt >= 0.001f && sim_dt <= 0.25f)
        ? sim_dt : (1.0f / 60.0f);

    std::vector<std::pair<MapLifecycleEvent, MapCurrentSnapshot>> pending_events;
    {
        std::lock_guard<std::mutex> guard(g_world_mutex);
        if (g_test_override_active) return;
        tl_live_sim_ptr = sim;
        g_world_time.valid = false;
        g_world_weather.valid = false;
        g_map_bounds.valid = false;
        g_camera.valid = false;

        if (g_layout.world_ready && g_layout.verified_build) {
            int32_t tick = -1;
            if (try_read_sim_field(bytes, g_layout.sim_tick_off, tick) && tick >= 0) {
                g_world_time.valid = true;
                g_world_time.tick = tick;
                g_world_time.dt = safe_dt;
                g_world_time.seconds = static_cast<double>(tick) * static_cast<double>(safe_dt);
            }
            float temp_c = 0.0f;
            float rain_mm = 0.0f;
            float snow_m = 0.0f;
            if (try_read_sim_field(bytes, g_layout.weather_temp_off, temp_c) &&
                try_read_sim_field(bytes, g_layout.weather_rain_off, rain_mm) &&
                try_read_sim_field(bytes, g_layout.weather_snow_off, snow_m) &&
                std::isfinite(temp_c) && std::isfinite(rain_mm) && std::isfinite(snow_m)) {
                g_world_weather.valid = true;
                g_world_weather.temp_c = temp_c;
                g_world_weather.rain_mm_h = rain_mm;
                g_world_weather.snow_m_h = snow_m;
            }
        }

        if (g_layout.map_bounds_ready) {
            float cell_size = 0.0f;
            int32_t ox = 0;
            int32_t oz = 0;
            uint32_t nx = 0;
            uint32_t nz = 0;
            if (try_read_sim_field(bytes, g_layout.cell_size_off, cell_size) &&
                try_read_sim_field(bytes, g_layout.map_ox_off, ox) &&
                try_read_sim_field(bytes, g_layout.map_oz_off, oz) &&
                try_read_sim_field(bytes, g_layout.map_nx_off, nx) &&
                try_read_sim_field(bytes, g_layout.map_nz_off, nz) &&
                std::isfinite(cell_size) && cell_size > 0.001f && cell_size < 100.0f &&
                nx > 0 && nx <= 65536 && nz > 0 && nz <= 65536) {
                g_map_bounds.valid = true;
                g_map_bounds.cell_size = cell_size;
                g_map_bounds.min_x = static_cast<float>(ox) * cell_size;
                g_map_bounds.min_z = static_cast<float>(oz) * cell_size;
                g_map_bounds.size_x = static_cast<float>(nx) * cell_size;
                g_map_bounds.size_z = static_cast<float>(nz) * cell_size;
                g_map_bounds.max_x = g_map_bounds.min_x + g_map_bounds.size_x;
                g_map_bounds.max_z = g_map_bounds.min_z + g_map_bounds.size_z;
            }
        }

        // Resolve active map identity (fail-closed on unverified builds).
        if (g_layout.world_ready && g_layout.verified_build) {
            std::string live_name;
            const bool name_ok = try_read_sim_string(bytes, g_layout.site_name_off, live_name);
            if (name_ok && (!live_name.empty() || g_map_bounds.valid)) {
                std::string resolved_id;
                std::string resolved_resource;

                // Prefer exact match with the most recently opened site resource, then any known site.
                if (!g_last_opened_site_id.empty()) {
                    const auto it = g_known_sites.find(g_last_opened_site_id);
                    if (it != g_known_sites.end() &&
                        (live_name.empty() || it->second.parsed_name == live_name)) {
                        resolved_id = it->second.id;
                        resolved_resource = it->second.resource;
                    }
                }
                if (resolved_id.empty() && !live_name.empty()) {
                    for (const auto& kv : g_known_sites) {
                        if (!kv.second.parsed_name.empty() && kv.second.parsed_name == live_name) {
                            resolved_id = kv.second.id;
                            resolved_resource = kv.second.resource;
                            break;
                        }
                    }
                }
                if (resolved_id.empty() && !live_name.empty()) {
                    resolved_id = slugify_map_id(live_name);
                }

                if (!resolved_id.empty()) {
                    MapCurrentSnapshot next{};
                    next.valid = true;
                    next.loaded = true;
                    next.id = std::move(resolved_id);
                    next.name = live_name.empty() ? next.id : std::move(live_name);
                    next.resource = std::move(resolved_resource);
                    next.bounds = g_map_bounds;

                    if (!g_map_current.valid) {
                        g_map_current = next;
                        g_active_sim_ptr = sim;
                        pending_events.emplace_back(MapLifecycleEvent::Loaded, next);
                    } else if (g_active_sim_ptr != sim ||
                               g_map_current.id != next.id ||
                               g_map_current.name != next.name) {
                        MapCurrentSnapshot prev = g_map_current;
                        prev.loaded = false;
                        g_map_current = next;
                        g_active_sim_ptr = sim;
                        pending_events.emplace_back(MapLifecycleEvent::Unloading, prev);
                        pending_events.emplace_back(MapLifecycleEvent::Unloaded, prev);
                        pending_events.emplace_back(MapLifecycleEvent::Loaded, next);
                    } else {
                        g_map_current.bounds = next.bounds;
                        if (g_map_current.resource.empty() && !next.resource.empty()) {
                            g_map_current.resource = next.resource;
                        }
                    }
                }
            }
        }

        // Sync reversible allowlisted gameplay feature flags on the simulation thread.
        if (g_layout.features_ready && g_layout.verified_build) {
            auto* sim_mut = const_cast<uint8_t*>(bytes);
            for (int f = 0; f < kGameFeatureCount; ++f) {
                if (kGameFeatureMeta[f].is_global) {
                    sync_global_feature_locked(f);
                    continue;
                }
                GameFeatureState& st = g_features[f];
                bool cur = false;
                if (!read_sim_feature_flag(bytes, f, cur)) continue;
                st.observed = true;
                if (!st.overrides.empty()) {
                    if (!st.has_saved_original) {
                        st.saved_original = cur;
                        st.has_saved_original = true;
                    }
                    const bool target = st.overrides.back().second;
                    if (cur != target && write_sim_feature_flag(sim_mut, f, target)) {
                        cur = target;
                    }
                    st.pending_restore = false;
                } else if (st.pending_restore && st.has_saved_original) {
                    if (cur != st.saved_original && write_sim_feature_flag(sim_mut, f, st.saved_original)) {
                        cur = st.saved_original;
                    }
                    st.has_saved_original = false;
                    st.pending_restore = false;
                }
                st.live_value = cur;
            }
        }

        // Snapshot all live vehicles & active player seat (verified build, simulation thread only).
        g_vehicles.clear();
        if (g_layout.vehicle_ready && g_layout.verified_build) {
            if (g_vehicle_sim_ptr != sim) {
                g_vehicle_ptr_to_id.clear();
                g_prev_vehicle_pos.clear();
                g_next_vehicle_id = 1;
                g_vehicle_sim_ptr = sim;
            }
            uintptr_t vec_begin = 0;
            uintptr_t vec_end = 0;
            int32_t active_idx = -1;
            int32_t player_mode = 0;
            if (try_read_sim_field(bytes, g_layout.machines_begin_off, vec_begin) &&
                try_read_sim_field(bytes, g_layout.machines_end_off, vec_end) &&
                vec_begin != 0 && vec_end >= vec_begin && ((vec_end - vec_begin) % sizeof(void*) == 0)) {
                try_read_sim_field(bytes, g_layout.active_machine_idx_off, active_idx);
                try_read_sim_field(bytes, g_layout.player_mode_off, player_mode);
                const size_t count = std::min<size_t>((vec_end - vec_begin) / sizeof(void*), 256);
                const auto* ptr_array = reinterpret_cast<const void* const*>(vec_begin);
                if (count > 0 && memory_readable(ptr_array, count * sizeof(void*))) {
                    std::unordered_map<const void*, PrevVehiclePos> next_prev_pos;
                    std::unordered_map<const void*, uint32_t> next_id_map;
                    g_vehicles.reserve(count);

                    for (size_t i = 0; i < count; ++i) {
                        const void* m_ptr = ptr_array[i];
                        if (!m_ptr || !memory_readable(m_ptr, 0x30)) continue;
                        uintptr_t vtable_addr = 0;
                        std::memcpy(&vtable_addr, m_ptr, sizeof(vtable_addr));
                        if (!is_module_ptr(vtable_addr) ||
                            !memory_readable(reinterpret_cast<const void*>(vtable_addr), 0xB0)) {
                            continue;
                        }
                        const auto* vtable = reinterpret_cast<const uintptr_t*>(vtable_addr);
                        const uintptr_t pos_fn_addr = vtable[0x88 / sizeof(uintptr_t)];
                        const uintptr_t fwd_fn_addr = vtable[0xA0 / sizeof(uintptr_t)];
                        if (!is_module_ptr(pos_fn_addr) || !is_module_ptr(fwd_fn_addr)) continue;

                        alignas(32) double pos_buf[4]{};
                        alignas(16) float fwd_buf[4]{};
                        reinterpret_cast<MachinePosFn>(pos_fn_addr)(pos_buf, m_ptr);
                        reinterpret_cast<MachineFwdFn>(fwd_fn_addr)(fwd_buf, m_ptr);
                        if (!std::isfinite(pos_buf[0]) || !std::isfinite(pos_buf[1]) || !std::isfinite(pos_buf[2])) {
                            continue;
                        }

                        uint32_t vid = 0;
                        const auto id_it = g_vehicle_ptr_to_id.find(m_ptr);
                        if (id_it != g_vehicle_ptr_to_id.end()) {
                            vid = id_it->second;
                        } else {
                            vid = g_next_vehicle_id++;
                        }
                        next_id_map[m_ptr] = vid;

                        VehicleSnapshot vs{};
                        vs.id = vid;
                        vs.slot = static_cast<uint32_t>(i + 1);
                        if (!try_read_sim_string(static_cast<const uint8_t*>(m_ptr), 0x08, vs.name) || vs.name.empty()) {
                            vs.name = "machine_" + std::to_string(vs.slot);
                        }
                        vs.active = (player_mode == 2 && active_idx == static_cast<int32_t>(i));
                        vs.pos_x = pos_buf[0];
                        vs.pos_y = pos_buf[1];
                        vs.pos_z = pos_buf[2];
                        if (std::isfinite(fwd_buf[0]) && std::isfinite(fwd_buf[1]) && std::isfinite(fwd_buf[2])) {
                            vs.dir_x = fwd_buf[0];
                            vs.dir_y = fwd_buf[1];
                            vs.dir_z = fwd_buf[2];
                            vs.yaw = std::atan2(fwd_buf[0], fwd_buf[2]);
                        }

                        const auto prev_it = g_prev_vehicle_pos.find(m_ptr);
                        if (prev_it != g_prev_vehicle_pos.end() && safe_dt > 0.0f) {
                            const double dx = vs.pos_x - prev_it->second.x;
                            const double dy = vs.pos_y - prev_it->second.y;
                            const double dz = vs.pos_z - prev_it->second.z;
                            const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                            if (std::isfinite(dist) && dist < 20.0) {
                                vs.vel_x = static_cast<float>(dx / safe_dt);
                                vs.vel_y = static_cast<float>(dy / safe_dt);
                                vs.vel_z = static_cast<float>(dz / safe_dt);
                                vs.speed = static_cast<float>(dist / safe_dt);
                                vs.speed_kmh = vs.speed * 3.6f;
                            }
                        }
                        next_prev_pos[m_ptr] = PrevVehiclePos{vs.pos_x, vs.pos_y, vs.pos_z};

                        if (vs.active) {
                            const uintptr_t cfg_fn_addr = vtable[0x28 / sizeof(uintptr_t)];
                            if (is_module_ptr(cfg_fn_addr)) {
                                const void* cfg = reinterpret_cast<MachineDriveCfgFn>(cfg_fn_addr)(m_ptr);
                                if (cfg && memory_readable(cfg, 0xB0)) {
                                    const auto* cfg_bytes = static_cast<const uint8_t*>(cfg);
                                    float top_spd = 0.0f;
                                    uintptr_t rng_begin = 0;
                                    uintptr_t rng_end = 0;
                                    int32_t rng_idx = -1;
                                    if (try_read_sim_field(cfg_bytes, 0x6C, top_spd) &&
                                        std::isfinite(top_spd) && top_spd > 0.0f && top_spd < 500.0f) {
                                        vs.has_drive_info = true;
                                        vs.top_speed = top_spd;
                                    }
                                    if (try_read_sim_field(cfg_bytes, 0x88, rng_begin) &&
                                        try_read_sim_field(cfg_bytes, 0x90, rng_end) &&
                                        try_read_sim_field(cfg_bytes, 0xA0, rng_idx) &&
                                        rng_begin != 0 && rng_end >= rng_begin &&
                                        ((rng_end - rng_begin) % 4 == 0)) {
                                        const size_t rcnt = (rng_end - rng_begin) / 4;
                                        if (rcnt > 0 && rcnt <= 32) {
                                            vs.has_drive_info = true;
                                            vs.range_count = static_cast<int32_t>(rcnt);
                                            if (rng_idx >= 0 && static_cast<size_t>(rng_idx) < rcnt) {
                                                vs.range = rng_idx + 1;
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        g_vehicles.push_back(std::move(vs));
                    }
                    g_vehicle_ptr_to_id = std::move(next_id_map);
                    g_prev_vehicle_pos = std::move(next_prev_pos);
                }
            }
        }

        if (g_layout.camera_ready) {
            double ex = 0.0, ey = 0.0, ez = 0.0;
            float yaw = 0.0f, pitch = 0.0f, fov_deg = 0.0f, roll = 0.0f, z_near = 0.1f;
            int32_t mode = -1;
            const bool cam_ok =
                try_read_sim_field(bytes, g_layout.cam_eye_off, ex) &&
                try_read_sim_field(bytes, g_layout.cam_eye_off + 8, ey) &&
                try_read_sim_field(bytes, g_layout.cam_eye_off + 16, ez) &&
                try_read_sim_field(bytes, g_layout.cam_yaw_off, yaw) &&
                try_read_sim_field(bytes, g_layout.cam_pitch_off, pitch) &&
                try_read_sim_field(bytes, g_layout.cam_fov_off, fov_deg);
            if (cam_ok) {
                if (!try_read_sim_field(bytes, g_layout.cam_roll_off, roll)) roll = 0.0f;
                if (!try_read_sim_field(bytes, g_layout.cam_z_near_off, z_near)) z_near = 0.1f;
                if (!g_layout.cam_mode_ready || !try_read_sim_field(bytes, g_layout.cam_mode_off, mode)) {
                    mode = -1;
                }
            }
            if (cam_ok && std::isfinite(ex) && std::isfinite(ey) && std::isfinite(ez) &&
                std::isfinite(yaw) && std::isfinite(pitch) && std::isfinite(fov_deg)) {
                const float cy = std::cos(yaw);
                const float sy = std::sin(yaw);
                const float cp = std::cos(pitch);
                const float sp = std::sin(pitch);
                g_camera.valid = true;
                g_camera.eye_x = ex;
                g_camera.eye_y = ey;
                g_camera.eye_z = ez;
                g_camera.yaw = yaw;
                g_camera.pitch = pitch;
                g_camera.roll = std::isfinite(roll) ? roll : 0.0f;
                g_camera.fov_deg = fov_deg;
                g_camera.z_near = std::isfinite(z_near) ? z_near : 0.1f;
                g_camera.mode_code = mode;
                g_camera.dir_x = sy * cp;
                g_camera.dir_y = sp;
                g_camera.dir_z = -cy * cp;
            }
        }
    }

    for (const auto& item : pending_events) {
        script_host_dispatch_map_event(item.first, item.second);
    }
}

void world_hud_on_frame_begin(bool in_menu, float view_w, float view_h) {
    if (view_w > 0.0f) g_view_w = view_w;
    if (view_h > 0.0f) g_view_h = view_h;

    MapCurrentSnapshot unloaded_map{};
    bool had_active_map = false;

    if (!g_test_override_active) {
        const bool mm_seen = g_minimap_seen_this_frame.exchange(false, std::memory_order_acq_rel);
        const bool sm_seen = g_site_map_seen_this_frame.exchange(false, std::memory_order_acq_rel);
        g_minimap_visible_latched.store(in_menu ? false : mm_seen, std::memory_order_release);
        g_site_map_open_latched.store(in_menu ? false : sm_seen, std::memory_order_release);
        if (in_menu) {
            std::lock_guard<std::mutex> guard(g_world_mutex);
            g_world_time.valid = false;
            g_world_weather.valid = false;
            g_camera.valid = false;
            g_map_bounds.valid = false;
            g_vehicles.clear();
            g_vehicle_ptr_to_id.clear();
            g_prev_vehicle_pos.clear();
            g_next_vehicle_id = 1;
            g_vehicle_sim_ptr = nullptr;
            for (int f = 0; f < kGameFeatureCount; ++f) {
                if (!kGameFeatureMeta[f].is_global) {
                    g_features[f].observed = false;
                    g_features[f].has_saved_original = false;
                    g_features[f].pending_restore = false;
                }
            }
            if (g_map_current.valid) {
                unloaded_map = g_map_current;
                unloaded_map.loaded = false;
                had_active_map = true;
                g_map_current = MapCurrentSnapshot{};
                g_active_sim_ptr = nullptr;
    g_vehicle_sim_ptr = nullptr;
            }
        }
    }

    if (had_active_map) {
        script_host_dispatch_map_event(MapLifecycleEvent::Unloading, unloaded_map);
        script_host_dispatch_map_event(MapLifecycleEvent::Unloaded, unloaded_map);
    }
}

void world_hud_end_sim_tick() {
    // The Sim and its heightmap belong to the game thread and can change after the tick callback.
    tl_live_sim_ptr = nullptr;
}

bool world_hud_get_time(WorldTimeSnapshot& out) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (!g_world_time.valid) return false;
    out = g_world_time;
    return true;
}

bool world_hud_get_weather(WorldWeatherSnapshot& out) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (!g_world_weather.valid) return false;
    out = g_world_weather;
    return true;
}

bool world_hud_get_camera(CameraSnapshot& out) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (!g_camera.valid) return false;
    out = g_camera;
    return true;
}

bool world_hud_get_map_bounds(MapBoundsSnapshot& out) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (!g_map_bounds.valid) return false;
    out = g_map_bounds;
    return true;
}

bool world_hud_get_map_current(MapCurrentSnapshot& out) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (!g_map_current.valid) return false;
    out = g_map_current;
    return true;
}

std::vector<VehicleSnapshot> world_hud_get_vehicles() {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    return g_vehicles;
}

bool world_hud_get_active_vehicle(VehicleSnapshot& out) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    for (const VehicleSnapshot& v : g_vehicles) {
        if (v.active) {
            out = v;
            return true;
        }
    }
    return false;
}

bool world_hud_get_vehicle_by_id(uint32_t id, VehicleSnapshot& out) {
    if (id == 0) return false;
    std::lock_guard<std::mutex> guard(g_world_mutex);
    for (const VehicleSnapshot& v : g_vehicles) {
        if (v.id == id) {
            out = v;
            return true;
        }
    }
    return false;
}

size_t world_hud_vehicle_count() {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    return g_vehicles.size();
}

bool world_hud_is_known_game_feature(const std::string& id) {
    return find_game_feature_index(id) >= 0;
}

static GameFeatureSnapshot build_feature_snapshot_locked(int idx) {
    const GameFeatureMeta& meta = kGameFeatureMeta[idx];
    const GameFeatureState& st = g_features[idx];
    GameFeatureSnapshot snap{};
    snap.id = meta.id;
    snap.label = meta.label;
    snap.overridden = !st.overrides.empty();
    snap.enabled = snap.overridden ? st.overrides.back().second : st.live_value;
    snap.default_enabled = st.has_saved_original ? st.saved_original : st.live_value;
    snap.reversible = true;
    return snap;
}

std::vector<GameFeatureSnapshot> world_hud_list_game_features() {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    std::vector<GameFeatureSnapshot> out;
    if (!g_layout.features_ready && !g_test_override_active) return out;
    sync_global_feature_locked(kFeatHideNativeHud);
    out.reserve(kGameFeatureCount);
    for (int i = 0; i < kGameFeatureCount; ++i) {
        out.push_back(build_feature_snapshot_locked(i));
    }
    return out;
}

bool world_hud_get_game_feature(const std::string& id, GameFeatureSnapshot& out) {
    const int idx = find_game_feature_index(id);
    if (idx < 0) return false;
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (!g_layout.features_ready && !g_test_override_active) return false;
    if (kGameFeatureMeta[idx].is_global) sync_global_feature_locked(idx);
    out = build_feature_snapshot_locked(idx);
    return true;
}

bool world_hud_set_game_feature_override(const std::wstring& mod_id, const std::string& id, bool enabled) {
    const int idx = find_game_feature_index(id);
    if (idx < 0) return false;
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (!g_layout.features_ready && !g_test_override_active) return false;
    GameFeatureState& st = g_features[idx];
    auto& ov = st.overrides;
    ov.erase(std::remove_if(ov.begin(), ov.end(),
                            [&mod_id](const auto& item) { return item.first == mod_id; }),
             ov.end());
    ov.emplace_back(mod_id, enabled);
    st.pending_restore = false;
    if (kGameFeatureMeta[idx].is_global || g_test_override_active) {
        if (kGameFeatureMeta[idx].is_global) {
            sync_global_feature_locked(idx);
        } else {
            if (!st.has_saved_original) {
                st.saved_original = st.live_value;
                st.has_saved_original = true;
            }
            st.live_value = enabled;
            st.observed = true;
        }
    }
    return true;
}

bool world_hud_clear_game_feature_override(const std::wstring& mod_id, const std::string& id) {
    const int idx = find_game_feature_index(id);
    if (idx < 0) return false;
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (!g_layout.features_ready && !g_test_override_active) return false;
    GameFeatureState& st = g_features[idx];
    auto& ov = st.overrides;
    const size_t before = ov.size();
    ov.erase(std::remove_if(ov.begin(), ov.end(),
                            [&mod_id](const auto& item) { return item.first == mod_id; }),
             ov.end());
    const bool removed = (ov.size() != before);
    if (ov.empty() && st.has_saved_original) {
        st.pending_restore = true;
        if (kGameFeatureMeta[idx].is_global) {
            sync_global_feature_locked(idx);
        } else if (g_test_override_active) {
            st.live_value = st.saved_original;
            st.has_saved_original = false;
            st.pending_restore = false;
        }
    } else if (!ov.empty() && (kGameFeatureMeta[idx].is_global || g_test_override_active)) {
        if (kGameFeatureMeta[idx].is_global) {
            sync_global_feature_locked(idx);
        } else {
            st.live_value = ov.back().second;
        }
    }
    return removed;
}

void world_hud_restore_all_game_features() {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    for (int i = 0; i < kGameFeatureCount; ++i) {
        GameFeatureState& st = g_features[i];
        st.overrides.clear();
        if (st.has_saved_original) {
            st.pending_restore = true;
            if (kGameFeatureMeta[i].is_global) {
                sync_global_feature_locked(i);
            } else if (g_test_override_active) {
                st.live_value = st.saved_original;
                st.has_saved_original = false;
                st.pending_restore = false;
            }
        }
    }
}

bool world_hud_query_height_at(float x, float z, float& height_out) {
    if (!std::isfinite(x) || !std::isfinite(z)) return false;
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (g_test_override_active) {
        if (g_test_cell_size <= 0.001f || g_test_grid_nx <= 0 || g_test_grid_nz <= 0) return false;
        const double ix = std::floor(static_cast<double>(x) / g_test_cell_size) - g_test_grid_ox;
        const double iz = std::floor(static_cast<double>(z) / g_test_cell_size) - g_test_grid_oz;
        if (ix >= 0 && ix < g_test_grid_nx && iz >= 0 && iz < g_test_grid_nz) {
            const size_t idx = static_cast<size_t>(iz) * static_cast<size_t>(g_test_grid_nx) + static_cast<size_t>(ix);
            if (idx < g_test_height_grid.size()) {
                height_out = g_test_height_grid[idx];
                return std::isfinite(height_out);
            }
        }
        height_out = g_test_fallback_h;
        return std::isfinite(height_out);
    }

    if (!g_layout.world_ready || !tl_live_sim_ptr) return false;
    const auto* bytes = static_cast<const uint8_t*>(tl_live_sim_ptr);
    float cell_size = 0.0f;
    if (!try_read_sim_field(bytes, g_layout.cell_size_off, cell_size) ||
        !std::isfinite(cell_size) || cell_size <= 0.001f || cell_size > 100.0f) return false;
    int32_t nx = 0;
    int32_t nz = 0;
    if (!try_read_sim_field(bytes, g_layout.grid_nx_off, nx) ||
        !try_read_sim_field(bytes, g_layout.grid_nz_off, nz) ||
        nx <= 0 || nx > 16384 || nz <= 0 || nz > 16384) return false;
    int32_t ox = 0;
    int32_t oz = 0;
    if (!try_read_sim_field(bytes, g_layout.grid_ox_off, ox) ||
        !try_read_sim_field(bytes, g_layout.grid_oz_off, oz)) return false;
    const double ix = std::floor(static_cast<double>(x) / cell_size) - ox;
    const double iz = std::floor(static_cast<double>(z) / cell_size) - oz;
    if (ix >= 0 && ix < nx && iz >= 0 && iz < nz) {
        const float* heights = nullptr;
        if (!try_read_sim_field(bytes, g_layout.heights_ptr_off, heights) || !heights) return false;
        const size_t idx = static_cast<size_t>(iz) * static_cast<size_t>(nx) + static_cast<size_t>(ix);
        if (!memory_readable(heights + idx, sizeof(float))) return false;
        const float h = heights[idx];
        if (std::isfinite(h)) {
            height_out = h;
            return true;
        }
        return false;
    }
    float fb = 0.0f;
    if (try_read_sim_field(bytes, g_layout.fallback_h_off, fb) && std::isfinite(fb)) {
        height_out = fb;
        return true;
    }
    return false;
}

bool world_hud_is_map_open() {
    return g_site_map_open_latched.load(std::memory_order_acquire);
}

bool world_hud_is_minimap_visible() {
    return g_minimap_visible_latched.load(std::memory_order_acquire);
}

std::vector<std::string> world_hud_list_slots() {
    std::vector<std::string> out;
    bool any_hooked = false;
    for (int i = 0; i < kHudSlotCount; ++i) {
        if (g_hud_slot_hooked[i]) {
            any_hooked = true;
            out.emplace_back(kHudSlotMeta[i].name);
        }
    }
    if (!any_hooked && g_test_override_active) {
        for (int i = 0; i < kHudSlotCount; ++i) {
            out.emplace_back(kHudSlotMeta[i].name);
        }
    }
    return out;
}

bool world_hud_is_known_slot(const std::string& name) {
    return world_hud_slot_index(name) >= 0;
}

int world_hud_slot_index(const std::string& name) {
    for (int i = 0; i < kHudSlotCount; ++i) {
        if (name == kHudSlotMeta[i].name) return i;
    }
    return -1;
}

const char* world_hud_slot_name(int index) {
    if (index < 0 || index >= kHudSlotCount) return nullptr;
    return kHudSlotMeta[index].name;
}

bool world_hud_slot_active(int index) {
    if (index < 0 || index >= kHudSlotCount) return false;
    return g_hud_slot_hooked[index] || g_test_override_active;
}

void world_hud_set_test_state(const WorldTimeSnapshot* time_snap,
                              const WorldWeatherSnapshot* weather_snap,
                              const CameraSnapshot* cam_snap,
                              const MapBoundsSnapshot* bounds_snap,
                              bool map_open, bool minimap_visible,
                              const float* height_grid, int32_t grid_nx, int32_t grid_nz,
                              int32_t grid_ox, int32_t grid_oz, float cell_size, float fallback_h) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    g_test_override_active = true;
    tl_live_sim_ptr = nullptr;
    g_world_time = time_snap ? *time_snap : WorldTimeSnapshot{};
    g_world_weather = weather_snap ? *weather_snap : WorldWeatherSnapshot{};
    g_camera = cam_snap ? *cam_snap : CameraSnapshot{};
    g_map_bounds = bounds_snap ? *bounds_snap : MapBoundsSnapshot{};
    g_site_map_open_latched.store(map_open, std::memory_order_release);
    g_minimap_visible_latched.store(minimap_visible, std::memory_order_release);
    g_test_grid_nx = grid_nx;
    g_test_grid_nz = grid_nz;
    g_test_grid_ox = grid_ox;
    g_test_grid_oz = grid_oz;
    g_test_cell_size = cell_size;
    g_test_fallback_h = fallback_h;
    if (height_grid && grid_nx > 0 && grid_nz > 0) {
        g_test_height_grid.assign(height_grid, height_grid + static_cast<size_t>(grid_nx) * static_cast<size_t>(grid_nz));
    } else {
        g_test_height_grid.clear();
    }
}

void world_hud_set_test_map(const MapCurrentSnapshot* map_snap, bool emit_lifecycle_events) {
    std::vector<std::pair<MapLifecycleEvent, MapCurrentSnapshot>> pending_events;
    {
        std::lock_guard<std::mutex> guard(g_world_mutex);
        g_test_override_active = true;
        if (!map_snap || !map_snap->valid) {
            if (g_map_current.valid) {
                MapCurrentSnapshot prev = g_map_current;
                prev.loaded = false;
                g_map_current = MapCurrentSnapshot{};
                g_active_sim_ptr = nullptr;
    g_vehicle_sim_ptr = nullptr;
                if (emit_lifecycle_events) {
                    pending_events.emplace_back(MapLifecycleEvent::Unloading, prev);
                    pending_events.emplace_back(MapLifecycleEvent::Unloaded, prev);
                }
            }
        } else {
            MapCurrentSnapshot next = *map_snap;
            next.valid = true;
            if (!next.bounds.valid && g_map_bounds.valid) {
                next.bounds = g_map_bounds;
            }
            if (!g_map_current.valid) {
                g_map_current = next;
                if (emit_lifecycle_events && next.loaded) {
                    pending_events.emplace_back(MapLifecycleEvent::Loaded, next);
                }
            } else if (g_map_current.id != next.id || g_map_current.name != next.name) {
                MapCurrentSnapshot prev = g_map_current;
                prev.loaded = false;
                g_map_current = next;
                if (emit_lifecycle_events) {
                    pending_events.emplace_back(MapLifecycleEvent::Unloading, prev);
                    pending_events.emplace_back(MapLifecycleEvent::Unloaded, prev);
                    if (next.loaded) {
                        pending_events.emplace_back(MapLifecycleEvent::Loaded, next);
                    }
                }
            } else {
                g_map_current = next;
            }
        }
    }
    for (const auto& item : pending_events) {
        script_host_dispatch_map_event(item.first, item.second);
    }
}

void world_hud_set_test_vehicles(const std::vector<VehicleSnapshot>& vehicles) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    g_test_override_active = true;
    g_vehicles = vehicles;
}

void world_hud_set_test_feature_defaults(bool weather_cycle, bool weather_precip,
                                         bool open_edge_water, bool drive_right, bool hide_native_hud) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    g_test_override_active = true;
    const bool vals[kGameFeatureCount] = {
        weather_cycle, weather_precip, open_edge_water, drive_right, hide_native_hud
    };
    for (int i = 0; i < kGameFeatureCount; ++i) {
        g_features[i] = GameFeatureState{};
        g_features[i].observed = true;
        g_features[i].live_value = vals[i];
    }
}

void world_hud_reset_test_state() {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    g_test_override_active = false;
    tl_live_sim_ptr = nullptr;
    g_active_sim_ptr = nullptr;
    g_vehicle_sim_ptr = nullptr;
    g_world_time = WorldTimeSnapshot{};
    g_world_weather = WorldWeatherSnapshot{};
    g_camera = CameraSnapshot{};
    g_map_bounds = MapBoundsSnapshot{};
    g_map_current = MapCurrentSnapshot{};
    g_known_sites.clear();
    g_last_opened_site_id.clear();
    g_vehicles.clear();
    g_vehicle_ptr_to_id.clear();
    g_prev_vehicle_pos.clear();
    g_next_vehicle_id = 1;
    for (int i = 0; i < kGameFeatureCount; ++i) {
        g_features[i] = GameFeatureState{};
    }
    g_test_height_grid.clear();
    g_test_grid_nx = 0;
    g_test_grid_nz = 0;
    g_site_map_open_latched.store(false, std::memory_order_release);
    g_minimap_visible_latched.store(false, std::memory_order_release);
}

} // namespace dt_hook
