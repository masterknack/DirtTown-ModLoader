#include "state.hpp"
#include "scanner.hpp"
#include "script_host.hpp"
#include "vehicle_paint.hpp"

#include <array>
#include <cmath>
#include <optional>

namespace dt_hook {

namespace {

struct ImVec2Raw {
    float x = 0.0f;
    float y = 0.0f;
};
static_assert(sizeof(ImVec2Raw) == 8);

struct DriveLayout {
    uint32_t machine_rpm;
    uint32_t max_rpm;
    uint32_t top_speed;
    uint32_t ranges_begin;
    uint32_t ranges_end;
    uint32_t range_index;
};

// Machine debug RPM and the game's own drive parser/seat telemetry readers.
constexpr DriveLayout kDemoDrive{0x8B8, 0x5C, 0x6C, 0x88, 0x90, 0xA0};

struct FullHudWindow {
    uintptr_t begin_return;
    const char* name;
    int slot;
};

enum HudSlot : int {
    kHudNone = -1,
    kHudVehicle = 0,
    kHudMissionNote = 1,
    kHudMinimap = 2,
    kHudStickCard = 3,
    kHudBrief = 4,
    kHudSiteMap = 5,
    kHudBalance = 6,
    kHudTruck = 7,
    kHudTrack = 8,
    kHudToolBelt = 9,
    kHudDebugDump = 10,
    kHudSlotCount = 11,
};

struct FullWorldBuildProfile {
    DriveLayout drive;
    uint32_t drive_force_off;
    uintptr_t drive_ranges_rva;
    uintptr_t drive_input_return_rva;
    std::array<uintptr_t, 3> wheel_drive_getters;
    std::array<uintptr_t, 2> wheel_drive_call_returns;
    std::array<uintptr_t, 4> traction_drive_getters;
    std::array<uintptr_t, 2> traction_drive_call_returns;
    std::array<uintptr_t, 3> top_speed_call_returns;

    uintptr_t spawn_machine_rva;
    uintptr_t ship_class_rva;
    uintptr_t ship_class_check_call_rva;
    uintptr_t place_machine_rva;
    uintptr_t place_machine_call_rva;
    uintptr_t assign_owner_rva;
    uintptr_t assign_owner_call_rva;
    uintptr_t send_back_rva;
    uintptr_t machine_occupied_rva;
    uintptr_t placed_remove_call_rva;
    uintptr_t find_send_back_slot_rva;
    uintptr_t machine_companion_rva;
    uintptr_t remove_machine_rva;

    uint32_t site_name_off;
    uint32_t weather_snow_off;
    uint32_t weather_temp_off;
    uint32_t weather_rain_off;
    uint32_t weather_cycle_off;
    uint32_t weather_precip_off;
    uint32_t restricted_off;
    uint32_t recording_off;
    uint32_t credits_off;
    uint32_t first_walker_off;
    uint32_t machines_begin_off;
    uint32_t machines_end_off;
    uint32_t host_off;
    uint32_t active_machine_idx_off;
    uint32_t player_mode_off;
    uint32_t local_player_index_off;
    uint32_t owners_off;
    uint32_t disconnected_off;
    uint32_t network_off;
    uint32_t replay_off;
    uint32_t sim_tick_off;
    uintptr_t sim_look_off;
    uint32_t cam_mode_off;
    uint32_t cam_eye_off;
    uint32_t cam_yaw_off;
    uint32_t cam_pitch_off;
    uint32_t cam_fov_off;
    uint32_t cam_roll_off;
    uint32_t cam_z_near_off;
    uint32_t hide_native_hud_rva;

    uintptr_t look_sync_rva;
    uintptr_t look_gameplay_return_rva;

    uintptr_t imgui_begin_rva;
    uintptr_t hud_mission_rva;
    uintptr_t hud_stick_card_rva;
    uintptr_t hud_brief_rva;
    uintptr_t hud_balance_rva;
    uintptr_t hud_truck_rva;
    uintptr_t hud_track_rva;
    uintptr_t hud_tool_belt_rva;
    uintptr_t hud_debug_dump_rva;
    uintptr_t tool_belt_return_rva;
    uintptr_t debug_dump_return_rva;
    uintptr_t draw_site_map_card_rva;
    uintptr_t minimap_tex_destroy_rva;
    uintptr_t site_map_tex_destroy_rva;
    uintptr_t site_map_dims_rva;
    uintptr_t site_map_theme_init_rva;
    uintptr_t site_map_build_rva;
    uintptr_t sdl_release_gpu_tex_slot_rva;
    std::array<FullHudWindow, 20> hud_windows;

    uintptr_t teleport_footprint_rva;
    uintptr_t teleport_clearance_rva;
    uintptr_t teleport_machine_rva;
    uintptr_t teleport_machine_3d_rva;
    uintptr_t teleport_free_iat_rva;
    uint32_t physics_world_off;
    uintptr_t set_body_enabled_rva;
    uintptr_t walker_vtable_rva;
    uint32_t walker_body_id_off;
    uint32_t walker_yaw_off;
    uint32_t walker_seated_slot_off;
    uintptr_t reason_map_edge_rva;
    uintptr_t reason_water_rva;
    uintptr_t reason_slope_rva;
    uintptr_t reason_solid_rva;
    std::array<std::pair<uintptr_t, uintptr_t>, 6> teleport_calls;
    std::array<std::pair<uintptr_t, uintptr_t>, 3> fly_calls;
    uintptr_t can_enter_machine_rva;
    uintptr_t enter_machine_rva;
    uintptr_t exit_to_walker_rva;
    uintptr_t enter_seat_rva;
    uintptr_t exit_seat_rva;
    uint32_t machine_meta_begin_off;
    std::array<std::pair<uintptr_t, uintptr_t>, 5> seat_calls;
    uint32_t cam_reset_off;
    uintptr_t cam_reset_sim_check_rva;
    uintptr_t cam_reset_ctrl_check_rva;
};

// The full builds store the player's selected range outside the drive config.
constexpr FullWorldBuildProfile kFullWorld27140130{
    .drive = {0xA50, 0x64, 0x74, 0x98, 0xA0, 0},
    .drive_force_off = 0x660,
    .drive_ranges_rva = 0x00780720,
    .drive_input_return_rva = 0x00796BB5,
    .wheel_drive_getters = {0x0198A060, 0x019908B0, 0x01992990},
    .wheel_drive_call_returns = {0x00289839, 0x00289F78},
    .traction_drive_getters = {0x0198CAE0, 0x0198D7F0, 0x019914A0, 0x01993A00},
    .traction_drive_call_returns = {0x0029D193, 0x0029D254},
    .top_speed_call_returns = {0, 0, 0},

    .spawn_machine_rva = 0x00C87A00,
    .ship_class_rva = 0x00C77D60,
    .ship_class_check_call_rva = 0x00FBF1C8,
    .place_machine_rva = 0x00FD5920,
    .place_machine_call_rva = 0x00ADEB96,
    .assign_owner_rva = 0x00FC2A20,
    .assign_owner_call_rva = 0x00FE0681,
    .send_back_rva = 0x00FE4230,
    .machine_occupied_rva = 0x00FC0AC0,
    .placed_remove_call_rva = 0x00FDD689,
    .find_send_back_slot_rva = 0x00C84470,
    .machine_companion_rva = 0x00C7F760,
    .remove_machine_rva = 0x00FD96A0,

    .site_name_off = 0x5AB0,
    .weather_snow_off = 0x804,
    .weather_temp_off = 0x80C,
    .weather_rain_off = 0x860,
    .weather_cycle_off = 0x94C,
    .weather_precip_off = 0x954,
    .restricted_off = 0x10490,
    .recording_off = 0x10492,
    .credits_off = 0x111E8,
    .first_walker_off = 0x14B90,
    .machines_begin_off = 0x14C60,
    .machines_end_off = 0x14C68,
    .host_off = 0x15069,
    .active_machine_idx_off = 0x1506C,
    .player_mode_off = 0x15070,
    .local_player_index_off = 0x15134,
    .owners_off = 0x15138,
    .disconnected_off = 0x15790,
    .network_off = 0x157E8,
    .replay_off = 0x157EA,
    .sim_tick_off = 0x164D8,
    .sim_look_off = 0x253A8,
    .cam_mode_off = 0x33EE0,
    .cam_eye_off = 0x343A0,
    .cam_yaw_off = 0x343C0,
    .cam_pitch_off = 0x343C4,
    .cam_fov_off = 0x343C8,
    .cam_roll_off = 0x343CC,
    .cam_z_near_off = 0x343D0,
    .hide_native_hud_rva = 0x01AF2E90,

    .look_sync_rva = 0x009DA780,
    .look_gameplay_return_rva = 0x00798117,

    .imgui_begin_rva = 0x01790410,
    .hud_mission_rva = 0x01231AD0,
    .hud_stick_card_rva = 0x0128EF10,
    .hud_brief_rva = 0x011C0C40,
    .hud_balance_rva = 0x011FC710,
    .hud_truck_rva = 0x011FCA50,
    .hud_track_rva = 0x0129F8F0,
    .hud_tool_belt_rva = 0x012B2140,
    .hud_debug_dump_rva = 0x0076D9E0,
    .tool_belt_return_rva = 0x0079B33D,
    .debug_dump_return_rva = 0x0079B3D9,
    .draw_site_map_card_rva = 0,
    .minimap_tex_destroy_rva = 0,
    .site_map_tex_destroy_rva = 0,
    .site_map_dims_rva = 0,
    .site_map_theme_init_rva = 0,
    .site_map_build_rva = 0,
    .sdl_release_gpu_tex_slot_rva = 0,
    .hud_windows = {{
        {0x01256186, "vehicle_hud", kHudVehicle},
        {0x01231C41, "mission_note", kHudMissionNote},
        {0x009DAE50, "minimap", kHudMinimap},
        {0x0128FA37, "stick_card", kHudStickCard},
        {0x011C0DFC, "brief", kHudBrief},
        {0x011FC7CB, "balance", kHudBalance},
        {0x011FCBC8, "truck_card", kHudTruck},
        {0x012A0FB2, "track_card", kHudTrack},
        {0x0079B33D, "tool_belt", kHudToolBelt},
        {0x0076DAB1, "debug_dump", kHudDebugDump},
        {0x0127ED50, "station_board", kHudNone},
        {0x011EE544, "pause_card", kHudNone},
        {0x011F3B46, "pause_menu", kHudNone},
        {0x011E679C, "controls", kHudNone},
        {0x012980C2, "keys", kHudNone},
        {0x0129A992, "time_sheet", kHudNone},
        {0x0126524C, "sell", kHudNone},
        {0x0123EA18, "notice", kHudNone},
        {0x011F7B7B, "respawn", kHudNone},
        {0x011F893E, "recover", kHudNone},
    }},

    .teleport_footprint_rva = 0x00C7BA00,
    .teleport_clearance_rva = 0x00C7CC80,
    .teleport_machine_rva = 0x00E83030,
    .teleport_machine_3d_rva = 0,
    .teleport_free_iat_rva = 0x0272CE90,
    .physics_world_off = 0,
    .set_body_enabled_rva = 0,
    .walker_vtable_rva = 0x01CFDD60,
    .walker_body_id_off = 0xD80,
    .walker_yaw_off = 0,
    .walker_seated_slot_off = 0xF20,
    .reason_map_edge_rva = 0x01BED714,
    .reason_water_rva = 0x01BED731,
    .reason_slope_rva = 0x01BED748,
    .reason_solid_rva = 0x01BED76C,
    .teleport_calls = {{
        {0x00C7E7FA, 0x00C7BA00},
        {0x00C7D62F, 0x00C7CC80},
        {0x00C8DD23, 0x00E83030},
        {0x00C7E827, 0x01ACC560},
        {0x00E830B9, 0x00E81E90},
        {0x00C747AC, 0x00E81E90},
    }},
    .fly_calls = {{{0, 0}, {0, 0}, {0, 0}}},
    .can_enter_machine_rva = 0,
    .enter_machine_rva = 0,
    .exit_to_walker_rva = 0,
    .enter_seat_rva = 0,
    .exit_seat_rva = 0,
    .machine_meta_begin_off = 0,
    .seat_calls = {{{0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}}},
    .cam_reset_off = 0,
    .cam_reset_sim_check_rva = 0,
    .cam_reset_ctrl_check_rva = 0,
};

constexpr FullWorldBuildProfile kFullWorld27184849{
    .drive = {0xA7C, 0x64, 0x74, 0x98, 0xA0, 0},
    .drive_force_off = 0x680,
    .drive_ranges_rva = 0x007B0A70,
    .drive_input_return_rva = 0x007C7A1D,
    .wheel_drive_getters = {0x019FF600, 0x01A05D90, 0x01A07EB0},
    .wheel_drive_call_returns = {0x002A5EB9, 0x002A65F8},
    .traction_drive_getters = {0x01A01FC0, 0x01A02CD0, 0x01A069B0, 0x01A08F20},
    .traction_drive_call_returns = {0x002B7713, 0x002B77D4},
    .top_speed_call_returns = {0x002B78FF, 0x002B7A90, 0x002BA2B1},

    .spawn_machine_rva = 0x00CD1CE0,
    .ship_class_rva = 0x00CC1E40,
    .ship_class_check_call_rva = 0x0101AEA8,
    .place_machine_rva = 0x01031780,
    .place_machine_call_rva = 0x00B1DF6E,
    .assign_owner_rva = 0x01029EF0,
    .assign_owner_call_rva = 0x0103B86A,
    .send_back_rva = 0x01040270,
    .machine_occupied_rva = 0x0101C7A0,
    .placed_remove_call_rva = 0x0103DF44,
    .find_send_back_slot_rva = 0x00CCDF30,
    .machine_companion_rva = 0x00CC8850,
    .remove_machine_rva = 0x01035550,

    .site_name_off = 0x5AB0,
    .weather_snow_off = 0x80C,
    .weather_temp_off = 0x814,
    .weather_rain_off = 0x868,
    .weather_cycle_off = 0x954,
    .weather_precip_off = 0x95C,
    .restricted_off = 0x10648,
    .recording_off = 0x1064A,
    .credits_off = 0x113A8,
    .first_walker_off = 0x14E10,
    .machines_begin_off = 0x14EE0,
    .machines_end_off = 0x14EE8,
    .host_off = 0x152E9,
    .active_machine_idx_off = 0x152EC,
    .player_mode_off = 0x152F0,
    .local_player_index_off = 0x153B4,
    .owners_off = 0x153B8,
    .disconnected_off = 0x15A10,
    .network_off = 0x15A88,
    .replay_off = 0x15A8A,
    .sim_tick_off = 0x16A58,
    .sim_look_off = 0x25A28,
    .cam_mode_off = 0x345C0,
    .cam_eye_off = 0x34A80,
    .cam_yaw_off = 0x34AA0,
    .cam_pitch_off = 0x34AA4,
    .cam_fov_off = 0x34AA8,
    .cam_roll_off = 0x34AAC,
    .cam_z_near_off = 0x34AB0,
    .hide_native_hud_rva = 0x01B6AFF0,

    .look_sync_rva = 0x00A162E0,
    .look_gameplay_return_rva = 0x007C979A,

    .imgui_begin_rva = 0x01803750,
    .hud_mission_rva = 0x012A2A70,
    .hud_stick_card_rva = 0x01301950,
    .hud_brief_rva = 0x0122ACC0,
    .hud_balance_rva = 0x0126A710,
    .hud_truck_rva = 0x0126AA50,
    .hud_track_rva = 0x01312E00,
    .hud_tool_belt_rva = 0x01323BB0,
    .hud_debug_dump_rva = 0x007A3FD0,
    .tool_belt_return_rva = 0x007C9C61,
    .debug_dump_return_rva = 0x007C9BD0,
    .draw_site_map_card_rva = 0x01296040,
    .minimap_tex_destroy_rva = 0x00A16290,
    .site_map_tex_destroy_rva = 0x00A28580,
    .site_map_dims_rva = 0x01260090,
    .site_map_theme_init_rva = 0x01306890,
    .site_map_build_rva = 0x00A28300,
    .sdl_release_gpu_tex_slot_rva = 0x01B5E6C0,
    .hud_windows = {{
        {0x012C758B, "vehicle_hud", kHudVehicle},
        {0x012A2BE1, "mission_note", kHudMissionNote},
        {0x00A169C0, "minimap", kHudMinimap},
        {0x01302477, "stick_card", kHudStickCard},
        {0x0122AE7C, "brief", kHudBrief},
        {0x0126A7CB, "balance", kHudBalance},
        {0x0126ABC8, "truck_card", kHudTruck},
        {0x013144C2, "track_card", kHudTrack},
        {0x007C9C61, "tool_belt", kHudToolBelt},
        {0x007A40AE, "debug_dump", kHudDebugDump},
        {0x012F1932, "station_board", kHudNone},
        {0x01259233, "pause_card", kHudNone},
        {0x01260346, "pause_menu", kHudNone},
        {0x01250EDC, "controls", kHudNone},
        {0x0130AB02, "keys", kHudNone},
        {0x0130D3D2, "time_sheet", kHudNone},
        {0x012D6B8C, "sell", kHudNone},
        {0x012AFD58, "notice", kHudNone},
        {0x0126249B, "respawn", kHudNone},
        {0x0126325E, "recover", kHudNone},
    }},

    .teleport_footprint_rva = 0x00CC5B40,
    .teleport_clearance_rva = 0x00CC6DC0,
    .teleport_machine_rva = 0x00ED9010,
    .teleport_machine_3d_rva = 0x00ED7E50,
    .teleport_free_iat_rva = 0x027B7EE0,
    .physics_world_off = 0x48C0,
    .set_body_enabled_rva = 0x002FFFA0,
    .walker_vtable_rva = 0x01D7F260,
    .walker_body_id_off = 0xDA0,
    .walker_yaw_off = 0xED0,
    .walker_seated_slot_off = 0xF40,
    .reason_map_edge_rva = 0x01C6D4E4,
    .reason_water_rva = 0x01C6D501,
    .reason_slope_rva = 0x01C6D518,
    .reason_solid_rva = 0x01C6D53C,
    .teleport_calls = {{
        {0x00CC893A, 0x00CC5B40},
        {0x00CC776F, 0x00CC6DC0},
        {0x00CD89A3, 0x00ED9010},
        {0x00CC8967, 0x01B43BE0},
        {0x00ED81E7, 0x00ED44C0},
        {0x01035F96, 0x00ED44C0},
    }},
    .fly_calls = {{
        {0x00ED9099, 0x00ED7E50},
        {0x00CBDB73, 0x002FFFA0},
        {0x00CBE28C, 0x002FFFA0},
    }},
    .can_enter_machine_rva = 0x00CDBFE0,
    .enter_machine_rva = 0x00D20140,
    .exit_to_walker_rva = 0x00D20880,
    .enter_seat_rva = 0x00D21980,
    .exit_seat_rva = 0x00CBD8F0,
    .machine_meta_begin_off = 0x14EF8,
    .seat_calls = {{
        {0x0079F997, 0x00CDBFE0},
        {0x011F4B17, 0x00D20140},
        {0x00D21D9B, 0x00D20880},
        {0x00EE4EF9, 0x00D21980},
        {0x00EE5798, 0x00CBD8F0},
    }},
    .cam_reset_off = 0x345E5,
    .cam_reset_sim_check_rva = 0x007C8830,
    .cam_reset_ctrl_check_rva = 0x007A1207,
};

const FullWorldBuildProfile* g_full_profile = nullptr;

const FullWorldBuildProfile& active_full_profile() {
    return g_full_profile ? *g_full_profile : kFullWorld27140130;
}

const FullWorldBuildProfile* resolve_full_world_profile(std::string_view hash) {
    if (is_full_game_27140130(hash)) return &kFullWorld27140130;
    if (is_full_game_27184849(hash)) return &kFullWorld27184849;
    return nullptr;
}

struct NativeDriveRanges {
    const void* values;
    float top_speed;
    int32_t default_range;
    int32_t selected_range;
};
static_assert(offsetof(NativeDriveRanges, selected_range) == 0x10);

struct DriveRangeSample {
    const void* sim = nullptr;
    const void* machine = nullptr;
    int32_t range = 0;
};

struct DriveRangeOverride {
    const void* sim = nullptr;
    const void* machine = nullptr;
    std::wstring owner;
    int32_t range = 0;
};

using FullDriveRangesFn = NativeDriveRanges*(__fastcall*)(NativeDriveRanges*, const void* const*);

using DriveConfigReadFn = const void*(__fastcall*)(const void*);
constexpr size_t kFullWheelDriveConfigBytes = 0x158;
constexpr size_t kFullTopSpeedDriveConfigBytes = 0x168;
constexpr size_t kDriveGearCapacity = 32;
constexpr uint32_t kDriveTorqueOff = 0x60;
constexpr uint32_t kDriveMaxRpmOff = 0x64;
constexpr uint32_t kDriveIdleRpmOff = 0x68;
constexpr uint32_t kDriveRimpullOff = 0x6C;
constexpr uint32_t kDrivePowerOff = 0x70;
constexpr uint32_t kDriveTopSpeedOff = 0x74;
constexpr uint32_t kForwardGearVectorOff = 0x120;
constexpr uint32_t kReverseGearVectorOff = 0x138;

struct VehicleDriveSettings {
    float engine_torque = 0.0f;
    float engine_max_rpm = 0.0f;
    float gear_ratio_scale = 0.0f;
    float rimpull = 0.0f;
    float engine_power = 0.0f;
    float top_speed = 0.0f;
};

struct VehicleDriveSample {
    const void* machine = nullptr;
    VehicleDriveSettings stock{};
    VehicleDriveSettings effective{};
    float idle_rpm = 0.0f;
    bool has_gears = false;
    bool traction = false;
};

struct VehicleTopSpeedSample {
    const void* machine = nullptr;
    float stock_top_speed = 0.0f;
    float effective_top_speed = 0.0f;
};

struct VehicleDriveStep {
    const void* machine = nullptr;
    VehicleDriveSettings requested{};
    VehicleDriveSample sampled{};
    VehicleTopSpeedSample top_speed_sampled{};
    alignas(32) std::array<uint8_t, kFullWheelDriveConfigBytes> config{};
    alignas(32) std::array<uint8_t, kFullTopSpeedDriveConfigBytes> top_speed_config{};
    std::array<float, kDriveGearCapacity> forward{};
    std::array<float, kDriveGearCapacity> reverse{};
};

struct NativeStringView {
    const char* data;
    size_t size;
};

using FullSpawnMachineFn = int32_t(__fastcall*)(void*, const NativeStringView*, GameByteString*, uint8_t);
struct NativeCatalogKey {
    size_t size;
    const char* data;
};
using FullShipClassFn = bool(__fastcall*)(const NativeCatalogKey*);
using FullPlaceMachineFn = int32_t(__fastcall*)(void*, const NativeStringView*, float, float, float);
using FullAssignMachineOwnerFn = void(__fastcall*)(void*, size_t, int32_t);
using FullSendMachineBackFn = int32_t(__fastcall*)(void*, const NativeStringView*, void*);
using FullMachineOccupiedFn = bool(__fastcall*)(const void*, size_t);
using FullFindSendBackSlotFn = int32_t(__fastcall*)(void*, int32_t, const NativeStringView*);
using FullMachineCompanionFn = int32_t(__fastcall*)(void*, size_t);
using FullRemoveMachineFn = void(__fastcall*)(void*, size_t);
constexpr size_t kMaxTrackedMachines = 256;
constexpr size_t kMaxVehicleCommands = 64;
constexpr std::array kSpawnClasses{
    "excavator", "large_loader", "medium_loader", "dozer", "compactor", "hauler",
    "truck", "hooklift", "tractor", "bandvagn", "dirtbike", "snowmobile",
    "feeder", "screener", "wheeled_crusher", "pipe",
};

bool memory_readable(const void* address, size_t size);

struct NativeDeliveryError {
    GameByteString value{};

    NativeDeliveryError() { value.data = value.storage.inline_data; }
    NativeDeliveryError(const NativeDeliveryError&) = delete;
    NativeDeliveryError& operator=(const NativeDeliveryError&) = delete;
    ~NativeDeliveryError() {
        if (value.data && value.data != value.storage.inline_data) g_resolved_game_free(value.data);
    }

