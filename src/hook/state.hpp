#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>

#include "third_party/minhook/include/MinHook.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <deque>
#include <limits>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#define ML_STRINGIFY_IMPL(x) #x
#define ML_STRINGIFY(x) ML_STRINGIFY_IMPL(x)
#ifdef MODLOADER_VERSION_RAW
#define MODLOADER_VERSION ML_STRINGIFY(MODLOADER_VERSION_RAW)
#elif !defined(MODLOADER_VERSION)
#define MODLOADER_VERSION "0.8.13-dev8"
#endif

namespace dt_hook {

struct ActiveMod {
    std::wstring id;
    std::wstring name;
    unsigned int overrides = 0;
    unsigned int confirmed = 0;
    unsigned int errors = 0;
    unsigned int pending = 0;
    unsigned int observed = 0;
    unsigned int parser_errors = 0;
};

struct ActiveResource {
    std::wstring path;
    std::wstring mod_id;
    std::wstring mod;
    std::string sha256;
    std::string state = "NOT_ACCESSED";
    unsigned int attempts = 0;
    unsigned int successes = 0;
    unsigned int failures = 0;
    unsigned int parser_errors = 0;
    std::wstring source_relative;
};

struct ParserDiagnostic {
    std::wstring path;
    std::wstring mod_id;
    std::wstring mod;
    std::string message;
    unsigned int occurrences = 1;
};

struct RuntimeCounts {
    unsigned int confirmed = 0;
    unsigned int errors = 0;
    unsigned int pending = 0;
    unsigned int observed = 0;
    unsigned int total = 0;
};

struct RuntimeEvent {
    unsigned long long sequence = 0;
    unsigned long long elapsed_ms = 0;
    std::string type;
    std::wstring path;
    std::wstring mod_id;
    std::wstring mod;
    std::string result;
    std::string source;
    size_t bytes = 0;
    std::string detail;
};

struct CatalogMod {
    std::wstring id;
    std::wstring name;
    bool enabled = true;
    bool in_profile = true;
    unsigned int order_index = 0;
    int priority = 0;
    unsigned int total_files = 0;
    unsigned int session_overrides = 0;
    std::vector<std::wstring> files;
    std::vector<std::wstring> scripts;
    std::wstring display_name;
    std::wstring version;
    std::wstring author;
    std::wstring description;
    std::wstring validation_error;
};

struct AvailableProfile {
    std::wstring name;
    std::vector<std::wstring> mods;
};

struct DraftConflict {
    std::wstring path;
    std::wstring winner;
    std::vector<std::wstring> losers;
};

struct DraftPreview {
    std::vector<unsigned int> winning_counts;
    std::vector<unsigned int> lost_counts;
    std::vector<unsigned int> conflicts_won;
    std::vector<DraftConflict> conflicts;
    std::unordered_map<std::wstring, size_t> winner_by_path;
    unsigned int enabled_count = 0;
    unsigned int effective_total = 0;
};

struct LiveResourceSnapshot {
    ActiveResource resource;
    bool has_event = false;
    RuntimeEvent latest_event;
};

struct LiveUiSnapshot {
    bool mod_data_valid = false;
    std::string api_state;
    std::string parser_hook_state;
    std::string overlay_mode;
    unsigned long long mod_resource_calls = 0;
    RuntimeCounts counts;
    unsigned int parser_errors_total = 0;
    std::vector<ActiveMod> mods;
    std::vector<LiveResourceSnapshot> resources;
};

struct ActiveScript {
    std::wstring mod_id;
    std::wstring mod_name;
    std::wstring source_path;
    std::string sha256;
    unsigned int priority_rank = 0;
};

struct GameByteString {
    char* data;
    size_t size;
    union {
        char inline_data[16];
        size_t capacity;
    } storage;
};
static_assert(sizeof(GameByteString) == 32);

using GameMalloc = void*(__cdecl*)(size_t);
using GameFree = void(__cdecl*)(void*);
using ResourceOpenFunction = uintptr_t(__fastcall*)(const void*, void**);
using UcrtCommonVfprintfFunction = int(__cdecl*)(unsigned long long, FILE*, const char*, void*, va_list);

constexpr uintptr_t kResourceOpenRva = 0x00D1B030;
constexpr uintptr_t kGameMallocRva = 0x00123F298;
constexpr uintptr_t kGameFreeRva = 0x00123F290;
constexpr size_t kMaxDynamicResourceBytes = 256 * 1024 * 1024;
constexpr size_t kMaxApiEvents = 128;
constexpr char kSupportedGameSha256[] =
    "d8fddd701778b9c4e19ffeedc68243d49bac983c87e6900cc6d14f6997c0e898";
constexpr char kFullGame27140130Sha256[] =
    "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";
constexpr char kFullGame27184849Sha256[] =
    "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";

inline bool is_full_game_27140130(std::string_view hash) {
    return hash == kFullGame27140130Sha256;
}

inline bool is_full_game_27184849(std::string_view hash) {
    return hash == kFullGame27184849Sha256;
}

inline bool is_supported_full_game_hash(std::string_view hash) {
    return is_full_game_27140130(hash) || is_full_game_27184849(hash);
}
constexpr char kModListAction[] = "modloader.mod_list";
constexpr char kPendingConfigMagic[] = "DIRTTOWN_PENDING_CONFIG_V1";
constexpr char kOnboardingChoiceMagic[] = "DIRTTOWN_ONBOARDING_V1";
constexpr char kResourceApiMagic[] = "DIRTTOWN_RESOURCE_API_V3";
constexpr char kMenuResourceApiMagic[] = "DIRTTOWN_RESOURCE_API_V4";

// Shared runtime state
extern HMODULE g_module;
extern std::wstring g_log_path;
extern std::wstring g_module_directory;
extern std::wstring g_runtime_directory;
extern std::wstring g_game_data_prefix;
extern std::wstring g_mods_root;
extern std::wstring g_mods_root_final;
extern std::wstring g_zip_mods_root;
extern std::wstring g_zip_mods_root_final;
bool resolve_dynamic_source_root(const std::wstring& source_relative,
                                 const std::wstring*& base_root_out,
                                 const std::wstring*& final_root_out,
                                 std::wstring& sub_relative_out);
extern std::string g_session_id;
extern std::string g_archive_hash;
extern std::string g_overlay_mode;
extern std::string g_draft_overlay_mode;
extern bool g_debug_mode;
extern bool g_draft_debug_mode;
extern bool g_saved_debug_mode;
extern bool g_telemetry_enabled;
extern bool g_telemetry_blocked;
extern std::string g_onboarding_mode;
extern std::string g_onboarding_version;
extern std::vector<std::string> g_onboarding_bullets;
bool write_onboarding_choice_file(bool telemetry_enabled, bool acknowledge_only = false);
bool read_auto_update_settings(bool& automatic_out, std::string& channel_out);
bool write_auto_update_settings(bool automatic, const std::string& channel);
extern std::vector<ActiveMod> g_mods;
extern std::vector<ActiveResource> g_resources;
extern std::vector<ActiveScript> g_scripts;
extern bool g_has_catalog;
extern std::wstring g_profile_name;
extern std::wstring g_draft_profile_name;
extern std::vector<AvailableProfile> g_available_profiles;
extern std::vector<CatalogMod> g_initial_catalog;
extern std::vector<CatalogMod> g_draft_catalog;
extern std::vector<CatalogMod> g_saved_catalog;
extern std::string g_saved_overlay_mode;
extern std::wstring g_saved_profile_name;
extern std::set<std::wstring> g_expanded_mods;
extern std::vector<ParserDiagnostic> g_parser_diagnostics;
extern std::deque<RuntimeEvent> g_api_events;
extern unsigned long long g_next_event_sequence;
extern unsigned long long g_events_dropped;
extern ULONGLONG g_process_start_tick;
extern std::unordered_map<std::wstring, size_t> g_resource_index;
extern std::mutex g_state_mutex;
extern bool g_mod_data_valid;
extern bool g_panel_open;
extern bool g_native_menu_requested;
extern std::atomic<bool> g_native_menu_active;
extern std::atomic<bool> g_frame_hook_active;
extern std::atomic<bool> g_in_game_ui_active;
extern std::atomic<bool> g_tick_hook_active;
extern std::atomic<bool> g_input_api_active;
extern std::atomic<bool> g_cursor_hook_active;
extern std::atomic<bool> g_world_api_active;
extern std::atomic<bool> g_camera_api_active;
extern std::atomic<bool> g_map_api_active;
extern std::atomic<bool> g_map_circle_textured_active;
extern std::atomic<bool> g_native_hud_api_active;
extern std::atomic<bool> g_vehicle_api_active;
extern std::atomic<bool> g_game_features_active;
extern std::atomic<bool> g_weather_control_active;
extern std::atomic<bool> g_env_control_active;
extern std::atomic<bool> g_ui_cursor_mode;
extern std::atomic<unsigned long long> g_mod_list_presses;
extern int g_panel_tab;
extern int g_status_filter;
extern bool g_saved_pending_restart;
extern bool g_request_native_quit;
extern std::string g_manage_notice;
extern uint32_t g_manage_notice_color;
extern float g_cached_button_row_h;
extern bool g_runtime_status_valid;
extern std::string g_resource_api_state;
extern std::string g_runtime_state;
extern std::string g_runtime_parser_hook_state;
extern unsigned int g_runtime_parser_errors;
extern RuntimeCounts g_runtime_counts;
extern unsigned long long g_runtime_hook_calls;
extern unsigned long long g_runtime_mod_resource_calls;
extern std::string g_game_executable_hash;
extern std::string g_parser_hook_state;
extern std::atomic<unsigned long long> g_resource_open_calls;
extern std::atomic<unsigned long long> g_mod_resource_open_calls;
extern std::atomic<bool> g_resource_status_dirty;
extern HANDLE g_resource_status_event;
extern ResourceOpenFunction g_original_resource_open;
extern UcrtCommonVfprintfFunction g_original_common_vfprintf;
extern GameMalloc g_resolved_game_malloc;
extern GameFree g_resolved_game_free;
extern std::string g_resource_resolve_method;

// Common utilities & metadata (metadata.cpp)
void log_line(const char* level, const char* format, ...);
std::wstring lua_log_path();
void reset_lua_log_state();
void emit_lua_log(const char* level, const std::string& mod_id, const std::string& message);
std::wstring module_directory();
bool read_file(const std::wstring& path, std::string& output);
bool decode_hex(const std::string& encoded, std::string& decoded);
std::string encode_hex(const std::string& value);
bool utf8_to_wide(const std::string& text, std::wstring& output);
bool wide_to_utf8(const std::wstring& text, std::string& output);
std::string to_utf8_lossy(const std::wstring& value);
std::vector<std::string> split_fields(const std::string& line);
bool valid_relative_path(const std::wstring& path);
bool valid_mod_folder_name(const std::wstring& name);
bool valid_hex(const std::string& text, size_t expected_size);
bool parse_count(const std::string& text, unsigned int& value);
bool parse_u64(const std::string& text, unsigned long long& value);
bool parse_u32(const std::string& text, unsigned int& value);
bool parse_i32(const std::string& text, int& value);
std::wstring lower_key(std::wstring value);
bool sha256_file(const std::wstring& path, std::string& digest);
bool sha256_bytes(const std::vector<char>& bytes, std::string& digest);
std::wstring final_path_for_handle(HANDLE handle);
bool initialize_mods_root(const std::wstring& root, std::wstring& final_root);
void append_event_locked(const ActiveResource& resource, const char* type,
                         const char* result, const char* source, size_t bytes,
                         const std::string& detail);
bool write_hook_ready(const std::wstring& directory);
bool read_session_metadata();

// Draft load-order helpers (metadata.cpp)
DraftPreview recompute_draft_preview(const std::vector<CatalogMod>& draft);
void apply_draft_profile(std::vector<CatalogMod>& draft,
                         const std::vector<AvailableProfile>& profiles,
                         const std::wstring& profile_name);
bool cycle_draft_profile(std::vector<CatalogMod>& draft,
                         const std::vector<AvailableProfile>& profiles,
                         std::wstring& active_profile);
bool draft_has_changes(const std::vector<CatalogMod>& initial, const std::vector<CatalogMod>& draft);
bool has_unsaved_manage_changes();
bool draft_mod_changed(const std::vector<CatalogMod>& initial, const std::vector<CatalogMod>& draft, size_t index);
bool toggle_draft_mod(std::vector<CatalogMod>& draft, size_t index);
unsigned int set_all_draft_mods_enabled(std::vector<CatalogMod>& draft, bool enabled);
bool move_draft_mod(std::vector<CatalogMod>& draft, size_t index, int delta);
bool write_pending_mod_config(const std::wstring& directory, const std::string& session_id,
                              DWORD pid, const std::vector<CatalogMod>& draft, const char* action,
                              const std::string& overlay_mode = "", bool include_profile = false,
                              const std::wstring& profile_name = L"", bool include_debug = false,
                              bool debug_mode = false);

// Resource hook & status API (resource_hook.cpp)
bool replace_game_bytes_with_allocator(void** output, const std::vector<char>& bytes,
                                       std::string& failure, GameMalloc game_malloc, GameFree game_free);
bool install_resource_api();
std::wstring resource_api_status_path();
bool write_resource_api_status();
bool read_resource_api_status();
DWORD WINAPI resource_status_writer_thread(void*);

// Parser diagnostic hook (parser_hook.cpp)
void record_parser_diagnostic(const char* message);
int __cdecl common_vfprintf_detour(unsigned long long options, FILE* stream,
                                   const char* format, void* locale, va_list arguments);
bool install_parser_diagnostic_hook();

// Native ImGui panel (ui_panel.cpp)
const RuntimeEvent* latest_resource_event_locked(const ActiveResource& resource);
std::wstring runtime_event_text(const RuntimeEvent* event);
COLORREF runtime_event_color(const RuntimeEvent* event);
LiveUiSnapshot capture_live_ui_snapshot();
std::vector<int> filtered_snapshot_rows(const LiveUiSnapshot& snapshot, int filter);
bool install_native_menu();
bool install_frame_ui_hook();
bool ui_is_imgui_capturing_input();
bool ui_get_cursor_screen_pos(float& x_out, float& y_out);
void* ui_get_window_draw_list();
void ui_draw_map_marker(void* draw_list, float px, float py, uint32_t rgba, const char* label);
void ui_run_native_hud_extend(int slot, float view_w, float view_h);
bool ui_run_native_hud_replace(int slot, float view_w, float view_h,
                               uint8_t default_anchor, float default_x, float default_y, float default_width);

// Simulation tick & input layer hooks (sim_input_hook.cpp)
bool install_tick_hook();
bool install_input_hook();
bool install_cursor_mode_hook();
void sim_input_on_frame_begin(bool in_menu);

// World, camera, map/minimap, vehicle, game features, weather/env, and native HUD hooks (world_hud_hook.cpp)
struct WorldTimeSnapshot;
struct WorldWeatherSnapshot;
struct WorldWeatherOverride;
struct WorldEnvSnapshot;
struct WorldEnvOverride;
struct CameraSnapshot;
struct MapBoundsSnapshot;
struct MapCurrentSnapshot;
struct VehicleSnapshot;
struct GameFeatureSnapshot;
bool install_world_camera_hooks();
bool install_map_and_hud_hooks();
void world_hud_note_site_resource(const std::wstring& relative_path, const char* data, size_t size);
void world_hud_capture_sim_snapshot(const void* sim, float sim_dt);
void world_hud_process_vehicle_commands(void* sim);
void world_hud_step_player_fly(void* sim, float dt);
void world_hud_end_sim_tick();
void world_hud_on_frame_begin(bool in_menu, float view_w, float view_h);
bool world_hud_get_time(WorldTimeSnapshot& out);
bool world_hud_get_weather(WorldWeatherSnapshot& out);
bool world_hud_set_weather_override(const std::wstring& mod_id, const WorldWeatherOverride& ov);
bool world_hud_clear_weather_override(const std::wstring& mod_id);
void world_hud_restore_all_weather();
bool world_hud_get_env(WorldEnvSnapshot& out);
bool world_hud_set_env_override(const std::wstring& mod_id, const WorldEnvOverride& ov);
bool world_hud_clear_env_override(const std::wstring& mod_id);
void world_hud_restore_all_env();
bool world_hud_get_camera(CameraSnapshot& out);
bool world_hud_get_map_bounds(MapBoundsSnapshot& out);
bool world_hud_get_map_current(MapCurrentSnapshot& out);
std::vector<VehicleSnapshot> world_hud_get_vehicles();
bool world_hud_get_active_vehicle(VehicleSnapshot& out);
bool world_hud_local_context_available();
bool world_hud_local_gameplay_active();
struct GameSessionSnapshot {
    const char* mode = nullptr;
    const char* role = nullptr;
};
GameSessionSnapshot world_hud_game_session();
bool world_hud_get_local_player(VehicleSnapshot& out);
bool world_hud_player_teleport_available();
bool world_hud_vehicle_teleport_available();
const char* world_hud_teleport_local_player(float x, float z, bool has_yaw, float yaw,
                                            bool with_vehicle, const char*& detail);
const char* world_hud_teleport_vehicle(uint32_t id, float x, float z, bool has_yaw, float yaw,
                                       const char*& detail);
bool world_hud_vehicle_seat_available();
const char* world_hud_enter_vehicle(uint32_t id, int32_t seat_index, bool instant_camera = true);
const char* world_hud_exit_vehicle();
bool world_hud_player_fly_available();
struct PlayerFlySnapshot {
    bool active = false;
    bool noclip = false;
    float speed = 18.0f;
    double pos_x = 0.0;
    double pos_y = 0.0;
    double pos_z = 0.0;
};
bool world_hud_get_player_fly(PlayerFlySnapshot& out);
const char* world_hud_set_player_fly(bool enabled, bool has_noclip, bool noclip,
                                     bool has_speed, float speed);
void world_hud_clear_player_fly();
bool world_hud_vehicle_model_paint_available();
bool world_hud_vehicle_model_paint_profile_available();
const char* world_hud_set_vehicle_model_paint(std::string_view model, std::string_view part,
                                              const std::array<float, 3>& rgb, bool save_in_profile);
struct EconomyStatsSnapshot {
    double balance = 0.0;
    double starting_balance = 0.0;
    double total_sales = 0.0;
    double recovery_paid = 0.0;
    double net_change = 0.0;
};
bool world_hud_get_balance(double& out);
bool world_hud_get_economy_stats(EconomyStatsSnapshot& out);
const char* world_hud_change_balance(double value, bool absolute, double& out);
bool world_hud_get_vehicle_by_id(uint32_t id, VehicleSnapshot& out);
size_t world_hud_vehicle_count();
bool world_hud_vehicle_tuning_available();
bool world_hud_vehicle_physics_available();
bool world_hud_vehicle_traction_available();
bool world_hud_vehicle_top_speed_available();
void world_hud_begin_vehicle_physics(const void* sim);
void world_hud_end_vehicle_physics();
enum class VehiclePhysicsProperty { EngineTorque, EngineMaxRpm, GearRatioScale, Rimpull, EnginePower, TopSpeed };
const char* world_hud_set_vehicle_physics(const std::wstring& owner, uint32_t id,
                                         VehiclePhysicsProperty property, float value);
bool world_hud_vehicle_lifecycle_available();
bool world_hud_vehicle_placement_available();
bool world_hud_vehicle_catalog_available();
struct VehicleSpawnOption {
    const char* class_name;
    bool delivery;
    bool placement;
};
std::vector<VehicleSpawnOption> world_hud_vehicle_spawn_options();
struct VehicleSpawnPlacement {
    enum class Mode { Delivery, InFront, Coordinates };
    Mode mode = Mode::Delivery;
    float x = 0.0f;
    float z = 0.0f;
};
const char* world_hud_queue_vehicle_command(const std::wstring& owner, std::string class_name,
                                            uint32_t vehicle_id, VehicleSpawnPlacement placement,
                                            uint32_t& request_id);
const char* world_hud_take_vehicle_result(const std::wstring& owner, uint32_t request_id,
                                          uint32_t& vehicle_id, const char*& error);
void world_hud_clear_vehicle_commands();
const char* world_hud_set_vehicle_range(const std::wstring& owner, uint32_t id, int32_t range);
void world_hud_clear_vehicle_tuning();
bool world_hud_is_known_game_feature(const std::string& id);
std::vector<GameFeatureSnapshot> world_hud_list_game_features();
bool world_hud_get_game_feature(const std::string& id, GameFeatureSnapshot& out);
bool world_hud_set_game_feature_override(const std::wstring& mod_id, const std::string& id, bool enabled);
bool world_hud_clear_game_feature_override(const std::wstring& mod_id, const std::string& id);
bool world_hud_clear_game_feature_overrides(const std::wstring& mod_id);
void world_hud_restore_all_game_features();
bool world_hud_query_height_at(float x, float z, float& height_out);
bool world_hud_is_map_open();
bool world_hud_is_minimap_visible();
std::vector<std::string> world_hud_list_slots();
bool world_hud_windows_available();
std::vector<std::string> world_hud_list_drawn_windows();
void world_hud_note_native_window(uintptr_t begin_return_rva, bool drawn);
bool world_hud_is_known_slot(const std::string& name);
int world_hud_slot_index(const std::string& name);
const char* world_hud_slot_name(int index);
bool world_hud_slot_active(int index);
bool world_hud_slot_has_window(int index);
void world_hud_set_test_state(const WorldTimeSnapshot* time_snap,
                              const WorldWeatherSnapshot* weather_snap,
                              const CameraSnapshot* cam_snap,
                              const MapBoundsSnapshot* bounds_snap,
                              bool map_open, bool minimap_visible,
                              const float* height_grid, int32_t grid_nx, int32_t grid_nz,
                              int32_t grid_ox, int32_t grid_oz, float cell_size, float fallback_h);
void world_hud_set_test_map(const MapCurrentSnapshot* map_snap, bool emit_lifecycle_events = true);
void world_hud_set_test_vehicles(const std::vector<VehicleSnapshot>& vehicles);
void world_hud_set_test_local_context(void* sim);
void world_hud_set_test_feature_defaults(bool weather_cycle, bool weather_precip,
                                         bool open_edge_water, bool drive_right, bool hide_native_hud);
struct MapTextureSlotSnapshot {
    bool available = false;
    void* tex_data = nullptr;
    uint64_t tex_id = 0;
    float uv0_x = 0.0f;
    float uv0_y = 0.0f;
    float uv1_x = 1.0f;
    float uv1_y = 1.0f;
    unsigned long long captured_frame = 0;
    const void* live_slot_ptr = nullptr;
};

struct MapTexturesSnapshot {
    MapTextureSlotSnapshot site_map{};
    MapTextureSlotSnapshot minimap{};
};

bool world_hud_get_map_textures(MapTexturesSnapshot& out);
bool world_hud_validate_live_map_texture(const MapTextureSlotSnapshot& slot);
void world_hud_on_gpu_texture_released(uint64_t tex_id);
void world_hud_set_test_map_textures(const MapTexturesSnapshot* snap);
void world_hud_set_test_env(const WorldEnvSnapshot* env_snap);
void world_hud_reset_test_state();

} // namespace dt_hook