    const char* reason() const {
        if (!value.data || value.size == 0 || value.size > 256 || !memory_readable(value.data, value.size)) {
            return "delivery_rejected";
        }
        const std::string_view message(value.data, value.size);
        if (message == "yours is on the site already" || message == "every one is on the site already") {
            return "delivery_already_present";
        }
        if (message == "step out of the seat first") return "leave_seat_first";
        if (message == "the delivery area is full") return "delivery_area_full";
        if (message == "this site has its 20 spawned machines: send one back first") return "machine_roster_full";
        if (message == "this machine cannot be spawned") return "class_not_registered";
        if (message.starts_with("there is no flat, dry, clear ground") ||
            message == "no clear ground near you for the dirt bike") return "delivery_site_unavailable";
        return "delivery_rejected";
    }
};

struct VehicleCommand {
    uint32_t request_id = 0;
    uint32_t vehicle_id = 0;
    std::wstring owner;
    std::string class_name;
    VehicleSpawnPlacement placement;
    const char* status = nullptr;
    const char* error = nullptr;
};

struct SpawnedMachine {
    const void* machine = nullptr;
    const void* companion = nullptr;
    size_t slot = 0;
    std::wstring owner;
    std::string class_name;
    bool positioned = false;
};

struct SimLayoutOffsets {
    bool verified_build = false;
    bool full_build = false;
    bool world_ready = false;
    bool camera_ready = false;
    bool cam_mode_ready = false;
    bool map_bounds_ready = false;
    bool vehicle_ready = false;
    bool features_ready = false;
    bool weather_ready = false;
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
    uint32_t machine_pos_slot = 0x88;
    uint32_t machine_forward_slot = 0xA0;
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
    {"balance",      static_cast<uint8_t>(UiAnchor::TopRight),    -16.0f,  16.0f, 220.0f},
    {"truck_card",   static_cast<uint8_t>(UiAnchor::BottomLeft),   16.0f, -16.0f, 280.0f},
    {"track_card",   static_cast<uint8_t>(UiAnchor::BottomCenter),  0.0f, -16.0f, 260.0f},
    {"tool_belt",    static_cast<uint8_t>(UiAnchor::BottomCenter),  0.0f, -16.0f, 360.0f},
    {"debug_dump",   static_cast<uint8_t>(UiAnchor::TopLeft),      16.0f,  16.0f, 220.0f},
};
static_assert(kFullWorld27140130.hud_windows.size() <= 32 && kHudSlotCount <= 32);

using HudMinimapFn = void(__fastcall*)(void*, const void*, uint64_t, int);
using FullHudMinimapFn = float(__fastcall*)(void*, const void*, uint64_t, int);
using HudSiteMapFn = uint8_t(__fastcall*)(void*, void*, void*);
using HudMissionFn = uint64_t(__fastcall*)(void*, uint8_t, void*, void*, uint64_t, uint64_t,
                                           uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
using HudSeatFn = uint64_t(__fastcall*)(void*, void*, uint8_t, uint8_t, uint64_t);
using HudStickCardFn = void(__fastcall*)(void*, uint8_t, float);
using HudBriefFn = uint64_t(__fastcall*)(const char*, uint8_t);
using FullBriefFn = void(__fastcall*)(const char*, uint8_t);
using FullMissionFn = float(__fastcall*)(void*, uint8_t, void*, void*, void*, float, void*, void*, void*);
using FullBalanceFn = void(__fastcall*)(double, float);
using FullTruckCardFn = float(__fastcall*)(const void*, const void*, float);
using FullToolBeltFn = void(__fastcall*)(int32_t);
using FullDebugDumpFn = bool(__fastcall*)(uint8_t, int32_t, double, const void*, uint8_t);

using ImGuiBeginHookFn = bool(*)(const char*, bool*, int);
using ImGuiSetNextWindowPosHookFn = void(*)(const ImVec2Raw*, int, const ImVec2Raw*);
using ImGuiEndHookFn = void(*)();
using ImGuiImageHookFn = void(__fastcall*)(const void*, const ImVec2Raw*, const ImVec2Raw*, const ImVec2Raw*);
using ImGuiAddImageHookFn = void(__fastcall*)(void*, const void*, const ImVec2Raw*, const ImVec2Raw*,
                                              const ImVec2Raw*, const ImVec2Raw*, uint32_t);
using FullHudSiteMapFn = uint32_t(__fastcall*)(void*, void*, void*, uint64_t, uint64_t, void*);
using TexDestroyFn = void(__fastcall*)(void*);
using SdlReleaseGpuTexFn = void(__fastcall*)(void*, void*);
using FullSiteMapDimsFn = uint64_t(__fastcall*)(void*);
using FullSiteMapThemeInitFn = void(__fastcall*)(void*, int);
using FullSiteMapBuildFn = void(__fastcall*)(void*, void*, void*, void*, const void*, int, int, float);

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
    bool weather_override = false;
    bool has_saved_original = false;
    bool saved_original = false;
    bool pending_restore = false;
    std::vector<std::pair<std::wstring, bool>> overrides;
};

using MachinePosFn = void(__fastcall*)(double*, const void*);
using MachineFwdFn = void(__fastcall*)(float*, const void*);
using MachineDriveCfgFn = const void*(__fastcall*)(const void*);
using LookSyncFn = void(__fastcall*)(void*, void*, void*);

struct WeatherControlState {
    const void* sim = nullptr;
    std::optional<float> native_temp;
    std::optional<float> native_rain;
    std::optional<float> native_snow;
    bool has_saved_original = false;
    float orig_temp_c = 15.0f;
    float orig_rain_mm_h = 0.0f;
    float orig_snow_m_h = 0.0f;
    bool orig_cycle = true;
    bool orig_precip = false;
    std::vector<std::pair<std::wstring, WorldWeatherOverride>> overrides;
};

struct EnvControlState {
    const void* look = nullptr;
    bool has_saved_original = false;
    WorldEnvSnapshot orig{};
    bool pending_restore = false;
    std::vector<std::pair<std::wstring, WorldEnvOverride>> overrides;
};

// Verified Look* field offsets (0x0065AB50 / 0x00573CF0 / 0x00597200 / 0x00637140)
constexpr uint32_t kLookSunHourOff = 0x0000;
constexpr uint32_t kLookSunAzimuthOff = 0x0004;
constexpr uint32_t kLookSunLatitudeOff = 0x0008;
constexpr uint32_t kLookDayMinutesOff = 0x000C;
constexpr uint32_t kLookCloudCoverageOff = 0x0068;
constexpr uint32_t kLookCloudHeightOff = 0x006C;
constexpr uint32_t kLookCloudShadowOff = 0x0098;
constexpr uint32_t kLookNightStarsOff = 0x0624;
constexpr uint32_t kLookNightCycleOff = 0x0634;
constexpr uint32_t kFullLookNightStarsOff = 0x0714;
constexpr uint32_t kFullLookNightCycleOff = 0x0724;

SimLayoutOffsets g_layout{};
std::mutex g_world_mutex;
WorldTimeSnapshot g_world_time{};
WorldWeatherSnapshot g_world_weather{};
WeatherControlState g_weather_ctrl{};
WorldEnvSnapshot g_world_env{};
EnvControlState g_env_ctrl{};
CameraSnapshot g_camera{};
MapBoundsSnapshot g_map_bounds{};
MapCurrentSnapshot g_map_current{};
const void* g_active_sim_ptr = nullptr;
constexpr double kMaxCredits = 1'000'000'000.0;
bool g_local_gameplay = false;
GameSessionSnapshot g_game_session{};
VehiclePaintBackend g_vehicle_paint_backend{};
bool g_balance_valid = false;
double g_balance = 0.0;
bool g_economy_stats_valid = false;
EconomyStatsSnapshot g_economy_stats{};
const void* g_vehicle_sim_ptr = nullptr;
std::unordered_map<std::string, KnownSiteResource> g_known_sites;
std::string g_last_opened_site_id;
std::vector<VehicleSnapshot> g_vehicles;
std::unordered_map<const void*, uint32_t> g_vehicle_ptr_to_id;
std::unordered_map<const void*, PrevVehiclePos> g_prev_vehicle_pos;
uint32_t g_next_vehicle_id = 1;
FullDriveRangesFn g_original_full_drive_ranges = nullptr;
std::atomic<bool> g_vehicle_tuning_active{false};
DriveRangeSample g_drive_range_sample;
DriveRangeOverride g_drive_range_override;
std::atomic<bool> g_vehicle_physics_active{false};
std::array<DriveConfigReadFn, 3> g_original_wheel_drive_getters{};
std::atomic<bool> g_vehicle_traction_active{false};
std::array<DriveConfigReadFn, 4> g_original_traction_drive_getters{};
std::atomic<bool> g_vehicle_top_speed_active{false};
thread_local VehicleDriveStep tl_vehicle_drive;
VehicleDriveSample g_vehicle_drive_sample{};
VehicleTopSpeedSample g_vehicle_top_speed_sample{};
VehicleDriveSettings g_vehicle_drive_settings{};
const void* g_vehicle_drive_owner_machine = nullptr;
std::wstring g_vehicle_drive_owner;
std::atomic<bool> g_vehicle_lifecycle_active{false};
std::atomic<bool> g_vehicle_placement_active{false};
std::atomic<bool> g_vehicle_catalog_active{false};
std::array<bool, kSpawnClasses.size()> g_ship_classes{};
std::atomic<bool> g_ship_classes_ready{false};
FullRemoveMachineFn g_original_full_remove_machine = nullptr;
std::deque<VehicleCommand> g_vehicle_commands;
std::unordered_map<uint32_t, SpawnedMachine> g_spawned_machines;
uint32_t g_next_vehicle_request = 1;
GameFeatureState g_features[kGameFeatureCount]{};
LookSyncFn g_orig_look_sync = nullptr;
thread_local const void* tl_live_sim_ptr = nullptr;
thread_local bool tl_player_teleport_attempted = false;
std::atomic<bool> g_player_teleport_active{false};
std::atomic<bool> g_player_fly_active{false};
std::atomic<bool> g_vehicle_seat_active{false};
std::atomic<bool> g_cam_reset_active{false};

using FullCanEnterMachineFn = bool(__fastcall*)(const void* sim, size_t slot);
using FullEnterMachineFn = void(__fastcall*)(void* sim, size_t slot);
using FullExitToWalkerFn = void(__fastcall*)(void* sim);
using FullEnterSeatFn = void(__fastcall*)(void* sim, size_t slot, int32_t seat_index);
using FullExitSeatFn = void(__fastcall*)(void* sim, uint8_t force_snap);
using MachineSeatCountFn = int32_t(__fastcall*)(const void* machine);

struct PendingSeatCommand {
    enum class Kind { None, Enter, Exit };
    Kind kind = Kind::None;
    uint32_t vehicle_id = 0;
    int32_t seat_index = 0;
    bool instant_camera = true;
};
PendingSeatCommand g_pending_seat_cmd{};

struct PlayerFlyState {
    bool active = false;
    bool noclip = true;
    float speed = 18.0f;
    bool initialized = false;
    bool body_disabled = false;
    bool pending_disable = false;
    double pos_x = 0.0;
    double pos_y = 0.0;
    double pos_z = 0.0;
    const void* sim_ptr = nullptr;
    size_t walker_slot = 0;
    uint32_t body_id = UINT32_MAX;
};
PlayerFlyState g_player_fly{};

using FullTeleportMachine3dFn = void(__fastcall*)(void*, size_t, const double*, float, const void*);
using FullSetBodyEnabledFn = void(__fastcall*)(void*, uint32_t, bool);

struct NativeTeleportFootprint {
    std::array<float, 5> geometry{};
    uint32_t* body_begin = nullptr;
    uint32_t* body_end = nullptr;
    uint32_t* body_capacity = nullptr;
};
static_assert(sizeof(NativeTeleportFootprint) == 0x30);
static_assert(offsetof(NativeTeleportFootprint, body_begin) == 0x18);

using FullTeleportFootprintFn = bool(__fastcall*)(void*, size_t, bool, NativeTeleportFootprint*);
using FullTeleportClearanceFn = bool(__fastcall*)(void*, const NativeTeleportFootprint*,
                                                   float, float, float, bool, const char**);
using FullTeleportMachineFn = void(__fastcall*)(void*, size_t, float, float, float, const void*);

struct TeleportFootprintGuard {
    NativeTeleportFootprint footprint{};

    ~TeleportFootprintGuard() {
        if (footprint.body_begin) g_resolved_game_free(footprint.body_begin);
    }
};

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
FullHudMinimapFn g_orig_full_minimap = nullptr;
HudSiteMapFn g_orig_site_map = nullptr;
HudMissionFn g_orig_mission = nullptr;
HudSeatFn g_orig_seat = nullptr;
HudStickCardFn g_orig_stick_card = nullptr;
HudBriefFn g_orig_brief = nullptr;
FullBriefFn g_orig_full_brief = nullptr;
FullMissionFn g_orig_full_mission = nullptr;
FullBalanceFn g_orig_full_balance = nullptr;
FullTruckCardFn g_orig_full_truck = nullptr;
HudStickCardFn g_orig_full_track = nullptr;
FullToolBeltFn g_orig_full_tool_belt = nullptr;
FullDebugDumpFn g_orig_full_debug_dump = nullptr;
ImGuiBeginHookFn g_orig_hud_begin = nullptr;
std::atomic<bool> g_native_windows_active{false};
std::atomic<uint32_t> g_native_windows_current{0};
std::atomic<uint32_t> g_native_windows_previous{0};
bool g_hud_slot_hooked[kHudSlotCount] = {};

ImGuiSetNextWindowPosHookFn g_orig_set_next_pos = nullptr;
ImGuiEndHookFn g_orig_imgui_end = nullptr;
ImGuiImageHookFn g_orig_imgui_image = nullptr;
ImGuiAddImageHookFn g_orig_imgui_add_image = nullptr;
FullHudSiteMapFn g_orig_full_site_map = nullptr;
TexDestroyFn g_orig_minimap_tex_destroy = nullptr;
TexDestroyFn g_orig_site_map_tex_destroy = nullptr;
SdlReleaseGpuTexFn g_orig_sdl_release_gpu_tex = nullptr;
const void* g_site_map_autobuild_sim = nullptr;
MapTexturesSnapshot g_map_textures{};
std::atomic<unsigned long long> g_hud_frame_seq{0};

void clear_captured_map_textures_locked() {
    g_map_textures = MapTexturesSnapshot{};
    g_site_map_autobuild_sim = nullptr;
}

// Thread-local active native HUD context while executing inside one of the 6 HUD detours.
thread_local int tl_active_hud_slot = kHudNone;
thread_local int tl_hud_window_depth = 0;
thread_local bool tl_hud_window_drawn = false;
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

const void* full_machine_at(const void* sim, size_t slot) {
    const auto* bytes = static_cast<const uint8_t*>(sim);
    uintptr_t begin = 0;
    uintptr_t end = 0;
    const void* machine = nullptr;
    if (try_read_sim_field(bytes, g_layout.machines_begin_off, begin) &&
        try_read_sim_field(bytes, g_layout.machines_end_off, end) &&
        begin && end >= begin && (end - begin) % sizeof(void*) == 0 &&
        slot < (end - begin) / sizeof(void*)) {
        try_read_sim_field(reinterpret_cast<const uint8_t*>(begin), static_cast<uint32_t>(slot * sizeof(void*)), machine);
    }
    return machine;
}

void clear_vehicle_drive_locked() {
    g_vehicle_drive_settings = {};
    g_vehicle_drive_owner_machine = nullptr;
    g_vehicle_drive_owner.clear();
    if (g_vehicle_top_speed_sample.machine && g_vehicle_top_speed_sample.stock_top_speed > 0.0f) {
        g_vehicle_top_speed_sample.effective_top_speed = g_vehicle_top_speed_sample.stock_top_speed;
    }
}

struct NativeGearVector {
    const float* begin;
    const float* end;
    const float* capacity;
};

bool read_gear_count(const uint8_t* config, uint32_t offset, NativeGearVector& gears, size_t& count) {
    std::memcpy(&gears, config + offset, sizeof(gears));
    const auto begin = reinterpret_cast<uintptr_t>(gears.begin);
    const auto end = reinterpret_cast<uintptr_t>(gears.end);
    if (end < begin || (end - begin) % sizeof(float) != 0) return false;
    count = (end - begin) / sizeof(float);
    return count == 0 || (count <= kDriveGearCapacity && memory_readable(gears.begin, count * sizeof(float)));
}

void copy_scaled_gears(uint8_t* config, uint32_t offset, const NativeGearVector& original,
                       size_t count, float factor, std::array<float, kDriveGearCapacity>& copy) {
    if (!count) return;
    for (size_t i = 0; i < count; ++i) copy[i] = original.begin[i] * factor;
    const NativeGearVector shadow{copy.data(), copy.data() + count, copy.data() + count};
    std::memcpy(config + offset, &shadow, sizeof(shadow));
}

const void* apply_top_speed_shadow(const void* machine, const uint8_t* stock, VehicleDriveStep& step) {
    if (!memory_readable(stock, kFullTopSpeedDriveConfigBytes)) return stock;
    float stock_top_speed = 0.0f;
    std::memcpy(&stock_top_speed, stock + kDriveTopSpeedOff, sizeof(float));
    if (!std::isfinite(stock_top_speed) || stock_top_speed <= 0.0f || stock_top_speed >= 500.0f) {
        return stock;
    }

    float effective = stock_top_speed;
    const float want = step.requested.top_speed;
    if (std::isfinite(want) && want >= 0.5f * stock_top_speed && want <= 1.5f * stock_top_speed) {
        effective = want;
    }
    step.top_speed_sampled = {machine, stock_top_speed, effective};
    if (effective == stock_top_speed) return stock;

    // Verified speed-cap readers (effective_max_rpm, overspeed governor, RPM updater) treat
    // DriveConfig as read-only input. Keep the shadow isolated per simulation step.
    auto* config = step.top_speed_config.data();
    std::memcpy(config, stock, step.top_speed_config.size());
    std::memcpy(config + kDriveTopSpeedOff, &effective, sizeof(float));
    return config;
}

template<size_t Getter>
const void* __fastcall full_wheel_drive_getter(const void* machine) {
    const auto* stock = static_cast<const uint8_t*>(g_original_wheel_drive_getters[Getter](machine));
    auto& step = tl_vehicle_drive;
    const auto caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - g_layout.module_base;
    if (!step.machine || step.machine != machine) return stock;
    if (g_vehicle_top_speed_active.load(std::memory_order_relaxed)) {
        const auto& ts_returns = active_full_profile().top_speed_call_returns;
        if (std::find(ts_returns.begin(), ts_returns.end(), caller) != ts_returns.end()) {
            return apply_top_speed_shadow(machine, stock, step);
        }
    }
    const auto& returns = active_full_profile().wheel_drive_call_returns;
    if (std::find(returns.begin(), returns.end(), caller) == returns.end() ||
        !memory_readable(stock, kFullWheelDriveConfigBytes)) {
        return stock;
    }

    VehicleDriveSample sample{};
    sample.machine = machine;
    std::memcpy(&sample.stock.engine_torque, stock + kDriveTorqueOff, sizeof(float));
    std::memcpy(&sample.stock.engine_max_rpm, stock + kDriveMaxRpmOff, sizeof(float));
    std::memcpy(&sample.idle_rpm, stock + kDriveIdleRpmOff, sizeof(float));
    if (!std::isfinite(sample.stock.engine_torque) || sample.stock.engine_torque <= 0.0f ||
        !std::isfinite(sample.idle_rpm) || sample.idle_rpm < 0.0f ||
        !std::isfinite(sample.stock.engine_max_rpm) || sample.stock.engine_max_rpm <= sample.idle_rpm) {
        return stock;
    }
    NativeGearVector forward{}, reverse{};
    size_t forward_count = 0, reverse_count = 0;
    sample.has_gears = read_gear_count(stock, kForwardGearVectorOff, forward, forward_count) &&
        read_gear_count(stock, kReverseGearVectorOff, reverse, reverse_count) && (forward_count || reverse_count);
    sample.stock.gear_ratio_scale = 1.0f;
    sample.effective = sample.stock;
    step.sampled = sample;

    const auto& want = step.requested;
    if (!want.engine_torque && !want.engine_max_rpm && !want.gear_ratio_scale) return stock;
    if (want.engine_torque >= 0.5f * sample.stock.engine_torque &&
        want.engine_torque <= 1.5f * sample.stock.engine_torque) {
        sample.effective.engine_torque = want.engine_torque;
    }
    if (want.engine_max_rpm > sample.idle_rpm && want.engine_max_rpm >= 0.75f * sample.stock.engine_max_rpm &&
        want.engine_max_rpm <= 1.25f * sample.stock.engine_max_rpm) {
        sample.effective.engine_max_rpm = want.engine_max_rpm;
    }
    if (sample.has_gears && want.gear_ratio_scale >= 0.75f && want.gear_ratio_scale <= 1.25f) {
        sample.effective.gear_ratio_scale = want.gear_ratio_scale;
    }

    // Both verified call sites treat DriveConfig as a read-only input. The
    // original class config and vectors can be shared by multiple machines.
    auto* config = step.config.data();
    std::memcpy(config, stock, step.config.size());
    std::memcpy(config + kDriveTorqueOff, &sample.effective.engine_torque, sizeof(float));
    std::memcpy(config + kDriveMaxRpmOff, &sample.effective.engine_max_rpm, sizeof(float));
    if (sample.effective.gear_ratio_scale != 1.0f) {
        copy_scaled_gears(config, kForwardGearVectorOff, forward, forward_count,
                          sample.effective.gear_ratio_scale, step.forward);
        copy_scaled_gears(config, kReverseGearVectorOff, reverse, reverse_count,
                          sample.effective.gear_ratio_scale, step.reverse);
    }
    step.sampled = sample;
    return config;
}

template<size_t Getter>
const void* __fastcall full_traction_drive_getter(const void* machine) {
    const auto* stock = static_cast<const uint8_t*>(g_original_traction_drive_getters[Getter](machine));
    auto& step = tl_vehicle_drive;
    const auto caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - g_layout.module_base;
    constexpr size_t config_bytes = kDrivePowerOff + sizeof(float);
    if (!step.machine || step.machine != machine) return stock;
    if (g_vehicle_top_speed_active.load(std::memory_order_relaxed)) {
        const auto& ts_returns = active_full_profile().top_speed_call_returns;
        if (std::find(ts_returns.begin(), ts_returns.end(), caller) != ts_returns.end()) {
            return apply_top_speed_shadow(machine, stock, step);
        }
    }
    const auto& returns = active_full_profile().traction_drive_call_returns;
    if (std::find(returns.begin(), returns.end(), caller) == returns.end()) {
        return stock;
    }
    // Invalidate a retained sample if the force limiter sees an unreadable or
    // invalid config. Only skipped force steps may keep the previous sample.
    step.sampled = {};
    if (!memory_readable(stock, config_bytes)) return stock;

    VehicleDriveSample sample{};
    sample.machine = machine;
    sample.traction = true;
    std::memcpy(&sample.stock.rimpull, stock + kDriveRimpullOff, sizeof(float));
    std::memcpy(&sample.stock.engine_power, stock + kDrivePowerOff, sizeof(float));
    if (!std::isfinite(sample.stock.rimpull) || sample.stock.rimpull <= 0.0f ||
        !std::isfinite(sample.stock.engine_power) || sample.stock.engine_power <= 0.0f) {
        return stock;
    }

    sample.effective = sample.stock;
    const auto& want = step.requested;
    if (want.rimpull >= 0.75f * sample.stock.rimpull && want.rimpull <= 1.25f * sample.stock.rimpull) {
        sample.effective.rimpull = want.rimpull;
    }
    if (want.engine_power >= 0.75f * sample.stock.engine_power &&
        want.engine_power <= 1.25f * sample.stock.engine_power) {
        sample.effective.engine_power = want.engine_power;
    }
    step.sampled = sample;

    if (sample.effective.rimpull == sample.stock.rimpull &&
        sample.effective.engine_power == sample.stock.engine_power) {
        return stock;
    }
    // Both force limiters only read the rimpull and power scalars from this input.
    // Restrict the shadow to their callsites so the shared class config stays untouched.
    auto* config = step.config.data();
    std::memcpy(config, stock, config_bytes);
    std::memcpy(config + kDriveRimpullOff, &sample.effective.rimpull, sizeof(float));
    std::memcpy(config + kDrivePowerOff, &sample.effective.engine_power, sizeof(float));
    return config;
}

void __fastcall full_remove_machine_detour(void* sim, size_t slot) {
    const void* machine = full_machine_at(sim, slot);
    g_original_full_remove_machine(sim, slot);
    if (!machine || full_machine_at(sim, slot) == machine) return;

    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (g_vehicle_sim_ptr != sim) return;
    const auto id = g_vehicle_ptr_to_id.find(machine);
    if (id == g_vehicle_ptr_to_id.end()) return;
    g_spawned_machines.erase(id->second);
    g_prev_vehicle_pos.erase(machine);
    std::erase_if(g_vehicles, [removed_id = id->second](const VehicleSnapshot& v) { return v.id == removed_id; });
    g_vehicle_ptr_to_id.erase(id);
    if (g_drive_range_sample.machine == machine) g_drive_range_sample = {};
    if (g_drive_range_override.machine == machine) g_drive_range_override = {};
    if (g_vehicle_drive_owner_machine == machine) clear_vehicle_drive_locked();
    if (g_vehicle_drive_sample.machine == machine) g_vehicle_drive_sample = {};
    if (g_vehicle_top_speed_sample.machine == machine) g_vehicle_top_speed_sample = {};
}

NativeDriveRanges* __fastcall full_drive_ranges_detour(NativeDriveRanges* out, const void* const* context) {
    auto* result = g_original_full_drive_ranges(out, context);
    if (__builtin_return_address(0) !=
        reinterpret_cast<const void*>(g_layout.module_base + active_full_profile().drive_input_return_rva)) {
        return result;
    }

    // This caller turns the range into the local drive input. The output lives on
    // its stack, so overriding it does not write the game's saved range selection.
    std::lock_guard<std::mutex> guard(g_world_mutex);
    g_drive_range_sample = {};
    if (!result || result != out || !result->values || !context || !*context) return result;

    const auto* sim = static_cast<const uint8_t*>(*context);
    int32_t mode = 0;
    int32_t slot = -1;
    uintptr_t begin = 0;
    uintptr_t end = 0;
    if (!try_read_sim_field(sim, g_layout.player_mode_off, mode) || mode != 2 ||
        !try_read_sim_field(sim, g_layout.active_machine_idx_off, slot) || slot < 0 || slot >= 256 ||
        !try_read_sim_field(sim, g_layout.machines_begin_off, begin) ||
        !try_read_sim_field(sim, g_layout.machines_end_off, end) ||
        begin == 0 || end < begin || (end - begin) % sizeof(void*) != 0 ||
        static_cast<size_t>(slot) >= (end - begin) / sizeof(void*)) {
        return result;
    }

    const void* machine = nullptr;
    if (!try_read_sim_field(reinterpret_cast<const uint8_t*>(begin), slot * sizeof(void*), machine) || !machine ||
        !try_read_sim_field(static_cast<const uint8_t*>(result->values), 0, begin) ||
        !try_read_sim_field(static_cast<const uint8_t*>(result->values), sizeof(void*), end) ||
        begin == 0 || end < begin || (end - begin) % sizeof(float) != 0) {
        return result;
    }
    const size_t count = (end - begin) / sizeof(float);
    if (count == 0 || count > 32 || result->selected_range < 0 ||
        static_cast<size_t>(result->selected_range) >= count) {
        return result;
    }

    const auto& requested = g_drive_range_override;
    if (count >= 2 && requested.sim == sim && requested.machine == machine &&
        requested.range > 0 && static_cast<size_t>(requested.range) <= count) {
        result->selected_range = requested.range - 1;
    }
    g_drive_range_sample = {sim, machine, result->selected_range + 1};
    return result;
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

bool game_feature_supported_locked(int idx) {
    return g_test_override_active || (g_layout.features_ready &&
        (g_layout.verified_build || idx == kFeatHideNativeHud ||
         (g_layout.weather_ready && (idx == kFeatWeatherCycle || idx == kFeatWeatherPrecip))));
}

void forget_sim_game_feature_baselines_locked() {
    for (int i = 0; i < kGameFeatureCount; ++i) {
        if (kGameFeatureMeta[i].is_global) continue;
        auto& feature = g_features[i];
        feature.observed = false;
        feature.has_saved_original = false;
        feature.pending_restore = false;
        feature.weather_override = false;
    }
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
        if (!(g_layout.verified_build || g_layout.full_build) ||
            !is_module_ptr(g_layout.module_base + g_layout.hide_native_hud_rva)) {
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
        if (!(g_layout.verified_build || g_layout.full_build) ||
            !is_module_ptr(g_layout.module_base + g_layout.hide_native_hud_rva)) {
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
    int prev_depth = 0;
    bool prev_drawn = false;

    explicit ActiveHudScopeGuard(int slot)
        : prev_slot(tl_active_hud_slot),
          prev_armed(tl_pos_override_armed),
          prev_override(tl_pos_override),
          prev_rect(tl_map_rect),
          prev_depth(tl_hud_window_depth),
          prev_drawn(tl_hud_window_drawn) {
        tl_active_hud_slot = slot;
        tl_hud_window_depth = 0;
        tl_hud_window_drawn = false;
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
        tl_hud_window_depth = prev_depth;
        tl_hud_window_drawn = prev_drawn;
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

bool imgui_hud_begin_detour(const char* name, bool* open, int flags) {
    const auto caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
    const bool drawn = g_orig_hud_begin(name, open, flags);
    world_hud_note_native_window(caller - g_layout.module_base, drawn);
    return drawn;
}

void imgui_end_detour() {
    if (!g_orig_imgui_end) return;
    static thread_local bool in_end_detour = false;
    bool at_hud_end = tl_active_hud_slot >= 0 && tl_active_hud_slot < kHudSlotCount;
    if (at_hud_end && g_native_windows_active.load(std::memory_order_relaxed)) {
        at_hud_end = tl_hud_window_depth > 0 && --tl_hud_window_depth == 0 && tl_hud_window_drawn;
    }
    if (!in_end_detour && at_hud_end) {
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

struct ImTextureRefRaw {
    void* tex_data = nullptr;
    uint64_t tex_id = 0;
};

void record_captured_map_texture(int slot, void* tex_data, uint64_t tex_id,
                                 float uv0_x, float uv0_y, float uv1_x, float uv1_y,
                                 const void* live_slot_ptr = nullptr) {
    if (tex_data == nullptr && tex_id == 0) return;
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (g_test_override_active) return;
    MapTextureSlotSnapshot& dst = (slot == kHudSiteMap)
        ? g_map_textures.site_map
        : g_map_textures.minimap;
    const bool same_id = dst.available && dst.tex_id == tex_id;
    dst.available = true;
    dst.tex_data = tex_data;
    dst.tex_id = tex_id;
    dst.uv0_x = uv0_x;
    dst.uv0_y = uv0_y;
    dst.uv1_x = uv1_x;
    dst.uv1_y = uv1_y;
    dst.captured_frame = g_hud_frame_seq.load(std::memory_order_acquire);
    if (live_slot_ptr != nullptr || !same_id) {
        dst.live_slot_ptr = live_slot_ptr;
    }
}

void __fastcall minimap_tex_destroy_detour(void* obj) {
    if (obj && memory_readable(obj, sizeof(uint64_t))) {
        uint64_t tex_id = 0;
        std::memcpy(&tex_id, obj, sizeof(tex_id));
        if (tex_id != 0) world_hud_on_gpu_texture_released(tex_id);
    }
    {
        std::lock_guard<std::mutex> guard(g_world_mutex);
        g_map_textures.minimap = MapTextureSlotSnapshot{};
    }
    if (g_orig_minimap_tex_destroy) g_orig_minimap_tex_destroy(obj);
}

void __fastcall site_map_tex_destroy_detour(void* obj) {
    if (obj && memory_readable(obj, sizeof(uint64_t))) {
        uint64_t tex_id = 0;
        std::memcpy(&tex_id, obj, sizeof(tex_id));
        if (tex_id != 0) world_hud_on_gpu_texture_released(tex_id);
    }
    {
        std::lock_guard<std::mutex> guard(g_world_mutex);
        g_map_textures.site_map = MapTextureSlotSnapshot{};
        g_site_map_autobuild_sim = nullptr;
    }
    if (g_orig_site_map_tex_destroy) g_orig_site_map_tex_destroy(obj);
}

void __fastcall sdl_release_gpu_tex_detour(void* dev, void* tex) {
    if (tex != nullptr) {
        world_hud_on_gpu_texture_released(reinterpret_cast<uint64_t>(tex));
    }
    if (g_orig_sdl_release_gpu_tex) g_orig_sdl_release_gpu_tex(dev, tex);
}

void __fastcall imgui_image_detour(const void* tex_ref, const ImVec2Raw* size,
                                   const ImVec2Raw* uv0, const ImVec2Raw* uv1) {
    if (tl_active_hud_slot == kHudMinimap && size && uv0 && uv1) {
        if (tex_ref && memory_readable(tex_ref, sizeof(ImTextureRefRaw))) {
            ImTextureRefRaw ref{};
            std::memcpy(&ref, tex_ref, sizeof(ref));
            // The minimap widget crops uv0/uv1 dynamically, while the GPU texture itself covers the full map bounds [0,1].
            record_captured_map_texture(kHudMinimap, ref.tex_data, ref.tex_id, 0.0f, 0.0f, 1.0f, 1.0f);
        }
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
    if ((tl_active_hud_slot == kHudSiteMap || tl_active_hud_slot == kHudMinimap) &&
        tex_ref && memory_readable(tex_ref, sizeof(ImTextureRefRaw))) {
        ImTextureRefRaw ref{};
        std::memcpy(&ref, tex_ref, sizeof(ref));
        float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
        if (tl_active_hud_slot == kHudSiteMap && uv0 && uv1 &&
            uv1->x > uv0->x + 1e-4f && uv1->y > uv0->y + 1e-4f &&
            std::abs(uv0->x) < 1.5f && std::abs(uv0->y) < 1.5f) {
            u0 = uv0->x;
            v0 = uv0->y;
            u1 = uv1->x;
            v1 = uv1->y;
        }
        record_captured_map_texture(tl_active_hud_slot, ref.tex_data, ref.tex_id, u0, v0, u1, v1);
    }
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
    if (tex != 0) {
        record_captured_map_texture(kHudMinimap, nullptr, tex, 0.0f, 0.0f, 1.0f, 1.0f);
    }
    if (try_handle_hud_hide_or_replace(kHudMinimap)) {
        return;
    }
    g_minimap_seen_this_frame.store(true, std::memory_order_release);
    g_minimap_visible_latched.store(true, std::memory_order_release);
    ActiveHudScopeGuard scope(kHudMinimap);
    if (g_orig_minimap) g_orig_minimap(sim, look, tex, zoom);
}

float __fastcall full_hud_minimap_detour(void* sim, const void* look, uint64_t tex, int zoom) {
    // Capture live minimap GPU texture before any hide/replace suppression so mods replacing minimap retain the texture.
    if (tex != 0) {
        record_captured_map_texture(kHudMinimap, nullptr, tex, 0.0f, 0.0f, 1.0f, 1.0f);
    }
    // The full build uses the returned Y coordinate to lay out the remaining HUD.
    // Without a minimap the gameplay caller uses the viewport height instead.
    if (try_handle_hud_hide_or_replace(kHudMinimap)) return g_view_h;
    g_minimap_seen_this_frame.store(true, std::memory_order_release);
    g_minimap_visible_latched.store(true, std::memory_order_release);
    ActiveHudScopeGuard scope(kHudMinimap);
    return g_orig_full_minimap(sim, look, tex, zoom);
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

uint32_t __fastcall full_hud_site_map_detour(void* a1, void* a2, void* tex_slot,
                                             uint64_t size_packed, uint64_t pos_packed, void* a6) {
    if (tex_slot && memory_readable(tex_slot, sizeof(uint64_t))) {
        uint64_t slot_tex = 0;
        std::memcpy(&slot_tex, tex_slot, sizeof(slot_tex));
        if (slot_tex != 0) {
            record_captured_map_texture(kHudSiteMap, nullptr, slot_tex, 0.0f, 0.0f, 1.0f, 1.0f, tex_slot);
        }
    }
    if (try_handle_hud_hide_or_replace(kHudSiteMap)) {
        return 0;
    }
    g_site_map_seen_this_frame.store(true, std::memory_order_release);
    g_site_map_open_latched.store(true, std::memory_order_release);
    ActiveHudScopeGuard scope(kHudSiteMap);
    return g_orig_full_site_map ? g_orig_full_site_map(a1, a2, tex_slot, size_packed, pos_packed, a6) : 0;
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

void __fastcall full_hud_brief_detour(const char* text, uint8_t expand) {
    if (try_handle_hud_hide_or_replace(kHudBrief)) return;
    ActiveHudScopeGuard scope(kHudBrief);
    g_orig_full_brief(text, expand);
}

float __fastcall full_hud_mission_detour(void* jobs, uint8_t expanded, void* a3, void* a4,
                                         void* a5, float a6, void* a7, void* a8, void* a9) {
    // The original returns zero layout height when no mission panel is drawn.
    if (try_handle_hud_hide_or_replace(kHudMissionNote)) return 0.0f;
    ActiveHudScopeGuard scope(kHudMissionNote);
    return g_orig_full_mission(jobs, expanded, a3, a4, a5, a6, a7, a8, a9);
}

void __fastcall full_hud_balance_detour(double balance, float y) {
    if (try_handle_hud_hide_or_replace(kHudBalance)) return;
    ActiveHudScopeGuard scope(kHudBalance);
    g_orig_full_balance(balance, y);
}

float __fastcall full_hud_truck_detour(const void* truck, const void* sales, float y) {
    // The caller stacks cards using the returned offset. A hidden card consumes no space.
    if (try_handle_hud_hide_or_replace(kHudTruck)) return y;
    ActiveHudScopeGuard scope(kHudTruck);
    return g_orig_full_truck(truck, sales, y);
}

void __fastcall full_hud_track_detour(void* sim, uint8_t mode, float scale) {
    if (try_handle_hud_hide_or_replace(kHudTrack)) return;
    ActiveHudScopeGuard scope(kHudTrack);
    g_orig_full_track(sim, mode, scale);
}

void __fastcall full_hud_tool_belt_detour(int32_t selected) {
    const auto caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
    const uintptr_t expected_return = active_full_profile().tool_belt_return_rva;
    if (caller - g_layout.module_base != expected_return) {
        g_orig_full_tool_belt(selected);
        return;
    }
    if (try_handle_hud_hide_or_replace(kHudToolBelt)) return;
    g_orig_full_tool_belt(selected);
    // The belt uses a foreground draw list instead of a native ImGui window.
    world_hud_note_native_window(expected_return, true);
}

bool __fastcall full_hud_debug_dump_detour(uint8_t show_dump, int32_t recording, double elapsed,
                                           const void* connection, uint8_t mode) {
    const auto caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
    if (caller - g_layout.module_base != active_full_profile().debug_dump_return_rva || !show_dump) {
        return g_orig_full_debug_dump(show_dump, recording, elapsed, connection, mode);
    }
    if (try_handle_hud_hide_or_replace(kHudDebugDump)) return false;
    ActiveHudScopeGuard scope(kHudDebugDump);
    return g_orig_full_debug_dump(show_dump, recording, elapsed, connection, mode);
}

bool create_and_enable_hook(void* target, void* detour, void** original) {
    MH_STATUS status = MH_CreateHook(target, detour, original);
    if (status == MH_OK) {
        status = MH_EnableHook(target);
        if (status != MH_OK) MH_RemoveHook(target);
    }
    if (status != MH_OK) {
        log_line("WARN", "native HUD hook at RVA 0x%llX failed: %s",
                 static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(target) - g_layout.module_base),
                 MH_StatusToString(status));
    }
    return status == MH_OK;
}

template<size_t N, size_t C>
size_t install_drive_getters(const uint8_t* base, size_t image_size,
                            const std::array<uintptr_t, N>& getters,
                            const std::array<uintptr_t, C>& call_returns,
                            const std::array<DriveConfigReadFn, N>& detours,
                            std::array<DriveConfigReadFn, N>& originals) {
    static constexpr uint8_t call_getter[]{0xFF, 0x50, 0x28};
    if (!std::all_of(getters.begin(), getters.end(), [image_size](uintptr_t rva) {
            return rva < image_size && image_size - rva >= sizeof(uintptr_t);
        }) || !std::all_of(call_returns.begin(), call_returns.end(), [&](uintptr_t rva) {
            return rva >= sizeof(call_getter) && rva <= image_size &&
                std::memcmp(base + rva - sizeof(call_getter), call_getter, sizeof(call_getter)) == 0;
        })) {
        return 0;
    }

    size_t hooked = 0;
    for (size_t i = 0; i < detours.size(); ++i) {
        if (create_and_enable_hook(const_cast<uint8_t*>(base) + getters[i],
                reinterpret_cast<void*>(detours[i]), reinterpret_cast<void**>(&originals[i]))) {
            ++hooked;
        }
    }
    return hooked;
}

template <typename T>
bool try_write_mem_field(uint8_t* base_bytes, uint32_t offset, T val) {
    if (!base_bytes || !memory_writable(base_bytes + offset, sizeof(T))) return false;
    std::memcpy(base_bytes + offset, &val, sizeof(T));
    return true;
}

void sync_weather_field(uint8_t* sim, uint32_t offset, bool overridden, float desired,
                        std::optional<float>& baseline, float& current) {
    if (overridden) {
        if (try_write_mem_field(sim, offset, desired)) {
            if (!baseline) baseline = current;
            current = desired;
        }
    } else if (baseline && try_write_mem_field(sim, offset, *baseline)) {
        current = *baseline;
        baseline.reset();
    }
}

void capture_local_context_locked(const uint8_t* bytes) {
    const auto& profile = active_full_profile();
    uint8_t network = 1, replay = 1, restricted = 1;
    const bool context_valid = bytes &&
        try_read_sim_field(bytes, profile.network_off, network) &&
        try_read_sim_field(bytes, profile.replay_off, replay) &&
        try_read_sim_field(bytes, profile.restricted_off, restricted);
    g_local_gameplay = context_valid && network == 0 && replay == 0 && restricted == 0;
    g_game_session = {};
    if (context_valid) {
        if (replay) g_game_session.mode = "replay";
        else if (restricted) g_game_session.mode = "editor";
        else if (network) {
            g_game_session.mode = "multiplayer";
            uint8_t host = 0xff, disconnected = 1;
            // The native session attach copies its host flag into the Sim.
            if (network == 1 && try_read_sim_field(bytes, profile.host_off, host) && host <= 1 &&
                try_read_sim_field(bytes, profile.disconnected_off, disconnected) && disconnected == 0) {
                g_game_session.role = host ? "host" : "client";
            }
        } else g_game_session.mode = "local";
    }
    g_balance_valid = g_local_gameplay &&
        try_read_sim_field(bytes, profile.credits_off, g_balance) && std::isfinite(g_balance);
    double starting_balance = 0.0, total_sales = 0.0, recovery_paid = 0.0;
    g_economy_stats_valid = g_balance_valid &&
        try_read_sim_field(bytes, profile.credits_off + 0x08u, starting_balance) && std::isfinite(starting_balance) &&
        try_read_sim_field(bytes, profile.credits_off + 0x10u, total_sales) && std::isfinite(total_sales) &&
        try_read_sim_field(bytes, profile.credits_off + 0x18u, recovery_paid) && std::isfinite(recovery_paid);
    if (g_economy_stats_valid) {
        g_economy_stats.balance = g_balance;
        g_economy_stats.starting_balance = starting_balance;
        g_economy_stats.total_sales = total_sales;
        g_economy_stats.recovery_paid = recovery_paid;
        g_economy_stats.net_change = g_balance - starting_balance;
    }
}

float clamp_f(float v, float lo, float hi) {
    if (!std::isfinite(v)) return lo;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

WorldWeatherOverride merge_weather_overrides_locked() {
    WorldWeatherOverride merged{};
    for (const auto& entry : g_weather_ctrl.overrides) {
        const WorldWeatherOverride& o = entry.second;
        if (o.has_temp) { merged.has_temp = true; merged.temp_c = clamp_f(o.temp_c, -50.0f, 60.0f); }
        if (o.has_rain) { merged.has_rain = true; merged.rain_mm_h = clamp_f(o.rain_mm_h, 0.0f, 200.0f); }
        if (o.has_snow) { merged.has_snow = true; merged.snow_m_h = clamp_f(o.snow_m_h, 0.0f, 5.0f); }
        if (o.has_cycle) { merged.has_cycle = true; merged.cycle = o.cycle; }
        if (o.has_precipitation) { merged.has_precipitation = true; merged.precipitation = o.precipitation; }
    }
    return merged;
}

WorldEnvOverride merge_env_overrides_locked() {
    WorldEnvOverride merged{};
    for (const auto& entry : g_env_ctrl.overrides) {
        const WorldEnvOverride& o = entry.second;
        if (o.has_sun_hour) { merged.has_sun_hour = true; merged.sun_hour = clamp_f(o.sun_hour, 0.0f, 24.0f); }
        if (o.has_sun_azimuth_deg) { merged.has_sun_azimuth_deg = true; merged.sun_azimuth_deg = clamp_f(o.sun_azimuth_deg, 0.0f, 360.0f); }
        if (o.has_sun_latitude_deg) { merged.has_sun_latitude_deg = true; merged.sun_latitude_deg = clamp_f(o.sun_latitude_deg, 0.0f, 75.0f); }
        if (o.has_day_minutes) { merged.has_day_minutes = true; merged.day_minutes = clamp_f(o.day_minutes, 0.0f, 120.0f); }
        if (o.has_cloud_coverage) { merged.has_cloud_coverage = true; merged.cloud_coverage = clamp_f(o.cloud_coverage, 0.0f, 1.0f); }
        if (o.has_cloud_height) { merged.has_cloud_height = true; merged.cloud_height = clamp_f(o.cloud_height, 50.0f, 2000.0f); }
        if (o.has_cloud_shadow) { merged.has_cloud_shadow = true; merged.cloud_shadow = clamp_f(o.cloud_shadow, 0.0f, 1.0f); }
        if (o.has_night_stars) { merged.has_night_stars = true; merged.night_stars = clamp_f(o.night_stars, 0.0f, 0.5f); }
        if (o.has_night_cycle_minutes) { merged.has_night_cycle_minutes = true; merged.night_cycle_minutes = clamp_f(o.night_cycle_minutes, 0.0f, 120.0f); }
    }
    return merged;
}

void apply_env_override_to_snapshot(WorldEnvSnapshot& dst, const WorldEnvSnapshot& base,
                                    const WorldEnvOverride& ov, bool is_overridden) {
    dst = base;
    dst.valid = base.valid;
    dst.overridden = is_overridden;
    if (!is_overridden) return;
    if (ov.has_sun_hour) dst.sun_hour = ov.sun_hour;
    if (ov.has_sun_azimuth_deg) dst.sun_azimuth_deg = ov.sun_azimuth_deg;
    if (ov.has_sun_latitude_deg) dst.sun_latitude_deg = ov.sun_latitude_deg;
    if (ov.has_day_minutes) dst.day_minutes = ov.day_minutes;
    if (ov.has_cloud_coverage) dst.cloud_coverage = ov.cloud_coverage;
    if (ov.has_cloud_height) dst.cloud_height = ov.cloud_height;
    if (ov.has_cloud_shadow) dst.cloud_shadow = ov.cloud_shadow;
    if (ov.has_night_stars) dst.night_stars = ov.night_stars;
    if (ov.has_night_cycle_minutes) dst.night_cycle_minutes = ov.night_cycle_minutes;
}

void __fastcall look_sync_detour(void* ctx, void* look_ptr, void* sim_ptr) {
    const auto& profile = active_full_profile();
    const bool full_gameplay = g_layout.full_build && sim_ptr &&
        __builtin_return_address(0) == reinterpret_cast<const void*>(g_layout.module_base + profile.look_gameplay_return_rva) &&
        reinterpret_cast<uintptr_t>(look_ptr) == reinterpret_cast<uintptr_t>(sim_ptr) + profile.sim_look_off;
    const uint32_t night_stars_off = full_gameplay ? kFullLookNightStarsOff : kLookNightStarsOff;
    const uint32_t night_cycle_off = full_gameplay ? kFullLookNightCycleOff : kLookNightCycleOff;
    const size_t look_bytes = night_cycle_off + sizeof(float);
    if ((g_layout.verified_build || full_gameplay) && memory_readable(look_ptr, look_bytes)) {
        std::lock_guard<std::mutex> guard(g_world_mutex);
        if (!g_test_override_active) {
            if (g_env_ctrl.look != look_ptr) {
                g_env_ctrl.look = look_ptr;
                g_env_ctrl.has_saved_original = false;
                g_env_ctrl.pending_restore = false;
            }
            auto* lb = static_cast<uint8_t*>(look_ptr);
            WorldEnvSnapshot live{};
            const bool ok =
                try_read_sim_field(lb, kLookSunHourOff, live.sun_hour) &&
                try_read_sim_field(lb, kLookSunAzimuthOff, live.sun_azimuth_deg) &&
                try_read_sim_field(lb, kLookSunLatitudeOff, live.sun_latitude_deg) &&
                try_read_sim_field(lb, kLookDayMinutesOff, live.day_minutes) &&
                try_read_sim_field(lb, kLookCloudCoverageOff, live.cloud_coverage) &&
                try_read_sim_field(lb, kLookCloudHeightOff, live.cloud_height) &&
                try_read_sim_field(lb, kLookCloudShadowOff, live.cloud_shadow) &&
                try_read_sim_field(lb, night_stars_off, live.night_stars) &&
                try_read_sim_field(lb, night_cycle_off, live.night_cycle_minutes);
            if (ok && std::isfinite(live.sun_hour) && std::isfinite(live.cloud_coverage)) {
                live.valid = true;
                if (!g_env_ctrl.overrides.empty()) {
                    if (!g_env_ctrl.has_saved_original) {
                        g_env_ctrl.orig = live;
                        g_env_ctrl.has_saved_original = true;
                    }
                    const WorldEnvOverride eff = merge_env_overrides_locked();
                    WorldEnvSnapshot target{};
                    apply_env_override_to_snapshot(target, live, eff, true);
                    if (memory_writable(lb, look_bytes)) {
                        if (eff.has_sun_hour) try_write_mem_field(lb, kLookSunHourOff, target.sun_hour);
                        if (eff.has_sun_azimuth_deg) try_write_mem_field(lb, kLookSunAzimuthOff, target.sun_azimuth_deg);
                        if (eff.has_sun_latitude_deg) try_write_mem_field(lb, kLookSunLatitudeOff, target.sun_latitude_deg);
                        if (eff.has_day_minutes) try_write_mem_field(lb, kLookDayMinutesOff, target.day_minutes);
                        if (eff.has_cloud_coverage) try_write_mem_field(lb, kLookCloudCoverageOff, target.cloud_coverage);
                        if (eff.has_cloud_height) try_write_mem_field(lb, kLookCloudHeightOff, target.cloud_height);
                        if (eff.has_cloud_shadow) try_write_mem_field(lb, kLookCloudShadowOff, target.cloud_shadow);
                        if (eff.has_night_stars) try_write_mem_field(lb, night_stars_off, target.night_stars);
                        if (eff.has_night_cycle_minutes) try_write_mem_field(lb, night_cycle_off, target.night_cycle_minutes);
                        live = target;
                    }
                    g_env_ctrl.pending_restore = false;
                } else if (g_env_ctrl.pending_restore && g_env_ctrl.has_saved_original) {
                    if (memory_writable(lb, look_bytes)) {
                        try_write_mem_field(lb, kLookSunHourOff, g_env_ctrl.orig.sun_hour);
                        try_write_mem_field(lb, kLookSunAzimuthOff, g_env_ctrl.orig.sun_azimuth_deg);
                        try_write_mem_field(lb, kLookSunLatitudeOff, g_env_ctrl.orig.sun_latitude_deg);
                        try_write_mem_field(lb, kLookDayMinutesOff, g_env_ctrl.orig.day_minutes);
                        try_write_mem_field(lb, kLookCloudCoverageOff, g_env_ctrl.orig.cloud_coverage);
                        try_write_mem_field(lb, kLookCloudHeightOff, g_env_ctrl.orig.cloud_height);
                        try_write_mem_field(lb, kLookCloudShadowOff, g_env_ctrl.orig.cloud_shadow);
                        try_write_mem_field(lb, night_stars_off, g_env_ctrl.orig.night_stars);
                        try_write_mem_field(lb, night_cycle_off, g_env_ctrl.orig.night_cycle_minutes);
                        live = g_env_ctrl.orig;
                    }
                    g_env_ctrl.has_saved_original = false;
                    g_env_ctrl.pending_restore = false;
                    live.overridden = false;
                } else {
                    live.overridden = false;
                }
                g_world_env = live;
            }
        }
    }
    if (g_orig_look_sync) g_orig_look_sync(ctx, look_ptr, sim_ptr);
    // The first qword of look_sync ctx is the live minimap GPU texture handle, updated each gameplay frame.
    if ((g_layout.verified_build || full_gameplay) && ctx && memory_readable(ctx, sizeof(uint64_t))) {
        uint64_t minimap_tex = 0;
        std::memcpy(&minimap_tex, ctx, sizeof(minimap_tex));
        if (minimap_tex != 0) {
            record_captured_map_texture(kHudMinimap, nullptr, minimap_tex, 0.0f, 0.0f, 1.0f, 1.0f, ctx);
        }
    }
    // On supported full builds, also capture/auto-build the ESC topographic site_map texture from frame 1.
    if (full_gameplay && ctx && sim_ptr && look_ptr && profile.site_map_build_rva != 0 &&
        profile.site_map_dims_rva != 0 && profile.site_map_theme_init_rva != 0) {
        MapCurrentSnapshot cur{};
        if (world_hud_get_map_current(cur) && cur.valid && cur.loaded) {
            auto* const caller_rsp = static_cast<uint8_t*>(ctx) - 0x3680;
            void* const site_map_obj = caller_rsp + 0x1350;
            void* const gpu_ctx_slot = caller_rsp + 0x4f860;
            if (memory_readable(site_map_obj, 0x28)) {
                uint64_t sm_tex = 0;
                std::memcpy(&sm_tex, site_map_obj, sizeof(sm_tex));
                if (sm_tex != 0) {
                    record_captured_map_texture(kHudSiteMap, nullptr, sm_tex, 0.0f, 0.0f, 1.0f, 1.0f, site_map_obj);
                } else if (g_site_map_autobuild_sim != sim_ptr && memory_readable(gpu_ctx_slot, sizeof(void*))) {
                    void* gpu_ctx = nullptr;
                    std::memcpy(&gpu_ctx, gpu_ctx_slot, sizeof(gpu_ctx));
                    if (gpu_ctx && memory_readable(gpu_ctx, sizeof(void*))) {
                        void* gpu_dev = nullptr;
                        std::memcpy(&gpu_dev, gpu_ctx, sizeof(gpu_dev));
                        if (gpu_dev != nullptr) {
                            g_site_map_autobuild_sim = sim_ptr;
                            const auto fn_dims = reinterpret_cast<FullSiteMapDimsFn>(g_layout.module_base + profile.site_map_dims_rva);
                            const auto fn_theme = reinterpret_cast<FullSiteMapThemeInitFn>(g_layout.module_base + profile.site_map_theme_init_rva);
                            const auto fn_build = reinterpret_cast<FullSiteMapBuildFn>(g_layout.module_base + profile.site_map_build_rva);
                            const uint64_t packed = fn_dims(sim_ptr);
                            const uint32_t wf_bits = static_cast<uint32_t>(packed & 0xFFFFFFFFULL);
                            const uint32_t hf_bits = static_cast<uint32_t>(packed >> 32);
                            float wf = 0.0f, hf = 0.0f;
                            std::memcpy(&wf, &wf_bits, sizeof(wf));
                            std::memcpy(&hf, &hf_bits, sizeof(hf));
                            if (std::isfinite(wf) && std::isfinite(hf) && wf > 1.0f && hf > 1.0f) {
                                const float scale_f = std::clamp(640.0f / std::max(wf, hf), 1.5f, 3.0f);
                                const int w_px = std::clamp(static_cast<int>(std::lround(wf * scale_f)), 128, 1024);
                                const int h_px = std::clamp(static_cast<int>(std::lround(hf * scale_f)), 128, 1024);
                                alignas(16) uint8_t theme_buf[64]{};
                                fn_theme(theme_buf, 0);
                                uint32_t paper_u32 = 0;
                                std::memcpy(&paper_u32, theme_buf + 0x0c, sizeof(paper_u32));
                                const float paper_rgb[3] = {
                                    static_cast<float>(paper_u32 & 0xFFu) / 255.0f,
                                    static_cast<float>((paper_u32 >> 8) & 0xFFu) / 255.0f,
                                    static_cast<float>((paper_u32 >> 16) & 0xFFu) / 255.0f,
                                };
                                std::memcpy(theme_buf, paper_rgb, sizeof(paper_rgb));
                                fn_build(site_map_obj, gpu_ctx, sim_ptr, look_ptr, theme_buf, w_px, h_px, scale_f);
                                if (memory_writable(caller_rsp + 0x0a4d, 1)) {
                                    caller_rsp[0x0a4d] = 0;
                                }
                                std::memcpy(&sm_tex, site_map_obj, sizeof(sm_tex));
                                if (sm_tex != 0) {
                                    record_captured_map_texture(kHudSiteMap, nullptr, sm_tex, 0.0f, 0.0f, 1.0f, 1.0f, site_map_obj);
                                    log_line("INFO", "site_map auto-built on gameplay entry (%dx%d px)", w_px, h_px);
                                }
                            }
                        }
                    }
                }
            }
        }
    }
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
    g_full_profile = resolve_full_world_profile(g_game_executable_hash);
    g_layout.full_build = (g_full_profile != nullptr);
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
            g_layout.map_bounds_ready = g_layout.verified_build || g_layout.full_build;
            if (g_layout.full_build) {
                const auto& profile = *g_full_profile;
                // Sim fields used by the full minimap and vehicle seat renderer.
                g_layout.map_ox_off = 0x2B18;
                g_layout.map_oz_off = 0x2B1C;
                g_layout.map_nx_off = 0x2B20;
                g_layout.map_nz_off = 0x2B24;
                g_layout.site_name_off = profile.site_name_off;
                g_layout.sim_tick_off = profile.sim_tick_off;
                g_layout.machines_begin_off = profile.machines_begin_off;
                g_layout.machines_end_off = profile.machines_end_off;
                g_layout.active_machine_idx_off = profile.active_machine_idx_off;
                g_layout.player_mode_off = profile.player_mode_off;
                g_layout.machine_pos_slot = 0xB0;
                g_layout.machine_forward_slot = 0xF0;
                g_layout.hide_native_hud_rva = profile.hide_native_hud_rva;
                // Native weather diagnostics and season update on verified Steam builds.
                g_layout.weather_temp_off = profile.weather_temp_off;
                g_layout.weather_rain_off = profile.weather_rain_off;
                g_layout.weather_snow_off = profile.weather_snow_off;
                g_layout.weather_cycle_off = profile.weather_cycle_off;
                g_layout.weather_precip_off = profile.weather_precip_off;
                g_layout.weather_ready = true;
                g_layout.vehicle_ready = true;
                g_layout.features_ready = true;
                g_vehicle_api_active.store(true, std::memory_order_release);
                g_vehicle_paint_backend = resolve_vehicle_paint_backend(module, g_game_executable_hash);
                if (g_vehicle_paint_backend) {
                    log_line("INFO", "vehicle_model_paint active (full build, local model palette)");
                }
                GameFree native_free = nullptr;
                const bool teleport_verified = g_resolved_game_free &&
                    profile.teleport_free_iat_rva + sizeof(native_free) <= image_size &&
                    try_read_sim_field(base, profile.teleport_free_iat_rva, native_free) &&
                    native_free == g_resolved_game_free &&
                    std::all_of(profile.teleport_calls.begin(), profile.teleport_calls.end(),
                    [base, image_size](const auto& call) {
                        const auto [site, expected] = call;
                        uintptr_t resolved = 0;
                        return site + 5 <= image_size && expected < image_size && base[site] == 0xE8 &&
                            decode_rip_relative_rva(base, image_size, site, 1, 5, resolved) && resolved == expected;
                    });
                if (teleport_verified) {
                    g_player_teleport_active.store(true, std::memory_order_release);
                    log_line("INFO", "player_teleport & vehicle_teleport active (full build, native clearance and machine relocation)");
                    const bool fly_verified =
                        profile.teleport_machine_3d_rva != 0 &&
                        profile.teleport_machine_3d_rva < image_size &&
                        profile.set_body_enabled_rva != 0 &&
                        profile.set_body_enabled_rva < image_size &&
                        profile.physics_world_off != 0 &&
                        profile.walker_yaw_off != 0 &&
                        std::all_of(profile.fly_calls.begin(), profile.fly_calls.end(),
                        [base, image_size](const auto& call) {
                            const auto [site, expected] = call;
                            uintptr_t resolved = 0;
                            return site != 0 && expected != 0 && site + 5 <= image_size &&
                                expected < image_size && base[site] == 0xE8 &&
                                decode_rip_relative_rva(base, image_size, site, 1, 5, resolved) &&
                                resolved == expected;
                        });
                    if (fly_verified) {
                        g_player_fly_active.store(true, std::memory_order_release);
                        log_line("INFO", "player_fly active (full build, verified 3D walker relocation and Jolt body toggle)");
                    }
                    const bool seat_verified =
                        profile.can_enter_machine_rva != 0 &&
                        profile.can_enter_machine_rva < image_size &&
                        profile.enter_machine_rva != 0 &&
                        profile.enter_machine_rva < image_size &&
                        profile.exit_to_walker_rva != 0 &&
                        profile.exit_to_walker_rva < image_size &&
                        profile.enter_seat_rva != 0 &&
                        profile.enter_seat_rva < image_size &&
                        profile.exit_seat_rva != 0 &&
                        profile.exit_seat_rva < image_size &&
                        profile.machine_meta_begin_off != 0 &&
                        std::all_of(profile.seat_calls.begin(), profile.seat_calls.end(),
                        [base, image_size](const auto& call) {
                            const auto [site, expected] = call;
                            uintptr_t resolved = 0;
                            return site != 0 && expected != 0 && site + 5 <= image_size &&
                                expected < image_size && base[site] == 0xE8 &&
                                decode_rip_relative_rva(base, image_size, site, 1, 5, resolved) &&
                                resolved == expected;
                        });
                    if (seat_verified) {
                        g_vehicle_seat_active.store(true, std::memory_order_release);
                        log_line("INFO", "vehicle_seat active (full build, verified native seat enter/exit)");
                        const uint32_t cam_rel_off = profile.cam_reset_off > profile.cam_mode_off
                            ? profile.cam_reset_off - profile.cam_mode_off
                            : 0;
                        const bool cam_reset_verified =
                            profile.cam_reset_off != 0 &&
                            cam_rel_off > 0 && cam_rel_off <= 0x7F &&
                            profile.cam_reset_sim_check_rva != 0 &&
                            profile.cam_reset_sim_check_rva + 7 <= image_size &&
                            base[profile.cam_reset_sim_check_rva] == 0x80 &&
                            base[profile.cam_reset_sim_check_rva + 1] == 0xBB &&
                            read_u32_le(base + profile.cam_reset_sim_check_rva + 2) == profile.cam_reset_off &&
                            base[profile.cam_reset_sim_check_rva + 6] == 0x00 &&
                            profile.cam_reset_ctrl_check_rva != 0 &&
                            profile.cam_reset_ctrl_check_rva + 4 <= image_size &&
                            base[profile.cam_reset_ctrl_check_rva] == 0x80 &&
                            base[profile.cam_reset_ctrl_check_rva + 1] == 0x7B &&
                            base[profile.cam_reset_ctrl_check_rva + 2] == static_cast<uint8_t>(cam_rel_off) &&
                            base[profile.cam_reset_ctrl_check_rva + 3] == 0x00;
                        if (cam_reset_verified) {
                            g_cam_reset_active.store(true, std::memory_order_release);
                            log_line("INFO", "vehicle_seat instant camera snap active (cam_reset_off=0x%X)",
                                     profile.cam_reset_off);
                        }
                    }
                }
                g_game_features_active.store(true, std::memory_order_release);
                g_weather_control_active.store(true, std::memory_order_release);
                log_line("INFO", "weather_control active (full build, verified season and weather fields)");
                if (profile.drive_input_return_rva < image_size &&
                    create_and_enable_hook(const_cast<uint8_t*>(base) + profile.drive_ranges_rva,
                                           reinterpret_cast<void*>(&full_drive_ranges_detour),
                                           reinterpret_cast<void**>(&g_original_full_drive_ranges))) {
                    g_vehicle_tuning_active.store(true, std::memory_order_release);
                    log_line("INFO", "vehicle_tuning active (full build, local drive range)");
                }
                const std::array<DriveConfigReadFn, 3> wheel_detours{
                    full_wheel_drive_getter<0>, full_wheel_drive_getter<1>, full_wheel_drive_getter<2>};
                if (const size_t hooked = install_drive_getters(base, image_size, profile.wheel_drive_getters,
                        profile.wheel_drive_call_returns, wheel_detours, g_original_wheel_drive_getters)) {
                    g_vehicle_physics_active.store(true, std::memory_order_release);
                    log_line("INFO", "vehicle_physics active (full build, native wheel drive getters=%zu)", hooked);
                }
                const std::array<DriveConfigReadFn, 4> traction_detours{
                    full_traction_drive_getter<0>, full_traction_drive_getter<1>,
                    full_traction_drive_getter<2>, full_traction_drive_getter<3>};
                if (const size_t hooked = install_drive_getters(base, image_size, profile.traction_drive_getters,
                        profile.traction_drive_call_returns, traction_detours, g_original_traction_drive_getters)) {
                    g_vehicle_traction_active.store(true, std::memory_order_release);
                    log_line("INFO", "vehicle_traction active (full build, native traction drive getters=%zu)", hooked);
                }
                static constexpr uint8_t kCallDriveCfg[]{0xFF, 0x50, 0x28};
                const bool top_speed_sites_ok =
                    (world_hud_vehicle_physics_available() || world_hud_vehicle_traction_available()) &&
                    std::all_of(profile.top_speed_call_returns.begin(), profile.top_speed_call_returns.end(),
                        [base, image_size](uintptr_t rva) {
                            return rva >= sizeof(kCallDriveCfg) && rva <= image_size &&
                                std::memcmp(base + rva - sizeof(kCallDriveCfg), kCallDriveCfg, sizeof(kCallDriveCfg)) == 0;
                        });
                if (top_speed_sites_ok) {
                    g_vehicle_top_speed_active.store(true, std::memory_order_release);
                    log_line("INFO", "vehicle_top_speed active (full build, native top-speed call sites=%zu)",
                             profile.top_speed_call_returns.size());
                }
                if (profile.send_back_rva < image_size &&
                    create_and_enable_hook(const_cast<uint8_t*>(base) + profile.remove_machine_rva,
                                           reinterpret_cast<void*>(&full_remove_machine_detour),
                                           reinterpret_cast<void**>(&g_original_full_remove_machine))) {
                    g_vehicle_lifecycle_active.store(true, std::memory_order_release);
                    log_line("INFO", "entity_api and vehicle_lifecycle active (full build, native machine roster)");
                    uintptr_t ship_rva = 0;
                    if (profile.ship_class_check_call_rva + 5 <= image_size &&
                        base[profile.ship_class_check_call_rva] == 0xE8 &&
                        decode_rip_relative_rva(base, image_size, profile.ship_class_check_call_rva, 1, 5, ship_rva) &&
                        ship_rva == profile.ship_class_rva) {
                        g_vehicle_catalog_active.store(true, std::memory_order_release);
                        log_line("INFO", "vehicle_spawn_catalog active (full build, native ship catalogue)");
                    }
                    uintptr_t place_rva = 0;
                    uintptr_t remove_rva = 0;
                    uintptr_t owner_rva = 0;
                    if (profile.assign_owner_call_rva + 5 <= image_size &&
                        base[profile.place_machine_call_rva] == 0xE8 && base[profile.placed_remove_call_rva] == 0xE8 &&
                        base[profile.assign_owner_call_rva] == 0xE8 &&
                        decode_rip_relative_rva(base, image_size, profile.place_machine_call_rva, 1, 5, place_rva) &&
                        decode_rip_relative_rva(base, image_size, profile.placed_remove_call_rva, 1, 5, remove_rva) &&
                        decode_rip_relative_rva(base, image_size, profile.assign_owner_call_rva, 1, 5, owner_rva) &&
                        place_rva == profile.place_machine_rva && remove_rva == profile.remove_machine_rva &&
                        owner_rva == profile.assign_owner_rva) {
                        g_vehicle_placement_active.store(true, std::memory_order_release);
                        log_line("INFO", "vehicle_placement active (full build, native placement, ownership and slot return)");
                    }
                }
                log_line("INFO", "vehicle_api active (full build, motion and seat)");
            }
            g_world_api_active.store(true, std::memory_order_release);
            log_line("INFO", "world_api active (height_at RVA=0x%08llX, cell_size=+0x%X, heights=+0x%X)",
                     static_cast<unsigned long long>(height_rva),
                     g_layout.cell_size_off, g_layout.heights_ptr_off);
            if (g_layout.verified_build) {
                g_layout.vehicle_ready = true;
                g_layout.features_ready = true;
                g_layout.weather_ready = true;
                g_vehicle_api_active.store(true, std::memory_order_release);
                g_game_features_active.store(true, std::memory_order_release);
                g_weather_control_active.store(true, std::memory_order_release);
                log_line("INFO", "vehicle_api=ACTIVE, game_features=ACTIVE, weather_control=ACTIVE (verified build)");
            }
        }
    }

    uintptr_t look_rva = 0;
    const char* look_pattern = is_full_game_27184849(g_game_executable_hash)
        ? kFullLookSync27184849AobPattern : kLookSyncAobPattern;
    if ((g_layout.verified_build || g_layout.full_build) &&
        scan_module_text_unique(module, look_pattern, look_rva) &&
        (!g_layout.full_build || look_rva == g_full_profile->look_sync_rva) &&
        create_and_enable_hook(const_cast<uint8_t*>(base) + look_rva,
                               reinterpret_cast<void*>(&look_sync_detour),
                               reinterpret_cast<void**>(&g_orig_look_sync))) {
        g_env_control_active.store(true, std::memory_order_release);
        log_line("INFO", "env_control active (look_sync RVA=0x%08llX)",
                 static_cast<unsigned long long>(look_rva));
    }

    // 2) Resolve camera offsets dynamically from kCameraDumpAobPattern.
    uintptr_t cam_rva = 0;
    const char* full_cam_pattern = is_full_game_27184849(g_game_executable_hash)
        ? kFullCameraDump27184849AobPattern : kFullCameraDumpAobPattern;
    if (g_layout.full_build && scan_module_text_unique(module, full_cam_pattern, cam_rva)) {
        const auto& profile = *g_full_profile;
        g_layout.cam_eye_off = profile.cam_eye_off;
        g_layout.cam_yaw_off = profile.cam_yaw_off;
        g_layout.cam_pitch_off = profile.cam_pitch_off;
        g_layout.cam_fov_off = profile.cam_fov_off;
        g_layout.cam_roll_off = profile.cam_roll_off;
        g_layout.cam_z_near_off = profile.cam_z_near_off;
        g_layout.cam_mode_off = profile.cam_mode_off;
        g_layout.cam_mode_ready = true;
        g_layout.camera_ready = true;
        g_camera_api_active.store(true, std::memory_order_release);
        log_line("INFO", "camera_api active (full gameplay camera dump)");
    } else if (!g_layout.full_build && scan_module_text_unique(module, kCameraDumpAobPattern, cam_rva) &&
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

    const char* seat_pattern = g_layout.full_build
        ? (is_full_game_27184849(g_game_executable_hash) ? kFullHudSeat27184849AobPattern : kFullHudSeatAobPattern)
        : kHudSeatAobPattern;
    if (scan_module_text_unique(module, seat_pattern, rva) &&
        create_and_enable_hook(base + rva, reinterpret_cast<void*>(&hud_seat_detour),
                               reinterpret_cast<void**>(&g_orig_seat))) {
        g_hud_slot_hooked[kHudVehicle] = true;
        ++hooked_count;
    }
    if (!g_layout.full_build && scan_module_text_unique(module, kHudMissionAobPattern, rva) &&
        create_and_enable_hook(base + rva, reinterpret_cast<void*>(&hud_mission_detour),
                               reinterpret_cast<void**>(&g_orig_mission))) {
        g_hud_slot_hooked[kHudMissionNote] = true;
        ++hooked_count;
    }
    if (g_layout.full_build && scan_module_text_unique(module, kFullHudMinimapAobPattern, rva) &&
        create_and_enable_hook(base + rva, reinterpret_cast<void*>(&full_hud_minimap_detour),
                               reinterpret_cast<void**>(&g_orig_full_minimap))) {
        g_hud_slot_hooked[kHudMinimap] = true;
        ++hooked_count;
    } else if (!g_layout.full_build && scan_module_text_unique(module, kHudMinimapAobPattern, rva) &&
        create_and_enable_hook(base + rva, reinterpret_cast<void*>(&hud_minimap_detour),
                               reinterpret_cast<void**>(&g_orig_minimap))) {
        g_hud_slot_hooked[kHudMinimap] = true;
        ++hooked_count;
    }
    if (!g_layout.full_build && scan_module_text_unique(module, kHudStickCardAobPattern, rva) &&
        create_and_enable_hook(base + rva, reinterpret_cast<void*>(&hud_stick_card_detour),
                               reinterpret_cast<void**>(&g_orig_stick_card))) {
        g_hud_slot_hooked[kHudStickCard] = true;
        ++hooked_count;
    }
    if (!g_layout.full_build && scan_module_text_unique(module, kHudBriefAobPattern, rva) &&
        create_and_enable_hook(base + rva, reinterpret_cast<void*>(&hud_brief_detour),
                               reinterpret_cast<void**>(&g_orig_brief))) {
        g_hud_slot_hooked[kHudBrief] = true;
        ++hooked_count;
    }
    if (!g_layout.full_build && scan_module_text_unique(module, kHudSiteMapAobPattern, rva) &&
        create_and_enable_hook(base + rva, reinterpret_cast<void*>(&hud_site_map_detour),
                               reinterpret_cast<void**>(&g_orig_site_map))) {
        g_hud_slot_hooked[kHudSiteMap] = true;
        ++hooked_count;
    }

    if (g_layout.full_build && g_full_profile &&
        create_and_enable_hook(base + g_full_profile->imgui_begin_rva,
            reinterpret_cast<void*>(&imgui_hud_begin_detour), reinterpret_cast<void**>(&g_orig_hud_begin))) {
        const auto& profile = *g_full_profile;
        g_native_windows_active.store(true, std::memory_order_release);
        const auto install_full_slot = [&](int slot, uintptr_t offset, auto detour, auto& original) {
            if (create_and_enable_hook(base + offset, reinterpret_cast<void*>(detour),
                                       reinterpret_cast<void**>(&original))) {
                g_hud_slot_hooked[slot] = true;
                ++hooked_count;
            } else {
                log_line("WARN", "native HUD slot unavailable: %s", kHudSlotMeta[slot].name);
            }
        };
        install_full_slot(kHudMissionNote, profile.hud_mission_rva, &full_hud_mission_detour, g_orig_full_mission);
        install_full_slot(kHudStickCard, profile.hud_stick_card_rva, &hud_stick_card_detour, g_orig_stick_card);
        install_full_slot(kHudBrief, profile.hud_brief_rva, &full_hud_brief_detour, g_orig_full_brief);
        install_full_slot(kHudBalance, profile.hud_balance_rva, &full_hud_balance_detour, g_orig_full_balance);
        install_full_slot(kHudTruck, profile.hud_truck_rva, &full_hud_truck_detour, g_orig_full_truck);
        install_full_slot(kHudTrack, profile.hud_track_rva, &full_hud_track_detour, g_orig_full_track);
        install_full_slot(kHudToolBelt, profile.hud_tool_belt_rva, &full_hud_tool_belt_detour, g_orig_full_tool_belt);
        install_full_slot(kHudDebugDump, profile.hud_debug_dump_rva, &full_hud_debug_dump_detour, g_orig_full_debug_dump);
        if (profile.draw_site_map_card_rva != 0) {
            install_full_slot(kHudSiteMap, profile.draw_site_map_card_rva, &full_hud_site_map_detour, g_orig_full_site_map);
        }
        if (profile.minimap_tex_destroy_rva != 0) {
            create_and_enable_hook(base + profile.minimap_tex_destroy_rva,
                                   reinterpret_cast<void*>(&minimap_tex_destroy_detour),
                                   reinterpret_cast<void**>(&g_orig_minimap_tex_destroy));
        }
        if (profile.site_map_tex_destroy_rva != 0) {
            create_and_enable_hook(base + profile.site_map_tex_destroy_rva,
                                   reinterpret_cast<void*>(&site_map_tex_destroy_detour),
                                   reinterpret_cast<void**>(&g_orig_site_map_tex_destroy));
        }
        void* release_fn = nullptr;
        if (HMODULE sdl_mod = GetModuleHandleW(L"SDL3.dll")) {
            release_fn = reinterpret_cast<void*>(GetProcAddress(sdl_mod, "SDL_ReleaseGPUTexture"));
        }
        if (!release_fn && profile.sdl_release_gpu_tex_slot_rva != 0 &&
            memory_readable(base + profile.sdl_release_gpu_tex_slot_rva, sizeof(void*))) {
            std::memcpy(&release_fn, base + profile.sdl_release_gpu_tex_slot_rva, sizeof(void*));
        }
        if (release_fn) {
            create_and_enable_hook(release_fn,
                                   reinterpret_cast<void*>(&sdl_release_gpu_tex_detour),
                                   reinterpret_cast<void**>(&g_orig_sdl_release_gpu_tex));
        }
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
        for (int i = 0; i < kHudSlotCount; ++i) {
            if (g_hud_slot_hooked[i]) log_line("INFO", "native HUD slot active: %s", kHudSlotMeta[i].name);
        }
        g_native_hud_api_active.store(true, std::memory_order_release);
    }
    if (((g_hud_slot_hooked[kHudMinimap] && image_hooked) ||
         (g_hud_slot_hooked[kHudSiteMap] && add_image_hooked)) && g_layout.map_bounds_ready) {
        g_map_api_active.store(true, std::memory_order_release);
    }
    log_line("INFO", "native_hud_api=%s (%u slots), native_hud_windows=%s, map_api=%s (image=%s, add_image=%s)",
             g_native_hud_api_active.load(std::memory_order_acquire) ? "ACTIVE" : "INACTIVE",
             hooked_count,
             world_hud_windows_available() ? "ACTIVE" : "INACTIVE",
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

        if (g_layout.world_ready && (g_layout.verified_build || g_layout.full_build)) {
            int32_t tick = -1;
            const uint32_t tick_off = g_layout.sim_tick_off;
            if (try_read_sim_field(bytes, tick_off, tick) && tick >= 0) {
                g_world_time.valid = true;
                g_world_time.tick = tick;
                g_world_time.dt = safe_dt;
                g_world_time.seconds = static_cast<double>(tick) * static_cast<double>(safe_dt);
            }
        }
        WorldWeatherOverride effective_weather{};
        if (g_layout.weather_ready) {
            if (g_weather_ctrl.sim != sim) {
                g_weather_ctrl.sim = sim;
                g_weather_ctrl.native_temp.reset();
                g_weather_ctrl.native_rain.reset();
                g_weather_ctrl.native_snow.reset();
                forget_sim_game_feature_baselines_locked();
            }
            float temp_c = 0.0f;
            float rain_mm = 0.0f;
            float snow_m = 0.0f;
            bool w_cycle = false;
            bool w_precip = false;
            if (try_read_sim_field(bytes, g_layout.weather_temp_off, temp_c) &&
                try_read_sim_field(bytes, g_layout.weather_rain_off, rain_mm) &&
                try_read_sim_field(bytes, g_layout.weather_snow_off, snow_m) &&
                std::isfinite(temp_c) && std::isfinite(rain_mm) && std::isfinite(snow_m) &&
                read_sim_feature_flag(bytes, kFeatWeatherCycle, w_cycle) &&
                read_sim_feature_flag(bytes, kFeatWeatherPrecip, w_precip)) {
                auto* sim_mut = const_cast<uint8_t*>(bytes);
                if (!g_weather_ctrl.overrides.empty()) {
                    effective_weather = merge_weather_overrides_locked();
                }
                const auto& eff = effective_weather;
                sync_weather_field(sim_mut, g_layout.weather_temp_off, eff.has_temp, eff.temp_c,
                                   g_weather_ctrl.native_temp, temp_c);
                sync_weather_field(sim_mut, g_layout.weather_rain_off, eff.has_rain, eff.rain_mm_h,
                                   g_weather_ctrl.native_rain, rain_mm);
                sync_weather_field(sim_mut, g_layout.weather_snow_off, eff.has_snow, eff.snow_m_h,
                                   g_weather_ctrl.native_snow, snow_m);

                g_world_weather.valid = true;
                g_world_weather.temp_c = temp_c;
                g_world_weather.rain_mm_h = rain_mm;
                g_world_weather.snow_m_h = snow_m;
                g_world_weather.cycle = w_cycle;
                g_world_weather.precipitation = w_precip;
                g_world_weather.overridden = !g_weather_ctrl.overrides.empty();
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
        static bool s_logged_site_read_warn = false;
        static unsigned int s_unresolved_map_ticks = 0;
        if (g_layout.world_ready && (g_layout.verified_build || g_layout.full_build)) {
            std::string live_name;
            const bool name_ok = try_read_sim_string(bytes, g_layout.site_name_off, live_name);
            if (name_ok && (!live_name.empty() || g_map_bounds.valid)) {
                s_unresolved_map_ticks = 0;
                s_logged_site_read_warn = false;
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
                        log_line("INFO", "map_api: active site resolved (id=%s, name=%s)",
                                 g_map_current.id.c_str(), g_map_current.name.c_str());
                    } else if (g_active_sim_ptr != sim ||
                               g_map_current.id != next.id ||
                               g_map_current.name != next.name) {
                        MapCurrentSnapshot prev = g_map_current;
                        prev.loaded = false;
                        g_map_current = next;
                        clear_captured_map_textures_locked();
                        g_active_sim_ptr = sim;
                        g_vehicle_sim_ptr = nullptr;
                        g_drive_range_sample = {};
                        g_drive_range_override = {};
                        pending_events.emplace_back(MapLifecycleEvent::Unloading, prev);
                        pending_events.emplace_back(MapLifecycleEvent::Unloaded, prev);
                        pending_events.emplace_back(MapLifecycleEvent::Loaded, next);
                        log_line("INFO", "map_api: active site switched (id=%s, name=%s)",
                                 g_map_current.id.c_str(), g_map_current.name.c_str());
                    } else {
                        g_map_current.bounds = next.bounds;
                        if (g_map_current.resource.empty() && !next.resource.empty()) {
                            g_map_current.resource = next.resource;
                        }
                    }
                }
            } else if (!g_map_current.loaded && g_map_bounds.valid && !s_logged_site_read_warn) {
                ++s_unresolved_map_ticks;
                if (s_unresolved_map_ticks >= 60) {
                    s_logged_site_read_warn = true;
                    log_line("WARN",
                             "map_api: site name unreadable at Sim+0x%X (name_ok=%d); local gameplay APIs remain gated",
                             static_cast<unsigned int>(g_layout.site_name_off), name_ok ? 1 : 0);
                }
            }
        }

        // Sync reversible allowlisted gameplay feature flags on the simulation thread.
        if (g_layout.features_ready) {
            auto* sim_mut = const_cast<uint8_t*>(bytes);
            for (int f = 0; f < kGameFeatureCount; ++f) {
                if (!game_feature_supported_locked(f)) continue;
                if (kGameFeatureMeta[f].is_global) {
                    sync_global_feature_locked(f);
                    continue;
                }
                GameFeatureState& st = g_features[f];
                bool cur = false;
                if (!read_sim_feature_flag(bytes, f, cur)) continue;
                st.observed = true;
                const bool cycle = f == kFeatWeatherCycle;
                const bool precip = f == kFeatWeatherPrecip;
                st.weather_override = (cycle && effective_weather.has_cycle) ||
                                      (precip && effective_weather.has_precipitation);
                // Both Lua entry points use the same baseline for these flags.
                if (!st.overrides.empty() || st.weather_override) {
                    if (!st.has_saved_original) {
                        st.saved_original = cur;
                        st.has_saved_original = true;
                    }
                    const bool target = st.overrides.empty() ?
                        (cycle ? effective_weather.cycle : effective_weather.precipitation) :
                        st.overrides.back().second;
                    if (cur != target && write_sim_feature_flag(sim_mut, f, target)) {
                        cur = target;
                    }
                    st.pending_restore = false;
                } else if (st.has_saved_original) {
                    if (cur != st.saved_original && write_sim_feature_flag(sim_mut, f, st.saved_original)) {
                        cur = st.saved_original;
                    }
                    st.has_saved_original = false;
                    st.pending_restore = false;
                }
                st.live_value = cur;
                if (g_world_weather.valid && cycle) g_world_weather.cycle = cur;
                if (g_world_weather.valid && precip) g_world_weather.precipitation = cur;
            }
        }

        capture_local_context_locked(
            g_layout.full_build && g_map_current.loaded && g_active_sim_ptr == sim ? bytes : nullptr);

        // Snapshot all live vehicles & active player seat (verified build, simulation thread only).
        g_vehicles.clear();
        if (g_layout.vehicle_ready) {
            if (g_vehicle_sim_ptr != sim) {
                g_vehicle_ptr_to_id.clear();
                g_prev_vehicle_pos.clear();
                g_drive_range_override = {};
                clear_vehicle_drive_locked();
                g_vehicle_commands.clear();
                g_pending_seat_cmd = {};
                g_spawned_machines.clear();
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
                const size_t count = std::min<size_t>((vec_end - vec_begin) / sizeof(void*), kMaxTrackedMachines);
                const auto* ptr_array = reinterpret_cast<const void* const*>(vec_begin);
                if (count > 0 && memory_readable(ptr_array, count * sizeof(void*))) {
                    int32_t effective_active_idx = (player_mode == 2) ? active_idx : -1;
                    const bool seat_info_ready = g_layout.full_build &&
                        g_vehicle_seat_active.load(std::memory_order_acquire);
                    const auto& full_snap_profile = active_full_profile();
                    const void* const* meta_array = nullptr;
                    if (seat_info_ready && full_snap_profile.machine_meta_begin_off != 0) {
                        uintptr_t meta_begin = 0;
                        if (try_read_sim_field(bytes, full_snap_profile.machine_meta_begin_off, meta_begin) &&
                            meta_begin != 0 &&
                            memory_readable(reinterpret_cast<const void*>(meta_begin), count * sizeof(void*))) {
                            meta_array = reinterpret_cast<const void* const*>(meta_begin);
                        }
                    }
                    if (g_layout.full_build && effective_active_idx >= 0 &&
                        static_cast<size_t>(effective_active_idx) < count) {
                        const void* active_m = ptr_array[effective_active_idx];
                        uintptr_t act_vt = 0;
                        if (active_m && memory_readable(active_m, full_snap_profile.walker_seated_slot_off + sizeof(int32_t)) &&
                            try_read_sim_field(static_cast<const uint8_t*>(active_m), 0, act_vt) &&
                            act_vt == g_layout.module_base + full_snap_profile.walker_vtable_rva) {
                            int32_t seated_slot = -1;
                            if (try_read_sim_field(static_cast<const uint8_t*>(active_m),
                                                   full_snap_profile.walker_seated_slot_off, seated_slot) &&
                                seated_slot >= 0 && static_cast<size_t>(seated_slot) < count) {
                                effective_active_idx = seated_slot;
                            }
                        }
                    }
                    std::unordered_map<const void*, PrevVehiclePos> next_prev_pos;
                    std::unordered_map<const void*, uint32_t> next_id_map;
                    g_vehicles.reserve(count);

                    for (size_t i = 0; i < count; ++i) {
                        const void* m_ptr = ptr_array[i];
                        if (!m_ptr || !memory_readable(m_ptr, 0x30)) continue;
                        uintptr_t vtable_addr = 0;
                        std::memcpy(&vtable_addr, m_ptr, sizeof(vtable_addr));
                        if (!is_module_ptr(vtable_addr) ||
                            !memory_readable(reinterpret_cast<const void*>(vtable_addr),
                                             g_layout.machine_forward_slot + sizeof(uintptr_t))) {
                            continue;
                        }
                        const auto* vtable = reinterpret_cast<const uintptr_t*>(vtable_addr);
                        const uintptr_t pos_fn_addr = vtable[g_layout.machine_pos_slot / sizeof(uintptr_t)];
                        const uintptr_t fwd_fn_addr = vtable[g_layout.machine_forward_slot / sizeof(uintptr_t)];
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
                        vs.active = player_mode == 2 && effective_active_idx == static_cast<int32_t>(i) && vs.name != "walker";
                        if (seat_info_ready) {
                            if (vs.name == "walker" || vtable_addr == g_layout.module_base + full_snap_profile.walker_vtable_rva) {
                                vs.seat_count = 0;
                            } else {
                                const bool can_drive = vs.active ||
                                    reinterpret_cast<FullCanEnterMachineFn>(
                                        g_layout.module_base + full_snap_profile.can_enter_machine_rva)(sim, i);
                                int32_t passenger_seats = 0;
                                if (memory_readable(reinterpret_cast<const void*>(vtable_addr), 0x140 + sizeof(uintptr_t))) {
                                    const uintptr_t seat_fn_addr = vtable[0x140 / sizeof(uintptr_t)];
                                    if (is_module_ptr(seat_fn_addr)) {
                                        passenger_seats = std::clamp(
                                            reinterpret_cast<MachineSeatCountFn>(seat_fn_addr)(m_ptr), 0, 15);
                                    }
                                }
                                vs.seat_count = can_drive ? (1 + passenger_seats) : passenger_seats;
                                (void)meta_array;
                            }
                        }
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
                            const auto& full_profile = active_full_profile();
                            const auto& physics = g_vehicle_drive_sample;
                            if (physics.machine == m_ptr && !physics.traction) {
                                vs.has_physics = true;
                                vs.has_gear_ratios = physics.has_gears;
                                vs.stock_engine_torque = physics.stock.engine_torque;
                                vs.stock_engine_max_rpm = physics.stock.engine_max_rpm;
                                vs.idle_rpm = physics.idle_rpm;
                                vs.engine_torque = physics.effective.engine_torque;
                                vs.engine_max_rpm = physics.effective.engine_max_rpm;
                                vs.gear_ratio_scale = physics.effective.gear_ratio_scale;
                                try_read_sim_field(static_cast<const uint8_t*>(m_ptr), full_profile.drive_force_off, vs.drive_force);
                            } else if (physics.machine == m_ptr) {
                                vs.has_traction = true;
                                vs.stock_rimpull = physics.stock.rimpull;
                                vs.rimpull = physics.effective.rimpull;
                                vs.stock_engine_power = physics.stock.engine_power;
                                vs.engine_power = physics.effective.engine_power;
                                try_read_sim_field(static_cast<const uint8_t*>(m_ptr), full_profile.drive_force_off, vs.drive_force);
                            }
                            const auto& drive = g_layout.full_build ? full_profile.drive : kDemoDrive;
                            float rpm = -1.0f;
                            if (try_read_sim_field(static_cast<const uint8_t*>(m_ptr), drive.machine_rpm, rpm) &&
                                std::isfinite(rpm) && rpm >= 0.0f && rpm <= 100000.0f) {
                                vs.rpm = rpm;
                            }
                            const uintptr_t cfg_fn_addr = vtable[0x28 / sizeof(uintptr_t)];
                            if (is_module_ptr(cfg_fn_addr)) {
                                const void* cfg = reinterpret_cast<MachineDriveCfgFn>(cfg_fn_addr)(m_ptr);
                                if (cfg) {
                                    const auto* cfg_bytes = static_cast<const uint8_t*>(cfg);
                                    float max_rpm = 0.0f;
                                    float top_spd = 0.0f;
                                    uintptr_t rng_begin = 0;
                                    uintptr_t rng_end = 0;
                                    int32_t rng_idx = -1;
                                    if (try_read_sim_field(cfg_bytes, drive.max_rpm, max_rpm) &&
                                        std::isfinite(max_rpm) && max_rpm > 0.0f && max_rpm <= 100000.0f) {
                                        vs.rpm_max = max_rpm;
                                    }
                                    if (try_read_sim_field(cfg_bytes, drive.top_speed, top_spd) &&
                                        std::isfinite(top_spd) && top_spd > 0.0f && top_spd < 500.0f) {
                                        vs.has_drive_info = true;
                                        vs.top_speed = top_spd;
                                        if (g_layout.full_build && g_local_gameplay &&
                                            world_hud_vehicle_top_speed_available()) {
                                            const uintptr_t cfg_rva = cfg_fn_addr - g_layout.module_base;
                                            const bool hooked_wheel = world_hud_vehicle_physics_available() &&
                                                std::find(full_profile.wheel_drive_getters.begin(),
                                                          full_profile.wheel_drive_getters.end(), cfg_rva) !=
                                                    full_profile.wheel_drive_getters.end();
                                            const bool hooked_traction = world_hud_vehicle_traction_available() &&
                                                std::find(full_profile.traction_drive_getters.begin(),
                                                          full_profile.traction_drive_getters.end(), cfg_rva) !=
                                                    full_profile.traction_drive_getters.end();
                                            if (hooked_wheel || hooked_traction) {
                                                float effective = top_spd;
                                                if (g_vehicle_top_speed_sample.machine == m_ptr &&
                                                    g_vehicle_top_speed_sample.effective_top_speed > 0.0f) {
                                                    effective = g_vehicle_top_speed_sample.effective_top_speed;
                                                } else {
                                                    const float want = g_vehicle_drive_settings.top_speed;
                                                    if (g_vehicle_drive_owner_machine == m_ptr && std::isfinite(want) &&
                                                        want >= 0.5f * top_spd && want <= 1.5f * top_spd) {
                                                        effective = want;
                                                    }
                                                    g_vehicle_top_speed_sample = {m_ptr, top_spd, effective};
                                                }
                                                vs.has_top_speed = true;
                                                vs.stock_top_speed = top_spd;
                                                vs.top_speed = effective;
                                            }
                                        }
                                    }
                                    if (try_read_sim_field(cfg_bytes, drive.ranges_begin, rng_begin) &&
                                        try_read_sim_field(cfg_bytes, drive.ranges_end, rng_end) &&
                                        rng_begin != 0 && rng_end >= rng_begin &&
                                        ((rng_end - rng_begin) % sizeof(float) == 0)) {
                                        const size_t rcnt = (rng_end - rng_begin) / sizeof(float);
                                        if (rcnt > 0 && rcnt <= 32) {
                                            vs.has_drive_info = true;
                                            vs.range_count = static_cast<int32_t>(rcnt);
                                            if (drive.range_index != 0 &&
                                                try_read_sim_field(cfg_bytes, drive.range_index, rng_idx) &&
                                                rng_idx >= 0 && static_cast<size_t>(rng_idx) < rcnt) {
                                                vs.range = rng_idx + 1;
                                            } else if (g_layout.full_build && g_drive_range_sample.sim == sim &&
                                                       g_drive_range_sample.machine == m_ptr &&
                                                       g_drive_range_sample.range > 0 &&
                                                       g_drive_range_sample.range <= vs.range_count) {
                                                vs.range = g_drive_range_sample.range;
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        if (vs.has_physics) vs.rpm_max = vs.engine_max_rpm;

                        g_vehicles.push_back(std::move(vs));
                    }
                    g_vehicle_ptr_to_id = std::move(next_id_map);
                    g_prev_vehicle_pos = std::move(next_prev_pos);
                }
            }
        }

        if (g_drive_range_override.range != 0) {
            const auto id = g_vehicle_ptr_to_id.find(g_drive_range_override.machine);
            if (id == g_vehicle_ptr_to_id.end() || std::none_of(g_vehicles.begin(), g_vehicles.end(),
                [&id](const VehicleSnapshot& vehicle) { return vehicle.active && vehicle.id == id->second; })) {
                g_drive_range_override = {};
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
    g_hud_frame_seq.fetch_add(1, std::memory_order_acq_rel);
    if (view_w > 0.0f) g_view_w = view_w;
    if (view_h > 0.0f) g_view_h = view_h;
    g_native_windows_previous.store(g_native_windows_current.exchange(0, std::memory_order_acq_rel),
                                    std::memory_order_release);

    MapCurrentSnapshot unloaded_map{};
    bool had_active_map = false;

    if (!g_test_override_active) {
        const bool mm_seen = g_minimap_seen_this_frame.exchange(false, std::memory_order_acq_rel);
        const bool sm_seen = g_site_map_seen_this_frame.exchange(false, std::memory_order_acq_rel);
        g_minimap_visible_latched.store(in_menu ? false : mm_seen, std::memory_order_release);
        g_site_map_open_latched.store(in_menu ? false : sm_seen, std::memory_order_release);
        if (in_menu) {
            std::lock_guard<std::mutex> guard(g_world_mutex);
            g_local_gameplay = false;
            g_game_session = {};
            g_balance_valid = false;
            g_economy_stats_valid = false;
            g_player_fly = {};
            g_world_time.valid = false;
            g_world_weather.valid = false;
            g_weather_ctrl.sim = nullptr;
            g_weather_ctrl.has_saved_original = false;
            g_weather_ctrl.native_temp.reset();
            g_weather_ctrl.native_rain.reset();
            g_weather_ctrl.native_snow.reset();
            g_world_env.valid = false;
            g_env_ctrl.look = nullptr;
            g_env_ctrl.has_saved_original = false;
            g_env_ctrl.pending_restore = false;
            g_camera.valid = false;
            g_map_bounds.valid = false;
            g_vehicles.clear();
            g_vehicle_ptr_to_id.clear();
            g_prev_vehicle_pos.clear();
            g_vehicle_sim_ptr = nullptr;
            g_drive_range_sample = {};
            g_drive_range_override = {};
            clear_vehicle_drive_locked();
            g_vehicle_drive_sample = {};
            g_vehicle_top_speed_sample = {};
            g_vehicle_commands.clear();
            g_pending_seat_cmd = {};
            g_spawned_machines.clear();
            forget_sim_game_feature_baselines_locked();
            if (g_map_current.valid) {
                unloaded_map = g_map_current;
                unloaded_map.loaded = false;
                had_active_map = true;
                g_map_current = MapCurrentSnapshot{};
                clear_captured_map_textures_locked();
                g_active_sim_ptr = nullptr;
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
    tl_player_teleport_attempted = false;
    tl_live_sim_ptr = nullptr;
}

const char* resolve_vehicle_placement(VehicleSpawnPlacement& placement) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (placement.mode == VehicleSpawnPlacement::Mode::InFront) {
        auto player = std::find_if(g_vehicles.begin(), g_vehicles.end(),
            [](const VehicleSnapshot& vehicle) { return vehicle.active; });
        if (player == g_vehicles.end()) {
            player = std::find_if(g_vehicles.begin(), g_vehicles.end(),
                [](const VehicleSnapshot& vehicle) { return vehicle.name == "walker"; });
        }
        if (player == g_vehicles.end()) return "player_position_unavailable";
        const float length = std::hypot(player->dir_x, player->dir_z);
        if (!std::isfinite(length) || length < 0.01f) return "player_heading_unavailable";
        constexpr float distance = 6.0f;
        placement.x = static_cast<float>(player->pos_x + player->dir_x * (distance / length));
        placement.z = static_cast<float>(player->pos_z + player->dir_z * (distance / length));
    }
    if (!g_map_bounds.valid || !std::isfinite(placement.x) || !std::isfinite(placement.z) ||
        placement.x < g_map_bounds.min_x || placement.x >= g_map_bounds.max_x ||
        placement.z < g_map_bounds.min_z || placement.z >= g_map_bounds.max_z) {
        return "position_outside_map";
    }
    if (std::any_of(g_vehicles.begin(), g_vehicles.end(), [&](const VehicleSnapshot& vehicle) {
            return std::hypot(vehicle.pos_x - placement.x, vehicle.pos_z - placement.z) < 2.0;
        })) {
        return "position_occupied";
    }
    return nullptr;
}

void capture_vehicle_spawn_catalog(const void* sim) {
    if (!world_hud_vehicle_catalog_available() || g_ship_classes_ready.load(std::memory_order_acquire)) return;
    {
        std::lock_guard<std::mutex> guard(g_world_mutex);
        if (sim != g_vehicle_sim_ptr || !g_map_current.loaded || !g_local_gameplay) return;
    }

    // The game can load ship.toml on the first query. Resource callbacks can
    // call back into the SDK, so never hold the world mutex across this call.
    const auto contains = reinterpret_cast<FullShipClassFn>(
        g_layout.module_base + active_full_profile().ship_class_rva);
    std::array<bool, kSpawnClasses.size()> installed{};
    for (size_t i = 0; i < installed.size(); ++i) {
        const NativeCatalogKey key{std::strlen(kSpawnClasses[i]), kSpawnClasses[i]};
        installed[i] = contains(&key);
    }
    std::lock_guard<std::mutex> guard(g_world_mutex);
    g_ship_classes = installed;
    g_ship_classes_ready.store(true, std::memory_order_release);
}

const char* execute_seat_command_on_sim(void* sim, const PendingSeatCommand& cmd);

void world_hud_process_vehicle_commands(void* sim) {
    if (world_hud_vehicle_seat_available()) {
        PendingSeatCommand seat_cmd{};
        {
            std::lock_guard<std::mutex> guard(g_world_mutex);
            if (g_pending_seat_cmd.kind != PendingSeatCommand::Kind::None &&
                sim == g_vehicle_sim_ptr && g_map_current.loaded) {
                seat_cmd = g_pending_seat_cmd;
                g_pending_seat_cmd = {};
            }
        }
        if (seat_cmd.kind != PendingSeatCommand::Kind::None) {
            execute_seat_command_on_sim(sim, seat_cmd);
        }
    }
    if (!world_hud_vehicle_lifecycle_available()) return;
    capture_vehicle_spawn_catalog(sim);

    VehicleCommand command{};
    SpawnedMachine spawned{};
    {
        std::lock_guard<std::mutex> guard(g_world_mutex);
        if (sim != g_vehicle_sim_ptr || !g_map_current.loaded) return;
        const auto next = std::find_if(g_vehicle_commands.begin(), g_vehicle_commands.end(),
            [](const VehicleCommand& item) { return !item.status; });
        if (next == g_vehicle_commands.end()) return;
        command = *next;
        if (command.vehicle_id != 0) {
            const auto existing = g_spawned_machines.find(command.vehicle_id);
            if (existing != g_spawned_machines.end() && existing->second.owner == command.owner) {
                spawned = existing->second;
            }
        }
    }

    const auto& profile = active_full_profile();
    const auto* bytes = static_cast<const uint8_t*>(sim);
    uint8_t network_session = 1;
    uint8_t playing_take = 1;
    uint8_t restricted_mode = 1;
    if (!try_read_sim_field(bytes, profile.network_off, network_session) || network_session != 0 ||
        !try_read_sim_field(bytes, profile.replay_off, playing_take) || playing_take != 0 ||
        !try_read_sim_field(bytes, profile.restricted_off, restricted_mode) || restricted_mode != 0) {
        command.error = "local_gameplay_required";
    } else if (command.vehicle_id == 0) {
        uintptr_t begin = 0;
        uintptr_t end = 0;
        if (!try_read_sim_field(bytes, g_layout.machines_begin_off, begin) ||
            !try_read_sim_field(bytes, g_layout.machines_end_off, end) || !begin || end < begin ||
            end - begin >= kMaxTrackedMachines * sizeof(void*)) {
            command.error = "machine_roster_full";
        } else {
            const NativeStringView name{command.class_name.data(), command.class_name.size()};
            int32_t slot = -1;
            int32_t player_index = -1;
            const bool positioned = command.placement.mode != VehicleSpawnPlacement::Mode::Delivery;
            if (positioned) {
                if (!try_read_sim_field(bytes, profile.local_player_index_off, player_index) ||
                    player_index < 0 || player_index >= 8) {
                    command.error = "local_gameplay_required";
                } else {
                    command.error = resolve_vehicle_placement(command.placement);
                    if (!command.error) {
                        const auto place = reinterpret_cast<FullPlaceMachineFn>(
                            g_layout.module_base + profile.place_machine_rva);
                        slot = place(sim, &name, command.placement.x, command.placement.z, 0.0f);
                    }
                }
            } else {
                const auto spawn = reinterpret_cast<FullSpawnMachineFn>(
                    g_layout.module_base + profile.spawn_machine_rva);
                if (g_resolved_game_free) {
                    NativeDeliveryError native_error;
                    slot = spawn(sim, &name, &native_error.value, 0);
                    if (slot < 0) command.error = native_error.reason();
                } else {
                    slot = spawn(sim, &name, nullptr, 0);
                }
            }
            const void* machine = slot >= 0 ? full_machine_at(sim, static_cast<size_t>(slot)) : nullptr;
            if (!machine || static_cast<size_t>(slot) >= kMaxTrackedMachines) {
                if (!command.error) command.error = positioned ? "placement_rejected" : "delivery_rejected";
            } else {
                const auto get_companion = reinterpret_cast<FullMachineCompanionFn>(
                    g_layout.module_base + profile.machine_companion_rva);
                const int32_t companion_slot = get_companion(sim, static_cast<size_t>(slot));
                const void* companion = companion_slot >= 0
                    ? full_machine_at(sim, static_cast<size_t>(companion_slot)) : nullptr;
                {
                    std::lock_guard<std::mutex> guard(g_world_mutex);
                    const auto [it, inserted] = g_vehicle_ptr_to_id.try_emplace(machine, g_next_vehicle_id);
                    if (!inserted) {
                        command.error = "spawn_returned_existing_machine";
                    } else {
                        ++g_next_vehicle_id;
                        command.vehicle_id = it->second;
                        g_spawned_machines.emplace(it->second,
                            SpawnedMachine{machine, companion, static_cast<size_t>(slot), command.owner,
                                           command.class_name, positioned});
                    }
                }
                if (positioned && !command.error) {
                    // The save records this native owner. Restoring an ownerless placement as a
                    // delivery makes the engine reclaim it during its departed-player cleanup.
                    const auto assign_owner = reinterpret_cast<FullAssignMachineOwnerFn>(
                        g_layout.module_base + profile.assign_owner_rva);
                    assign_owner(sim, static_cast<size_t>(slot), player_index);
                }
            }
        }
    } else if (!spawned.machine || full_machine_at(sim, spawned.slot) != spawned.machine) {
        command.error = "vehicle_unavailable";
    } else {
        int32_t player_index = -1;
        const NativeStringView name{spawned.class_name.data(), spawned.class_name.size()};
        const auto find_slot = reinterpret_cast<FullFindSendBackSlotFn>(
            g_layout.module_base + profile.find_send_back_slot_rva);
        if (!try_read_sim_field(bytes, profile.local_player_index_off, player_index) || player_index < 0 ||
            (!spawned.positioned && find_slot(sim, player_index, &name) != static_cast<int32_t>(spawned.slot))) {
            command.error = "native_selection_mismatch";
        } else {
            const auto get_companion = reinterpret_cast<FullMachineCompanionFn>(
                g_layout.module_base + profile.machine_companion_rva);
            const int32_t companion_slot = get_companion(sim, spawned.slot);
            const void* companion = companion_slot >= 0
                ? full_machine_at(sim, static_cast<size_t>(companion_slot)) : nullptr;
            if (companion && companion != spawned.companion) {
                command.error = "attachment_changed";
            } else if (spawned.positioned) {
                const auto occupied = reinterpret_cast<FullMachineOccupiedFn>(
                    g_layout.module_base + profile.machine_occupied_rva);
                if (occupied(sim, spawned.slot) || (companion && occupied(sim, static_cast<size_t>(companion_slot)))) {
                    command.error = "vehicle_occupied";
                } else {
                    // The game's delivery return requires a delivery entry. Placed machines use
                    // the engine's exact-slot removal path, which also handles non-delivery bodies.
                    if (companion) full_remove_machine_detour(sim, static_cast<size_t>(companion_slot));
                    if (full_machine_at(sim, spawned.slot) == spawned.machine) {
                        full_remove_machine_detour(sim, spawned.slot);
                    }
                    if (full_machine_at(sim, spawned.slot) == spawned.machine ||
                        (companion && full_machine_at(sim, static_cast<size_t>(companion_slot)) == companion)) {
                        command.error = "return_rejected";
                    }
                }
            } else {
                const auto send_back = reinterpret_cast<FullSendMachineBackFn>(
                    g_layout.module_base + profile.send_back_rva);
                const int32_t slot = send_back(sim, &name, nullptr);
                if (slot != static_cast<int32_t>(spawned.slot) ||
                    full_machine_at(sim, spawned.slot) == spawned.machine) {
                    command.error = "return_rejected";
                }
            }
        }
    }

    if (command.error) {
        log_line("INFO", "Vehicle request %u failed: %s", command.request_id, command.error);
    }
    std::lock_guard<std::mutex> guard(g_world_mutex);
    const auto result = std::find_if(g_vehicle_commands.begin(), g_vehicle_commands.end(),
        [&command](const VehicleCommand& item) { return item.request_id == command.request_id; });
    if (result != g_vehicle_commands.end()) {
        result->vehicle_id = command.vehicle_id;
        result->error = command.error;
        result->status = command.error ? "failed" : "done";
    }
}

bool world_hud_player_teleport_available() {
    return g_world_api_active.load(std::memory_order_acquire) &&
        g_player_teleport_active.load(std::memory_order_acquire);
}

bool world_hud_vehicle_teleport_available() {
    return world_hud_player_teleport_available();
}

bool world_hud_vehicle_seat_available() {
    return g_layout.full_build && g_vehicle_seat_active.load(std::memory_order_acquire);
}

const char* world_hud_enter_vehicle(uint32_t id, int32_t seat_index, bool instant_camera) {
    if (!world_hud_vehicle_seat_available()) return "unsupported_build";
    if (id == 0) return "vehicle_not_found";
    {
        std::lock_guard<std::mutex> guard(g_world_mutex);
        if (!g_local_gameplay || !g_map_current.loaded) return "local_gameplay_required";
        const auto snapshot = std::find_if(g_vehicles.begin(), g_vehicles.end(),
            [id](const VehicleSnapshot& vehicle) { return vehicle.id == id; });
        if (snapshot == g_vehicles.end()) return "vehicle_not_found";
        if (snapshot->name == "walker") return "invalid_vehicle";
        if (snapshot->seat_count == 0) return "not_drivable";
        if (!tl_live_sim_ptr) {
            g_pending_seat_cmd = {
                PendingSeatCommand::Kind::Enter, id, std::clamp(seat_index, 0, 15), instant_camera};
            return nullptr;
        }
    }
    return execute_seat_command_on_sim(
        const_cast<void*>(tl_live_sim_ptr),
        {PendingSeatCommand::Kind::Enter, id, std::clamp(seat_index, 0, 15), instant_camera});
}

const char* world_hud_exit_vehicle() {
    if (!world_hud_vehicle_seat_available()) return "unsupported_build";
    {
        std::lock_guard<std::mutex> guard(g_world_mutex);
        if (!g_local_gameplay || !g_map_current.loaded) return "local_gameplay_required";
        if (!tl_live_sim_ptr) {
            g_pending_seat_cmd = {PendingSeatCommand::Kind::Exit, 0, 0};
            return nullptr;
        }
    }
    return execute_seat_command_on_sim(
        const_cast<void*>(tl_live_sim_ptr),
        {PendingSeatCommand::Kind::Exit, 0, 0});
}

bool world_hud_player_fly_available() {
    return g_world_api_active.load(std::memory_order_acquire) &&
        g_player_fly_active.load(std::memory_order_acquire);
}

bool world_hud_vehicle_model_paint_available() {
    return g_world_api_active.load(std::memory_order_acquire) && static_cast<bool>(g_vehicle_paint_backend);
}

bool world_hud_vehicle_model_paint_profile_available() {
    return world_hud_vehicle_model_paint_available() && g_vehicle_paint_backend.profile_supported;
}

const char* world_hud_set_vehicle_model_paint(std::string_view model, std::string_view part,
                                              const std::array<float, 3>& rgb, bool save_in_profile) {
    if (!world_hud_vehicle_model_paint_available()) return "unsupported_build";
    if (!tl_live_sim_ptr) return "tick_required";
    {
        std::lock_guard<std::mutex> guard(g_world_mutex);
        if (!g_local_gameplay || !g_map_current.loaded || tl_live_sim_ptr != g_active_sim_ptr) {
            return "local_gameplay_required";
        }
    }
    return apply_vehicle_model_paint(g_vehicle_paint_backend, const_cast<void*>(tl_live_sim_ptr),
                                     model, part, rgb, save_in_profile);
}

namespace {

bool is_current_process_foreground() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

const char* relocate_machine_slot_checked(void* sim, size_t slot, const void* machine_ptr,
                                          float x, float z, float yaw, const char*& detail) {
    const auto& profile = active_full_profile();
    const auto base = g_layout.module_base;
    const auto get_footprint = reinterpret_cast<FullTeleportFootprintFn>(base + profile.teleport_footprint_rva);
    const auto is_clear = reinterpret_cast<FullTeleportClearanceFn>(base + profile.teleport_clearance_rva);
    TeleportFootprintGuard guard;
    auto& footprint = guard.footprint;
    tl_player_teleport_attempted = true;
    // Use the game's current body footprint. The dry-ground mode checks map
    // edges, slope, water, and solid-body overlap in the physics world.
    if (!get_footprint(sim, slot, true, &footprint)) return "destination_blocked";
    const auto body_begin = reinterpret_cast<uintptr_t>(footprint.body_begin);
    const auto body_end = reinterpret_cast<uintptr_t>(footprint.body_end);
    const auto body_cap = reinterpret_cast<uintptr_t>(footprint.body_capacity);
    if (body_begin >= body_end || body_end > body_cap ||
        body_end - body_begin > 4096 * sizeof(uint32_t) || (body_end - body_begin) % sizeof(uint32_t) ||
        !memory_readable(footprint.body_begin, body_end - body_begin) ||
        !std::all_of(footprint.geometry.begin(), footprint.geometry.end(), [](float v) { return std::isfinite(v); })) {
        return "destination_blocked";
    }
    const char* native_reason = nullptr;
    if (!is_clear(sim, &footprint, x, z, yaw, true, &native_reason)) {
        // Compare known strings by address, without reading an unrecognized pointer.
        const auto address = reinterpret_cast<uintptr_t>(native_reason);
        if (address == base + profile.reason_map_edge_rva) detail = "map_edge";
        else if (address == base + profile.reason_water_rva) detail = "water";
        else if (address == base + profile.reason_slope_rva) detail = "slope";
        else if (address == base + profile.reason_solid_rva) detail = "solid";
        return "destination_blocked";
    }

    const auto relocate = reinterpret_cast<FullTeleportMachineFn>(base + profile.teleport_machine_rva);
    relocate(sim, slot, x, z, yaw, nullptr);
    {
        std::lock_guard<std::mutex> snapshot_guard(g_world_mutex);
        g_prev_vehicle_pos.erase(machine_ptr);
    }
    return nullptr;
}

bool check_live_local_gameplay_flags(const uint8_t* bytes, const FullWorldBuildProfile& profile) {
    uint8_t network = 1, replay = 1, restricted = 1, recording = 1;
    return try_read_sim_field(bytes, profile.network_off, network) && !network &&
        try_read_sim_field(bytes, profile.replay_off, replay) && !replay &&
        try_read_sim_field(bytes, profile.restricted_off, restricted) && !restricted &&
        try_read_sim_field(bytes, profile.recording_off, recording) && !recording;
}

} // namespace

const char* execute_seat_command_on_sim(void* sim, const PendingSeatCommand& cmd) {
    if (!sim || !world_hud_vehicle_seat_available()) return "unsupported_build";
    const auto& profile = active_full_profile();
    const auto* bytes = static_cast<const uint8_t*>(sim);
    if (!check_live_local_gameplay_flags(bytes, profile)) {
        return "local_gameplay_required";
    }
    if (world_hud_player_fly_available()) {
        PlayerFlySnapshot fly{};
        if (world_hud_get_player_fly(fly) && fly.active) {
            world_hud_set_player_fly(false, false, false, false, 0.0f);
        }
    }
    if (cmd.kind == PendingSeatCommand::Kind::Exit) {
        int32_t active_idx = -1;
        int32_t player_mode = 0;
        bool driving_machine = false;
        if (try_read_sim_field(bytes, g_layout.player_mode_off, player_mode) && player_mode == 2 &&
            try_read_sim_field(bytes, g_layout.active_machine_idx_off, active_idx) && active_idx >= 0) {
            const void* act_m = full_machine_at(sim, static_cast<size_t>(active_idx));
            uintptr_t act_vt = 0;
            if (act_m && try_read_sim_field(static_cast<const uint8_t*>(act_m), 0, act_vt) &&
                act_vt != g_layout.module_base + profile.walker_vtable_rva) {
                driving_machine = true;
            }
        }
        if (driving_machine) {
            reinterpret_cast<FullExitToWalkerFn>(g_layout.module_base + profile.exit_to_walker_rva)(sim);
        } else {
            reinterpret_cast<FullExitSeatFn>(g_layout.module_base + profile.exit_seat_rva)(sim, 0);
        }
        return nullptr;
    }
    if (cmd.kind != PendingSeatCommand::Kind::Enter || cmd.vehicle_id == 0) {
        return "vehicle_not_found";
    }
    const void* target_machine = nullptr;
    {
        std::lock_guard<std::mutex> guard(g_world_mutex);
        if (!g_local_gameplay || !g_map_current.loaded || sim != g_active_sim_ptr ||
            sim != g_vehicle_sim_ptr) {
            return "local_gameplay_required";
        }
        const auto snapshot = std::find_if(g_vehicles.begin(), g_vehicles.end(),
            [&](const VehicleSnapshot& vehicle) { return vehicle.id == cmd.vehicle_id; });
        if (snapshot == g_vehicles.end()) return "vehicle_not_found";
        if (snapshot->name == "walker") return "invalid_vehicle";
        if (snapshot->seat_count == 0) return "not_drivable";
        for (const auto& entry : g_vehicle_ptr_to_id) {
            if (entry.second == cmd.vehicle_id) {
                target_machine = entry.first;
                break;
            }
        }
    }
    if (!target_machine) return "vehicle_not_found";

    const void* const* machines_begin = nullptr;
    const void* const* machines_end = nullptr;
    if (!try_read_sim_field(bytes, g_layout.machines_begin_off, machines_begin) ||
        !try_read_sim_field(bytes, g_layout.machines_end_off, machines_end) ||
        !machines_begin || machines_end <= machines_begin) {
        return "vehicle_not_found";
    }
    const size_t count = std::min<size_t>(static_cast<size_t>(machines_end - machines_begin), kMaxTrackedMachines);
    size_t target_slot = kMaxTrackedMachines;
    for (size_t i = 0; i < count; ++i) {
        if (full_machine_at(sim, i) == target_machine) {
            target_slot = i;
            break;
        }
    }
    if (target_slot >= count) return "vehicle_not_found";

    if (cmd.seat_index <= 0) {
        reinterpret_cast<FullEnterMachineFn>(g_layout.module_base + profile.enter_machine_rva)(
            sim, target_slot);
    } else {
        reinterpret_cast<FullEnterSeatFn>(g_layout.module_base + profile.enter_seat_rva)(
            sim, target_slot, std::clamp(cmd.seat_index - 1, 0, 15));
    }
    if (cmd.instant_camera && g_cam_reset_active.load(std::memory_order_acquire) &&
        profile.cam_reset_off != 0) {
        auto* sim_bytes = static_cast<uint8_t*>(sim);
        if (memory_writable(sim_bytes + profile.cam_reset_off, 1)) {
            sim_bytes[profile.cam_reset_off] = 1;
        }
    }
    return nullptr;
}

const char* world_hud_teleport_local_player(float x, float z, bool has_yaw, float req_yaw,
                                            bool with_vehicle, const char*& detail) {
    detail = nullptr;
    if (!world_hud_player_teleport_available()) return "unsupported_build";
    if (!tl_live_sim_ptr) return "tick_required";
    if (!std::isfinite(x) || !std::isfinite(z) || (has_yaw && !std::isfinite(req_yaw))) return "invalid_position";
    if (tl_player_teleport_attempted) return "tick_limit";

    const auto& profile = active_full_profile();
    auto* sim = const_cast<void*>(tl_live_sim_ptr);
    const auto* bytes = static_cast<const uint8_t*>(sim);
    if (!check_live_local_gameplay_flags(bytes, profile)) {
        return "local_gameplay_required";
    }

    // The machine roster includes a dedicated walker for each player.
    // The game uses mode 2 on foot with the walker as the active slot, or
    // seats the walker into a vehicle slot when driving.
    size_t first_walker = 0;
    int32_t player_index = -1, active_slot = -1, mode = 0;
    if (!try_read_sim_field(bytes, profile.first_walker_off, first_walker) || first_walker >= kMaxTrackedMachines ||
        !try_read_sim_field(bytes, profile.local_player_index_off, player_index) || player_index < 0 ||
        static_cast<size_t>(player_index) >= kMaxTrackedMachines - first_walker ||
        !try_read_sim_field(bytes, g_layout.active_machine_idx_off, active_slot) ||
        !try_read_sim_field(bytes, g_layout.player_mode_off, mode)) {
        return "player_position_unavailable";
    }
    const size_t walker_slot = first_walker + static_cast<size_t>(player_index);
    const void* walker = full_machine_at(sim, walker_slot);
    const uint8_t* owners = nullptr;
    int32_t owner = -1, seated_slot = -1;
    uintptr_t walker_vtable = 0;
    uint32_t body_id = UINT32_MAX;
    const auto* walker_bytes = static_cast<const uint8_t*>(walker);
    if (!walker ||
        !try_read_sim_field(bytes, profile.owners_off, owners) || !owners ||
        !try_read_sim_field(owners, static_cast<uint32_t>(walker_slot * sizeof(owner)), owner) || owner != player_index ||
        !memory_writable(walker, profile.walker_seated_slot_off + sizeof(seated_slot)) ||
        !try_read_sim_field(walker_bytes, 0, walker_vtable) ||
        walker_vtable != g_layout.module_base + profile.walker_vtable_rva ||
        !try_read_sim_field(walker_bytes, profile.walker_body_id_off, body_id) || body_id == UINT32_MAX ||
        !try_read_sim_field(walker_bytes, profile.walker_seated_slot_off, seated_slot)) {
        return "player_position_unavailable";
    }

    const bool on_foot = (mode == 2 && active_slot >= 0 &&
        static_cast<size_t>(active_slot) == walker_slot && seated_slot < 0);
    if (!on_foot && !with_vehicle) return "on_foot_required";

    size_t target_slot = walker_slot;
    const void* target_machine = walker;
    if (!on_foot) {
        if (seated_slot >= 0) target_slot = static_cast<size_t>(seated_slot);
        else if (active_slot >= 0) target_slot = static_cast<size_t>(active_slot);
        else return "vehicle_not_found";
        if (target_slot == walker_slot) return "on_foot_required";
        target_machine = full_machine_at(sim, target_slot);
        if (!target_machine) return "vehicle_not_found";
    }

    float yaw = req_yaw;
    {
        std::lock_guard<std::mutex> guard(g_world_mutex);
        if (!g_local_gameplay || !g_map_current.loaded || sim != g_active_sim_ptr ||
            sim != g_vehicle_sim_ptr) return "local_gameplay_required";
        const auto id = g_vehicle_ptr_to_id.find(target_machine);
        if (id == g_vehicle_ptr_to_id.end()) {
            return on_foot ? "player_position_unavailable" : "vehicle_not_found";
        }
        const auto snapshot = std::find_if(g_vehicles.begin(), g_vehicles.end(), [&id, on_foot](const auto& vehicle) {
            return vehicle.id == id->second && (on_foot ? vehicle.name == "walker" : vehicle.name != "walker");
        });
        if (snapshot == g_vehicles.end() || (!has_yaw && !std::isfinite(snapshot->yaw))) {
            return on_foot ? "player_position_unavailable" : "vehicle_not_found";
        }
        if (!g_map_bounds.valid || x < g_map_bounds.min_x || x >= g_map_bounds.max_x ||
            z < g_map_bounds.min_z || z >= g_map_bounds.max_z) return "position_outside_map";
        if (!has_yaw) yaw = static_cast<float>(snapshot->yaw);
    }

    const char* err = relocate_machine_slot_checked(sim, target_slot, target_machine, x, z, yaw, detail);
    if (!err && on_foot) {
        std::lock_guard<std::mutex> guard(g_world_mutex);
        if (g_player_fly.active) {
            g_player_fly.initialized = false;
        }
    }
    return err;
}

const char* world_hud_teleport_vehicle(uint32_t id, float x, float z, bool has_yaw, float req_yaw,
                                       const char*& detail) {
    detail = nullptr;
    if (!world_hud_vehicle_teleport_available()) return "unsupported_build";
    if (!tl_live_sim_ptr) return "tick_required";
    if (id == 0) return "vehicle_not_found";
    if (!std::isfinite(x) || !std::isfinite(z) || (has_yaw && !std::isfinite(req_yaw))) return "invalid_position";
    if (tl_player_teleport_attempted) return "tick_limit";

    const auto& profile = active_full_profile();
    auto* sim = const_cast<void*>(tl_live_sim_ptr);
    const auto* bytes = static_cast<const uint8_t*>(sim);
    if (!check_live_local_gameplay_flags(bytes, profile)) {
        return "local_gameplay_required";
    }

    const void* target_machine = nullptr;
    float yaw = req_yaw;
    {
        std::lock_guard<std::mutex> guard(g_world_mutex);
        if (!g_local_gameplay || !g_map_current.loaded || sim != g_active_sim_ptr ||
            sim != g_vehicle_sim_ptr) return "local_gameplay_required";
        if (!g_map_bounds.valid || x < g_map_bounds.min_x || x >= g_map_bounds.max_x ||
            z < g_map_bounds.min_z || z >= g_map_bounds.max_z) return "position_outside_map";
        const auto snapshot = std::find_if(g_vehicles.begin(), g_vehicles.end(), [id](const auto& vehicle) {
            return vehicle.id == id;
        });
        if (snapshot == g_vehicles.end()) return "vehicle_not_found";
        if (snapshot->name == "walker") return "invalid_vehicle";
        if (!has_yaw) {
            if (!std::isfinite(snapshot->yaw)) return "vehicle_not_found";
            yaw = static_cast<float>(snapshot->yaw);
        }
        for (const auto& entry : g_vehicle_ptr_to_id) {
            if (entry.second == id) {
                target_machine = entry.first;
                break;
            }
        }
    }
    if (!target_machine) return "vehicle_not_found";

    const void* const* machines_begin = nullptr;
    const void* const* machines_end = nullptr;
    if (!try_read_sim_field(bytes, g_layout.machines_begin_off, machines_begin) ||
        !try_read_sim_field(bytes, g_layout.machines_end_off, machines_end) ||
        !machines_begin || machines_end <= machines_begin) {
        return "vehicle_not_found";
    }
    const size_t count = std::min<size_t>(static_cast<size_t>(machines_end - machines_begin), kMaxTrackedMachines);
    size_t target_slot = kMaxTrackedMachines;
    for (size_t i = 0; i < count; ++i) {
        if (full_machine_at(sim, i) == target_machine) {
            target_slot = i;
            break;
        }
    }
    if (target_slot >= count) return "vehicle_not_found";

    return relocate_machine_slot_checked(sim, target_slot, target_machine, x, z, yaw, detail);
}

bool world_hud_get_player_fly(PlayerFlySnapshot& out) {
    if (!world_hud_player_fly_available()) return false;
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (!g_local_gameplay || !g_map_current.loaded) return false;
    out.active = g_player_fly.active;
    out.noclip = g_player_fly.noclip;
    out.speed = g_player_fly.speed;
    if (g_player_fly.active && g_player_fly.initialized) {
        out.pos_x = g_player_fly.pos_x;
        out.pos_y = g_player_fly.pos_y;
        out.pos_z = g_player_fly.pos_z;
    } else {
        for (const auto& v : g_vehicles) {
            if (v.name == "walker") {
                out.pos_x = v.pos_x;
                out.pos_y = v.pos_y;
                out.pos_z = v.pos_z;
                break;
            }
        }
    }
    return true;
}

const char* world_hud_set_player_fly(bool enabled, bool has_noclip, bool noclip,
                                     bool has_speed, float speed) {
    if (!world_hud_player_fly_available()) return "unsupported_build";
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (!g_local_gameplay || !g_map_current.loaded) return "local_gameplay_required";
    if (has_speed) {
        if (!std::isfinite(speed)) return "invalid_speed";
        g_player_fly.speed = clamp_f(speed, 2.0f, 120.0f);
    }
    if (has_noclip) {
        g_player_fly.noclip = noclip;
    }
    if (enabled) {
        for (const auto& v : g_vehicles) {
            if (v.active && v.name != "walker") {
                return "on_foot_required";
            }
        }
        if (!g_player_fly.active) {
            g_player_fly.initialized = false;
        }
        g_player_fly.active = true;
        g_player_fly.pending_disable = false;
    } else {
        const bool needs_cleanup = g_player_fly.active || g_player_fly.body_disabled;
        g_player_fly.active = false;
        g_player_fly.pending_disable = needs_cleanup;
    }
    return nullptr;
}

void world_hud_clear_player_fly() {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    const bool needs_cleanup = g_player_fly.active || g_player_fly.body_disabled;
    g_player_fly.active = false;
    g_player_fly.pending_disable = needs_cleanup;
}

void world_hud_step_player_fly(void* sim, float dt) {
    if (!sim || !world_hud_player_fly_available()) return;

    PlayerFlyState state{};
    CameraSnapshot cam{};
    MapBoundsSnapshot bounds{};
    bool local_ok = false;
    {
        std::lock_guard<std::mutex> guard(g_world_mutex);
        if (!g_player_fly.active && !g_player_fly.pending_disable && !g_player_fly.body_disabled) {
            return;
        }
        state = g_player_fly;
        cam = g_camera;
        bounds = g_map_bounds;
        local_ok = g_local_gameplay && g_map_current.loaded && sim == g_active_sim_ptr;
    }

    const auto& profile = active_full_profile();
    const auto* bytes = static_cast<const uint8_t*>(sim);
    const auto base = g_layout.module_base;
    const auto set_body_enabled = reinterpret_cast<FullSetBodyEnabledFn>(base + profile.set_body_enabled_rva);
    const auto relocate_3d = reinterpret_cast<FullTeleportMachine3dFn>(base + profile.teleport_machine_3d_rva);

    if (!local_ok || !check_live_local_gameplay_flags(bytes, profile)) {
        std::lock_guard<std::mutex> guard(g_world_mutex);
        g_player_fly = {};
        return;
    }

    size_t first_walker = 0;
    int32_t player_index = -1, active_slot = -1, mode = 0;
    if (!try_read_sim_field(bytes, profile.first_walker_off, first_walker) || first_walker >= kMaxTrackedMachines ||
        !try_read_sim_field(bytes, profile.local_player_index_off, player_index) || player_index < 0 ||
        static_cast<size_t>(player_index) >= kMaxTrackedMachines - first_walker ||
        !try_read_sim_field(bytes, g_layout.active_machine_idx_off, active_slot) ||
        !try_read_sim_field(bytes, g_layout.player_mode_off, mode)) {
        std::lock_guard<std::mutex> guard(g_world_mutex);
        g_player_fly = {};
        return;
    }

    const size_t walker_slot = first_walker + static_cast<size_t>(player_index);
    const void* walker = full_machine_at(sim, walker_slot);
    uintptr_t walker_vtable = 0;
    uint32_t body_id = UINT32_MAX;
    int32_t seated_slot = -1;
    const auto* walker_bytes = static_cast<const uint8_t*>(walker);
    if (!walker ||
        !memory_writable(walker, profile.walker_seated_slot_off + sizeof(seated_slot)) ||
        !try_read_sim_field(walker_bytes, 0, walker_vtable) ||
        walker_vtable != base + profile.walker_vtable_rva ||
        !try_read_sim_field(walker_bytes, profile.walker_body_id_off, body_id) || body_id == UINT32_MAX ||
        !try_read_sim_field(walker_bytes, profile.walker_seated_slot_off, seated_slot)) {
        std::lock_guard<std::mutex> guard(g_world_mutex);
        g_player_fly = {};
        return;
    }

    const bool on_foot = (mode == 2 && active_slot >= 0 &&
        static_cast<size_t>(active_slot) == walker_slot && seated_slot < 0);
    const bool sim_changed = state.sim_ptr != nullptr && state.sim_ptr != sim;
    void* physics_world = const_cast<uint8_t*>(bytes + profile.physics_world_off);

    float current_yaw = 0.0f;
    if (!try_read_sim_field(walker_bytes, profile.walker_yaw_off, current_yaw) || !std::isfinite(current_yaw)) {
        current_yaw = cam.valid ? cam.yaw : 0.0f;
    }

    if (!state.active || state.pending_disable || !on_foot || sim_changed) {
        if (state.body_disabled && !sim_changed && seated_slot < 0) {
            set_body_enabled(physics_world, body_id, true);
            if (on_foot && state.initialized) {
                float ground_y = 0.0f;
                if (world_hud_query_height_at(static_cast<float>(state.pos_x), static_cast<float>(state.pos_z), ground_y) &&
                    std::isfinite(ground_y) && state.pos_y < static_cast<double>(ground_y) + 0.15) {
                    alignas(32) double safe_pos[4] = {
                        state.pos_x, static_cast<double>(ground_y) + 0.25, state.pos_z, state.pos_z
                    };
                    relocate_3d(sim, walker_slot, safe_pos, current_yaw, nullptr);
                }
            }
        }
        std::lock_guard<std::mutex> guard(g_world_mutex);
        g_player_fly.active = false;
        g_player_fly.initialized = false;
        g_player_fly.body_disabled = false;
        g_player_fly.pending_disable = false;
        g_player_fly.sim_ptr = nullptr;
        g_player_fly.body_id = UINT32_MAX;
        g_prev_vehicle_pos.erase(walker);
        return;
    }

    if (!state.initialized) {
        bool found_pos = false;
        {
            std::lock_guard<std::mutex> guard(g_world_mutex);
            const auto id_it = g_vehicle_ptr_to_id.find(walker);
            if (id_it != g_vehicle_ptr_to_id.end()) {
                for (const auto& v : g_vehicles) {
                    if (v.id == id_it->second) {
                        state.pos_x = v.pos_x;
                        state.pos_y = v.pos_y;
                        state.pos_z = v.pos_z;
                        found_pos = std::isfinite(state.pos_x) && std::isfinite(state.pos_y) && std::isfinite(state.pos_z);
                        break;
                    }
                }
            }
        }
        if (!found_pos) return;
        state.initialized = true;
        state.sim_ptr = sim;
        state.walker_slot = walker_slot;
        state.body_id = body_id;
    }

    if (!state.body_disabled) {
        set_body_enabled(physics_world, body_id, false);
        state.body_disabled = true;
    }

    const float step_dt = clamp_f(dt, 0.001f, 0.1f);
    double mx = 0.0, my = 0.0, mz = 0.0;
    float boost = 1.0f;
    if (is_current_process_foreground()) {
        const auto key_down = [](int vk) -> bool { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
        const float move_fwd = (key_down('W') ? 1.0f : 0.0f) - (key_down('S') ? 1.0f : 0.0f);
        const float move_right = (key_down('D') ? 1.0f : 0.0f) - (key_down('A') ? 1.0f : 0.0f);
        const float move_up = (key_down(VK_SPACE) ? 1.0f : 0.0f) -
            ((key_down(VK_CONTROL) || key_down('C')) ? 1.0f : 0.0f);
        if (key_down(VK_SHIFT)) boost = 2.5f;

        const float look_yaw = cam.valid ? cam.yaw : current_yaw;
        const double fwd_x = cam.valid ? static_cast<double>(cam.dir_x) : static_cast<double>(std::sin(look_yaw));
        const double fwd_y = cam.valid ? static_cast<double>(cam.dir_y) : 0.0;
        const double fwd_z = cam.valid ? static_cast<double>(cam.dir_z) : static_cast<double>(-std::cos(look_yaw));
        const double right_x = static_cast<double>(std::cos(look_yaw));
        const double right_z = static_cast<double>(std::sin(look_yaw));

        mx = fwd_x * move_fwd + right_x * move_right;
        my = fwd_y * move_fwd + static_cast<double>(move_up);
        mz = fwd_z * move_fwd + right_z * move_right;
        const double len = std::sqrt(mx * mx + my * my + mz * mz);
        if (len > 1e-4) {
            const double dist = static_cast<double>(state.speed * boost * step_dt);
            mx = (mx / len) * dist;
            my = (my / len) * dist;
            mz = (mz / len) * dist;
        } else {
            mx = my = mz = 0.0;
        }
    }

    state.pos_x += mx;
    state.pos_y += my;
    state.pos_z += mz;
    if (bounds.valid) {
        const double pad = 1.0;
        if (bounds.max_x - bounds.min_x > 2.0 * pad) {
            state.pos_x = std::clamp(state.pos_x, static_cast<double>(bounds.min_x) + pad,
                                     static_cast<double>(bounds.max_x) - pad);
        }
        if (bounds.max_z - bounds.min_z > 2.0 * pad) {
            state.pos_z = std::clamp(state.pos_z, static_cast<double>(bounds.min_z) + pad,
                                     static_cast<double>(bounds.max_z) - pad);
        }
    }
    float ground_y = 0.0f;
    if (world_hud_query_height_at(static_cast<float>(state.pos_x), static_cast<float>(state.pos_z), ground_y) &&
        std::isfinite(ground_y)) {
        const double min_y = state.noclip ? static_cast<double>(ground_y) - 30.0
                                          : static_cast<double>(ground_y) + 0.15;
        const double max_y = static_cast<double>(ground_y) + 400.0;
        state.pos_y = std::clamp(state.pos_y, min_y, max_y);
    }

    alignas(32) double pos4[4] = {state.pos_x, state.pos_y, state.pos_z, state.pos_z};
    relocate_3d(sim, walker_slot, pos4, current_yaw, nullptr);

    std::lock_guard<std::mutex> guard(g_world_mutex);
    g_player_fly.initialized = state.initialized;
    g_player_fly.body_disabled = state.body_disabled;
    g_player_fly.pos_x = state.pos_x;
    g_player_fly.pos_y = state.pos_y;
    g_player_fly.pos_z = state.pos_z;
    g_player_fly.sim_ptr = state.sim_ptr;
    g_player_fly.walker_slot = state.walker_slot;
    g_player_fly.body_id = state.body_id;
    g_prev_vehicle_pos.erase(walker);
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

bool world_hud_set_weather_override(const std::wstring& mod_id, const WorldWeatherOverride& ov) {
    if (!g_weather_control_active.load(std::memory_order_acquire) && !g_test_override_active) {
        return false;
    }
    std::lock_guard<std::mutex> guard(g_world_mutex);
    WorldWeatherOverride clamped{};
    if (ov.has_temp) { clamped.has_temp = true; clamped.temp_c = clamp_f(ov.temp_c, -50.0f, 60.0f); }
    if (ov.has_rain) { clamped.has_rain = true; clamped.rain_mm_h = clamp_f(ov.rain_mm_h, 0.0f, 200.0f); }
    if (ov.has_snow) { clamped.has_snow = true; clamped.snow_m_h = clamp_f(ov.snow_m_h, 0.0f, 5.0f); }
    if (ov.has_cycle) { clamped.has_cycle = true; clamped.cycle = ov.cycle; }
    if (ov.has_precipitation) { clamped.has_precipitation = true; clamped.precipitation = ov.precipitation; }

    bool updated = false;
    for (auto& entry : g_weather_ctrl.overrides) {
        if (entry.first == mod_id) {
            entry.second = clamped;
            updated = true;
            break;
        }
    }
    if (!updated) {
        g_weather_ctrl.overrides.emplace_back(mod_id, clamped);
    }
    if (g_test_override_active && g_world_weather.valid) {
        if (!g_weather_ctrl.has_saved_original) {
            g_weather_ctrl.orig_temp_c = g_world_weather.temp_c;
            g_weather_ctrl.orig_rain_mm_h = g_world_weather.rain_mm_h;
            g_weather_ctrl.orig_snow_m_h = g_world_weather.snow_m_h;
            g_weather_ctrl.orig_cycle = g_world_weather.cycle;
            g_weather_ctrl.orig_precip = g_world_weather.precipitation;
            g_weather_ctrl.has_saved_original = true;
        }
        const WorldWeatherOverride eff = merge_weather_overrides_locked();
        g_world_weather.temp_c = eff.has_temp ? eff.temp_c : g_weather_ctrl.orig_temp_c;
        g_world_weather.rain_mm_h = eff.has_rain ? eff.rain_mm_h : g_weather_ctrl.orig_rain_mm_h;
        g_world_weather.snow_m_h = eff.has_snow ? eff.snow_m_h : g_weather_ctrl.orig_snow_m_h;
        g_world_weather.cycle = eff.has_cycle ? eff.cycle : g_weather_ctrl.orig_cycle;
        g_world_weather.precipitation = eff.has_precipitation ? eff.precipitation : g_weather_ctrl.orig_precip;
        g_world_weather.overridden = true;
    }
    return true;
}

bool world_hud_clear_weather_override(const std::wstring& mod_id) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    auto& ov = g_weather_ctrl.overrides;
    const size_t before = ov.size();
    ov.erase(std::remove_if(ov.begin(), ov.end(),
                            [&](const auto& e) { return e.first == mod_id; }),
             ov.end());
    const bool removed = ov.size() != before;
    if (ov.empty() && g_weather_ctrl.has_saved_original) {
        if (g_test_override_active && g_world_weather.valid) {
            g_world_weather.temp_c = g_weather_ctrl.orig_temp_c;
            g_world_weather.rain_mm_h = g_weather_ctrl.orig_rain_mm_h;
            g_world_weather.snow_m_h = g_weather_ctrl.orig_snow_m_h;
            g_world_weather.cycle = g_weather_ctrl.orig_cycle;
            g_world_weather.precipitation = g_weather_ctrl.orig_precip;
            g_world_weather.overridden = false;
            g_weather_ctrl.has_saved_original = false;
        }
    } else if (!ov.empty() && g_test_override_active && g_world_weather.valid) {
        const WorldWeatherOverride eff = merge_weather_overrides_locked();
        g_world_weather.temp_c = eff.has_temp ? eff.temp_c : g_weather_ctrl.orig_temp_c;
        g_world_weather.rain_mm_h = eff.has_rain ? eff.rain_mm_h : g_weather_ctrl.orig_rain_mm_h;
        g_world_weather.snow_m_h = eff.has_snow ? eff.snow_m_h : g_weather_ctrl.orig_snow_m_h;
        g_world_weather.cycle = eff.has_cycle ? eff.cycle : g_weather_ctrl.orig_cycle;
        g_world_weather.precipitation = eff.has_precipitation ? eff.precipitation : g_weather_ctrl.orig_precip;
        g_world_weather.overridden = true;
    }
    return removed;
}

void world_hud_restore_all_weather() {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    g_weather_ctrl.overrides.clear();
    if (g_weather_ctrl.has_saved_original) {
        if (g_test_override_active && g_world_weather.valid) {
            g_world_weather.temp_c = g_weather_ctrl.orig_temp_c;
            g_world_weather.rain_mm_h = g_weather_ctrl.orig_rain_mm_h;
            g_world_weather.snow_m_h = g_weather_ctrl.orig_snow_m_h;
            g_world_weather.cycle = g_weather_ctrl.orig_cycle;
            g_world_weather.precipitation = g_weather_ctrl.orig_precip;
            g_world_weather.overridden = false;
            g_weather_ctrl.has_saved_original = false;
        }
    }
}

bool world_hud_get_env(WorldEnvSnapshot& out) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (!g_world_env.valid) return false;
    out = g_world_env;
    return true;
}

bool world_hud_set_env_override(const std::wstring& mod_id, const WorldEnvOverride& ov) {
    if (!g_env_control_active.load(std::memory_order_acquire) && !g_test_override_active) {
        return false;
    }
    std::lock_guard<std::mutex> guard(g_world_mutex);
    WorldEnvOverride clamped{};
    if (ov.has_sun_hour) { clamped.has_sun_hour = true; clamped.sun_hour = clamp_f(ov.sun_hour, 0.0f, 24.0f); }
    if (ov.has_sun_azimuth_deg) { clamped.has_sun_azimuth_deg = true; clamped.sun_azimuth_deg = clamp_f(ov.sun_azimuth_deg, 0.0f, 360.0f); }
    if (ov.has_sun_latitude_deg) { clamped.has_sun_latitude_deg = true; clamped.sun_latitude_deg = clamp_f(ov.sun_latitude_deg, 0.0f, 75.0f); }
    if (ov.has_day_minutes) { clamped.has_day_minutes = true; clamped.day_minutes = clamp_f(ov.day_minutes, 0.0f, 120.0f); }
    if (ov.has_cloud_coverage) { clamped.has_cloud_coverage = true; clamped.cloud_coverage = clamp_f(ov.cloud_coverage, 0.0f, 1.0f); }
    if (ov.has_cloud_height) { clamped.has_cloud_height = true; clamped.cloud_height = clamp_f(ov.cloud_height, 50.0f, 2000.0f); }
    if (ov.has_cloud_shadow) { clamped.has_cloud_shadow = true; clamped.cloud_shadow = clamp_f(ov.cloud_shadow, 0.0f, 1.0f); }
    if (ov.has_night_stars) { clamped.has_night_stars = true; clamped.night_stars = clamp_f(ov.night_stars, 0.0f, 0.5f); }
    if (ov.has_night_cycle_minutes) { clamped.has_night_cycle_minutes = true; clamped.night_cycle_minutes = clamp_f(ov.night_cycle_minutes, 0.0f, 120.0f); }

    bool updated = false;
    for (auto& entry : g_env_ctrl.overrides) {
        if (entry.first == mod_id) {
            entry.second = clamped;
            updated = true;
            break;
        }
    }
    if (!updated) {
        g_env_ctrl.overrides.emplace_back(mod_id, clamped);
    }
    g_env_ctrl.pending_restore = false;

    if (g_test_override_active && g_world_env.valid) {
        if (!g_env_ctrl.has_saved_original) {
            g_env_ctrl.orig = g_world_env;
            g_env_ctrl.has_saved_original = true;
        }
        const WorldEnvOverride eff = merge_env_overrides_locked();
        apply_env_override_to_snapshot(g_world_env, g_env_ctrl.orig, eff, true);
    }
    return true;
}

bool world_hud_clear_env_override(const std::wstring& mod_id) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    auto& ov = g_env_ctrl.overrides;
    const size_t before = ov.size();
    ov.erase(std::remove_if(ov.begin(), ov.end(),
                            [&](const auto& e) { return e.first == mod_id; }),
             ov.end());
    const bool removed = ov.size() != before;
    if (ov.empty() && g_env_ctrl.has_saved_original) {
        g_env_ctrl.pending_restore = true;
        if (g_test_override_active && g_world_env.valid) {
            g_world_env = g_env_ctrl.orig;
            g_world_env.overridden = false;
            g_env_ctrl.has_saved_original = false;
            g_env_ctrl.pending_restore = false;
        }
    } else if (!ov.empty() && g_test_override_active && g_world_env.valid) {
        const WorldEnvOverride eff = merge_env_overrides_locked();
        apply_env_override_to_snapshot(g_world_env, g_env_ctrl.orig, eff, true);
    }
    return removed;
}

void world_hud_restore_all_env() {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    g_env_ctrl.overrides.clear();
    if (g_env_ctrl.has_saved_original) {
        g_env_ctrl.pending_restore = true;
        if (g_test_override_active && g_world_env.valid) {
            g_world_env = g_env_ctrl.orig;
            g_world_env.overridden = false;
            g_env_ctrl.has_saved_original = false;
            g_env_ctrl.pending_restore = false;
        }
    }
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

bool world_hud_local_context_available() {
    return g_world_api_active.load(std::memory_order_acquire) &&
        (g_layout.full_build || g_test_override_active);
}

bool world_hud_local_gameplay_active() {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    return g_local_gameplay;
}

GameSessionSnapshot world_hud_game_session() {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    return g_game_session;
}

bool world_hud_get_local_player(VehicleSnapshot& out) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (!g_local_gameplay) return false;
    const VehicleSnapshot* walker = nullptr;
    bool multiple_walkers = false;
    for (const VehicleSnapshot& vehicle : g_vehicles) {
        if (vehicle.active) {
            out = vehicle;
            return true;
        }
        if (vehicle.name == "walker") {
            multiple_walkers = walker != nullptr;
            walker = &vehicle;
        }
    }
    if (!walker || multiple_walkers) return false;
    out = *walker;
    return true;
}

bool world_hud_get_balance(double& out) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (!g_balance_valid) return false;
    out = g_balance;
    return true;
}

bool world_hud_get_economy_stats(EconomyStatsSnapshot& out) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (!g_economy_stats_valid) return false;
    out = g_economy_stats;
    return true;
}

const char* world_hud_change_balance(double value, bool absolute, double& out) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (!g_local_gameplay || !tl_live_sim_ptr || tl_live_sim_ptr != g_active_sim_ptr) {
        return "local_gameplay_required";
    }
    if (!g_balance_valid) return "balance_unavailable";
    const double next = absolute ? value : g_balance + value;
    if (!absolute && value < 0 && next < 0) return "insufficient_funds";
    if (!std::isfinite(next) || next < 0 || next > kMaxCredits) return "balance_out_of_range";
    auto* bytes = const_cast<uint8_t*>(static_cast<const uint8_t*>(tl_live_sim_ptr));
    if (!try_write_mem_field(bytes, active_full_profile().credits_off, next)) return "balance_unavailable";
    out = g_balance = next;
    if (g_economy_stats_valid) {
        g_economy_stats.balance = next;
        g_economy_stats.net_change = next - g_economy_stats.starting_balance;
    }
    return nullptr;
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

bool world_hud_vehicle_tuning_available() {
    return g_vehicle_tuning_active.load(std::memory_order_acquire);
}

bool world_hud_vehicle_physics_available() {
    return g_vehicle_physics_active.load(std::memory_order_acquire);
}

bool world_hud_vehicle_traction_available() {
    return g_vehicle_traction_active.load(std::memory_order_acquire);
}

bool world_hud_vehicle_top_speed_available() {
    return g_vehicle_top_speed_active.load(std::memory_order_acquire);
}

void world_hud_begin_vehicle_physics(const void* sim) {
    if (!world_hud_vehicle_physics_available() && !world_hud_vehicle_traction_available()) return;
    auto& step = tl_vehicle_drive;
    step.machine = nullptr;
    step.sampled = {};
    step.top_speed_sampled = {};
    step.requested = {};

    const auto& profile = active_full_profile();
    const auto* bytes = static_cast<const uint8_t*>(sim);
    uint8_t network = 1, replay = 1, restricted = 1;
    int32_t mode = 0, slot = -1;
    if (try_read_sim_field(bytes, profile.network_off, network) && network == 0 &&
        try_read_sim_field(bytes, profile.replay_off, replay) && replay == 0 &&
        try_read_sim_field(bytes, profile.restricted_off, restricted) && restricted == 0 &&
        try_read_sim_field(bytes, g_layout.player_mode_off, mode) && mode == 2 &&
        try_read_sim_field(bytes, g_layout.active_machine_idx_off, slot) && slot >= 0) {
        step.machine = full_machine_at(sim, static_cast<size_t>(slot));
    }
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (g_vehicle_drive_owner_machine != step.machine || g_vehicle_sim_ptr != sim) {
        clear_vehicle_drive_locked();
    }
    if (!step.machine || g_vehicle_sim_ptr != sim || g_vehicle_top_speed_sample.machine != step.machine) {
        g_vehicle_top_speed_sample = {};
    } else {
        step.top_speed_sampled = g_vehicle_top_speed_sample;
    }
    // A seated machine may skip force calculation while idle. Keep its last
    // real traction readings until it runs the limiter again or the seat changes.
    if (step.machine && g_vehicle_sim_ptr == sim && g_vehicle_drive_sample.traction &&
        g_vehicle_drive_sample.machine == step.machine) {
        step.sampled = g_vehicle_drive_sample;
    }
    step.requested = g_vehicle_drive_settings;
}

void world_hud_end_vehicle_physics() {
    if (!world_hud_vehicle_physics_available() && !world_hud_vehicle_traction_available()) return;
    std::lock_guard<std::mutex> guard(g_world_mutex);
    g_vehicle_drive_sample = tl_vehicle_drive.sampled;
    if (tl_vehicle_drive.top_speed_sampled.machine == tl_vehicle_drive.machine) {
        g_vehicle_top_speed_sample = tl_vehicle_drive.top_speed_sampled;
    } else if (!tl_vehicle_drive.machine) {
        g_vehicle_top_speed_sample = {};
    }
    tl_vehicle_drive.machine = nullptr;
}

const char* world_hud_set_vehicle_physics(const std::wstring& owner, uint32_t id,
                                         VehiclePhysicsProperty property, float value) {
    if (property == VehiclePhysicsProperty::TopSpeed) {
        if (!world_hud_vehicle_top_speed_available()) return "unsupported_build";
        std::lock_guard<std::mutex> guard(g_world_mutex);
        const auto& ts = g_vehicle_top_speed_sample;
        const auto found = g_vehicle_ptr_to_id.find(ts.machine);
        if (!ts.machine || ts.stock_top_speed <= 0.0f ||
            found == g_vehicle_ptr_to_id.end() || found->second != id) {
            return "top_speed_unavailable";
        }
        if (g_vehicle_drive_owner_machine && g_vehicle_drive_owner != owner) return "physics_in_use";
        const float min = 0.5f * ts.stock_top_speed;
        const float max = 1.5f * ts.stock_top_speed;
        if (!std::isfinite(value) || (value != 0.0f && (value < min || value > max))) {
            return "physics_value_out_of_bounds";
        }
        g_vehicle_drive_settings.top_speed = value;
        g_vehicle_top_speed_sample.effective_top_speed = value != 0.0f ? value : ts.stock_top_speed;
        if (g_vehicle_drive_settings.engine_torque || g_vehicle_drive_settings.engine_max_rpm ||
            g_vehicle_drive_settings.gear_ratio_scale || g_vehicle_drive_settings.rimpull ||
            g_vehicle_drive_settings.engine_power || g_vehicle_drive_settings.top_speed) {
            g_vehicle_drive_owner_machine = ts.machine;
            g_vehicle_drive_owner = owner;
        } else {
            clear_vehicle_drive_locked();
        }
        return nullptr;
    }
    const bool traction = property == VehiclePhysicsProperty::Rimpull ||
        property == VehiclePhysicsProperty::EnginePower;
    if (traction ? !world_hud_vehicle_traction_available() : !world_hud_vehicle_physics_available()) {
        return "unsupported_build";
    }
    std::lock_guard<std::mutex> guard(g_world_mutex);
    const auto& sample = g_vehicle_drive_sample;
    const auto found = g_vehicle_ptr_to_id.find(sample.machine);
    if (!sample.machine || found == g_vehicle_ptr_to_id.end() || found->second != id) {
        return "active_physics_vehicle_required";
    }
    if (traction != sample.traction) return traction ? "traction_unavailable" : "active_physics_vehicle_required";
    if (g_vehicle_drive_owner_machine && g_vehicle_drive_owner != owner) return "physics_in_use";

    float* setting = nullptr;
    float min = 0.0f, max = 0.0f;
    switch (property) {
        case VehiclePhysicsProperty::EngineTorque:
            setting = &g_vehicle_drive_settings.engine_torque;
            min = 0.5f * sample.stock.engine_torque;
            max = 1.5f * sample.stock.engine_torque;
            break;
        case VehiclePhysicsProperty::EngineMaxRpm:
            setting = &g_vehicle_drive_settings.engine_max_rpm;
            min = std::max(0.75f * sample.stock.engine_max_rpm, std::nextafter(sample.idle_rpm, INFINITY));
            max = 1.25f * sample.stock.engine_max_rpm;
            break;
        case VehiclePhysicsProperty::GearRatioScale:
            if (!sample.has_gears) return "gear_ratios_unavailable";
            setting = &g_vehicle_drive_settings.gear_ratio_scale;
            min = 0.75f;
            max = 1.25f;
            break;
        case VehiclePhysicsProperty::Rimpull:
            setting = &g_vehicle_drive_settings.rimpull;
            min = 0.75f * sample.stock.rimpull;
            max = 1.25f * sample.stock.rimpull;
            break;
        case VehiclePhysicsProperty::EnginePower:
            setting = &g_vehicle_drive_settings.engine_power;
            min = 0.75f * sample.stock.engine_power;
            max = 1.25f * sample.stock.engine_power;
            break;
        case VehiclePhysicsProperty::TopSpeed:
            break;
    }
    if (!setting || !std::isfinite(value) || (value != 0.0f && (value < min || value > max))) {
        return "physics_value_out_of_bounds";
    }
    *setting = value;
    if (g_vehicle_drive_settings.engine_torque || g_vehicle_drive_settings.engine_max_rpm ||
        g_vehicle_drive_settings.gear_ratio_scale || g_vehicle_drive_settings.rimpull ||
        g_vehicle_drive_settings.engine_power || g_vehicle_drive_settings.top_speed) {
        g_vehicle_drive_owner_machine = sample.machine;
        g_vehicle_drive_owner = owner;
    } else {
        clear_vehicle_drive_locked();
    }
    return nullptr;
}

bool world_hud_vehicle_lifecycle_available() {
    return g_vehicle_lifecycle_active.load(std::memory_order_acquire);
}

bool world_hud_vehicle_placement_available() {
    return g_vehicle_placement_active.load(std::memory_order_acquire);
}

bool world_hud_vehicle_catalog_available() {
    return g_vehicle_catalog_active.load(std::memory_order_acquire);
}

std::vector<VehicleSpawnOption> world_hud_vehicle_spawn_options() {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    std::vector<VehicleSpawnOption> out;
    if (!g_local_gameplay || !g_ship_classes_ready.load(std::memory_order_relaxed)) return out;

    const bool placement = world_hud_vehicle_placement_available();
    out.reserve(kSpawnClasses.size());
    for (size_t i = 0; i < kSpawnClasses.size(); ++i) {
        const char* name = kSpawnClasses[i];
        out.push_back({name, g_ship_classes[i] && std::string_view(name) != "pipe",
                       g_ship_classes[i] && placement});
    }
    return out;
}

const char* world_hud_queue_vehicle_command(const std::wstring& owner, std::string class_name,
                                            uint32_t vehicle_id, VehicleSpawnPlacement placement,
                                            uint32_t& request_id) {
    if (!world_hud_vehicle_lifecycle_available()) return "unsupported_build";
    if (placement.mode != VehicleSpawnPlacement::Mode::Delivery && !world_hud_vehicle_placement_available()) {
        return "unsupported_build";
    }
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (!g_vehicle_sim_ptr || !g_map_current.loaded || !g_local_gameplay) return "local_gameplay_required";
    if (!vehicle_id) {
        const auto candidate = std::find(kSpawnClasses.begin(), kSpawnClasses.end(), class_name);
        if (candidate == kSpawnClasses.end()) return "unsupported_class";
        if (class_name == "pipe" && placement.mode == VehicleSpawnPlacement::Mode::Delivery) {
            return "class_not_deliverable";
        }
        if (g_ship_classes_ready.load(std::memory_order_relaxed) &&
            !g_ship_classes[static_cast<size_t>(candidate - kSpawnClasses.begin())]) {
            return "class_not_registered";
        }
    }
    if (vehicle_id) {
        const auto machine = g_spawned_machines.find(vehicle_id);
        if (machine == g_spawned_machines.end() || machine->second.owner != owner) return "vehicle_not_owned";
    }
    if (g_vehicle_commands.size() == kMaxVehicleCommands) {
        const auto oldest_result = std::find_if(g_vehicle_commands.begin(), g_vehicle_commands.end(),
            [](const VehicleCommand& item) { return item.status != nullptr; });
        if (oldest_result == g_vehicle_commands.end()) return "queue_full";
        g_vehicle_commands.erase(oldest_result);
    }
    request_id = g_next_vehicle_request++;
    g_vehicle_commands.push_back({request_id, vehicle_id, owner, std::move(class_name), placement});
    return nullptr;
}

const char* world_hud_take_vehicle_result(const std::wstring& owner, uint32_t request_id,
                                          uint32_t& vehicle_id, const char*& error) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    const auto result = std::find_if(g_vehicle_commands.begin(), g_vehicle_commands.end(),
        [request_id, &owner](const VehicleCommand& item) {
            return item.request_id == request_id && item.owner == owner;
        });
    if (result == g_vehicle_commands.end()) return nullptr;
    if (!result->status) return "pending";
    const char* status = result->status;
    vehicle_id = result->vehicle_id;
    error = result->error;
    g_vehicle_commands.erase(result);
    return status;
}

void world_hud_clear_vehicle_commands() {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    g_vehicle_commands.clear();
    g_spawned_machines.clear();
}

const char* world_hud_set_vehicle_range(const std::wstring& owner, uint32_t id, int32_t range) {
    if (!world_hud_vehicle_tuning_available()) return "unsupported_build";
    std::lock_guard<std::mutex> guard(g_world_mutex);

    const auto& sample = g_drive_range_sample;
    const auto machine_id = g_vehicle_ptr_to_id.find(sample.machine);
    if (sample.sim != g_vehicle_sim_ptr || machine_id == g_vehicle_ptr_to_id.end() || machine_id->second != id) {
        return "active_vehicle_required";
    }
    const auto vehicle = std::find_if(g_vehicles.begin(), g_vehicles.end(), [id](const VehicleSnapshot& v) {
        return v.id == id && v.active;
    });
    if (vehicle == g_vehicles.end() || vehicle->range <= 0 || vehicle->range_count < 2) {
        return "active_vehicle_required";
    }
    if (range < 0 || range > vehicle->range_count) return "range_out_of_bounds";
    if (g_drive_range_override.range != 0 && g_drive_range_override.owner != owner) return "range_in_use";

    if (range == 0) {
        g_drive_range_override = {};
    } else {
        g_drive_range_override = {sample.sim, sample.machine, owner, range};
    }
    return nullptr;
}

void world_hud_clear_vehicle_tuning() {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    g_drive_range_override = {};
    clear_vehicle_drive_locked();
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
    snap.overridden = !st.overrides.empty() || st.weather_override;
    snap.enabled = !st.overrides.empty() ? st.overrides.back().second : st.live_value;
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
        if (game_feature_supported_locked(i)) out.push_back(build_feature_snapshot_locked(i));
    }
    return out;
}

bool world_hud_get_game_feature(const std::string& id, GameFeatureSnapshot& out) {
    const int idx = find_game_feature_index(id);
    if (idx < 0) return false;
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (!game_feature_supported_locked(idx)) return false;
    if (kGameFeatureMeta[idx].is_global) sync_global_feature_locked(idx);
    out = build_feature_snapshot_locked(idx);
    return true;
}

bool world_hud_set_game_feature_override(const std::wstring& mod_id, const std::string& id, bool enabled) {
    const int idx = find_game_feature_index(id);
    if (idx < 0) return false;
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (!game_feature_supported_locked(idx)) return false;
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

static bool clear_game_feature_override_locked(const std::wstring& mod_id, int idx) {
    if (!game_feature_supported_locked(idx)) return false;
    GameFeatureState& st = g_features[idx];
    auto& ov = st.overrides;
    const size_t before = ov.size();
    ov.erase(std::remove_if(ov.begin(), ov.end(),
                            [&mod_id](const auto& item) { return item.first == mod_id; }),
             ov.end());
    if (ov.size() == before) return false;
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
    return true;
}

bool world_hud_clear_game_feature_override(const std::wstring& mod_id, const std::string& id) {
    const int idx = find_game_feature_index(id);
    if (idx < 0) return false;
    std::lock_guard<std::mutex> guard(g_world_mutex);
    return clear_game_feature_override_locked(mod_id, idx);
}

bool world_hud_clear_game_feature_overrides(const std::wstring& mod_id) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    bool removed = false;
    for (int i = 0; i < kGameFeatureCount; ++i) {
        if (clear_game_feature_override_locked(mod_id, i)) removed = true;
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
        for (int i = 0; i <= kHudSiteMap; ++i) {
            out.emplace_back(kHudSlotMeta[i].name);
        }
    }
    return out;
}

bool world_hud_windows_available() {
    return g_native_windows_active.load(std::memory_order_acquire);
}

void world_hud_note_native_window(uintptr_t begin_return_rva, bool drawn) {
    if (tl_hud_window_depth > 0) ++tl_hud_window_depth;
    const auto& windows = active_full_profile().hud_windows;
    for (size_t i = 0; i < windows.size(); ++i) {
        const FullHudWindow& window = windows[i];
        if (window.begin_return != begin_return_rva) continue;
        if (window.slot == kHudDebugDump && tl_active_hud_slot != kHudDebugDump) return;
        if (drawn) g_native_windows_current.fetch_or(1u << i, std::memory_order_relaxed);
        if (tl_hud_window_depth == 0 && tl_active_hud_slot != kHudNone &&
            tl_active_hud_slot == window.slot) {
            tl_hud_window_depth = 1;
            tl_hud_window_drawn = drawn;
        }
        return;
    }
}

std::vector<std::string> world_hud_list_drawn_windows() {
    std::vector<std::string> result;
    const uint32_t mask = g_native_windows_previous.load(std::memory_order_acquire);
    const auto& windows = active_full_profile().hud_windows;
    for (size_t i = 0; i < windows.size(); ++i) {
        if (mask & (1u << i)) result.emplace_back(windows[i].name);
    }
    return result;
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
    return g_hud_slot_hooked[index] || (g_test_override_active && index <= kHudSiteMap);
}

bool world_hud_slot_has_window(int index) {
    return index != kHudToolBelt;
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
    g_weather_ctrl = WeatherControlState{};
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

void world_hud_set_test_local_context(void* sim) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    g_test_override_active = true;
    g_active_sim_ptr = sim;
    tl_live_sim_ptr = sim;
    capture_local_context_locked(static_cast<const uint8_t*>(sim));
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

void world_hud_set_test_env(const WorldEnvSnapshot* env_snap) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    g_test_override_active = true;
    g_world_env = env_snap ? *env_snap : WorldEnvSnapshot{};
    g_env_ctrl = EnvControlState{};
}

bool world_hud_get_map_textures(MapTexturesSnapshot& out) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    out = g_map_textures;
    return true;
}

bool world_hud_validate_live_map_texture(const MapTextureSlotSnapshot& slot) {
    if (!slot.available || (slot.tex_data == nullptr && slot.tex_id == 0)) return false;
    if (slot.live_slot_ptr != nullptr) {
        uint64_t cur_tex_id = 0;
        if (!memory_readable(slot.live_slot_ptr, sizeof(cur_tex_id))) return false;
        std::memcpy(&cur_tex_id, slot.live_slot_ptr, sizeof(cur_tex_id));
        if (cur_tex_id == 0 || cur_tex_id != slot.tex_id) return false;
    }
    return true;
}

void world_hud_on_gpu_texture_released(uint64_t tex_id) {
    if (tex_id == 0) return;
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (g_map_textures.site_map.available && g_map_textures.site_map.tex_id == tex_id) {
        g_map_textures.site_map = MapTextureSlotSnapshot{};
        g_site_map_autobuild_sim = nullptr;
    }
    if (g_map_textures.minimap.available && g_map_textures.minimap.tex_id == tex_id) {
        g_map_textures.minimap = MapTextureSlotSnapshot{};
    }
}

void world_hud_set_test_map_textures(const MapTexturesSnapshot* snap) {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    if (snap) {
        g_test_override_active = true;
        g_map_textures = *snap;
    } else {
        g_map_textures = MapTexturesSnapshot{};
    }
}

void world_hud_reset_test_state() {
    std::lock_guard<std::mutex> guard(g_world_mutex);
    g_test_override_active = false;
    clear_captured_map_textures_locked();
    g_local_gameplay = false;
    g_game_session = {};
    g_balance_valid = false;
    g_native_windows_current.store(0, std::memory_order_release);
    g_native_windows_previous.store(0, std::memory_order_release);
    tl_live_sim_ptr = nullptr;
    g_active_sim_ptr = nullptr;
    g_vehicle_sim_ptr = nullptr;
    g_world_time = WorldTimeSnapshot{};
    g_world_weather = WorldWeatherSnapshot{};
    g_weather_ctrl = WeatherControlState{};
    g_world_env = WorldEnvSnapshot{};
    g_env_ctrl = EnvControlState{};
    g_camera = CameraSnapshot{};
    g_map_bounds = MapBoundsSnapshot{};
    g_map_current = MapCurrentSnapshot{};
    g_known_sites.clear();
    g_last_opened_site_id.clear();
    g_vehicles.clear();
    g_vehicle_ptr_to_id.clear();
    g_prev_vehicle_pos.clear();
    g_pending_seat_cmd = {};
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
