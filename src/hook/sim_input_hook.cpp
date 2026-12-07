#include "state.hpp"
#include "scanner.hpp"
#include "script_host.hpp"

#include <array>
#include <cmath>

namespace dt_hook {

namespace {

using SimStepFn = void(__fastcall*)(void*);
using InputEvalSlotFn = float(__fastcall*)(const void*, const void*, uint8_t, uint8_t, uint32_t);
using InputActiveCheckFn = bool(__fastcall*)(const void*, uint8_t, const void*);
using FullActionAxisFn = float(__fastcall*)(const void*, uint8_t, uint8_t, uint8_t, const void*);
using FullActionEventFn = void*(__fastcall*)(void*, const void*, const void*, uint8_t);
using FullInputEvalFn = float(__fastcall*)(const void*, const void*, uint8_t, uint8_t, const void*, uint8_t);
using FullKeyboardContextFn = void(__fastcall*)(uint32_t*, const void*, uint8_t, const void*);
using FullGamepadContextFn = uint32_t(__fastcall*)(const void*, uint8_t, const void*);
using SdlGetWindowFlagsFn = uint64_t(__fastcall*)(void*);

constexpr size_t kActionDescStride = 0x38;
constexpr size_t kBindingEntryStride = 0x78;
constexpr size_t kDeviceBlockStride = 0x28;
constexpr size_t kMaxSupportedActions = 256;
constexpr float kActionPressThreshold = 0.5f;
struct FullInputProfile {
    uintptr_t action_pressed_rva;
    uintptr_t action_axis_rva;
    uintptr_t action_pressed_axis_call_rva;
    uintptr_t input_eval_rva;
    uintptr_t action_event_rva;
    std::array<uintptr_t, 2> action_event_calls;
    uintptr_t keyboard_context_rva;
    uintptr_t gamepad_context_rva;
    uintptr_t gameplay_input_call_rva;
    uintptr_t gameplay_start_rva;
    uintptr_t gameplay_end_rva;
    std::array<uintptr_t, 6> aggregate_returns;
    uintptr_t action_table_rva;
    size_t action_count;
    size_t action_desc_stride;
};

constexpr FullInputProfile kFullInput27140130{
    0x0000B310, 0x000096E0, 0x0000B33E, 0x00003AB0, 0x0000A3F0, {0x007A3227, 0x007A346B},
    0x00008D00, 0x000085E0, 0x007962BA, 0x00790490, 0x007A4FD9,
    {0x0000B2C5, 0x0000B2E1, 0x0000B2FD, 0x0000B343, 0x0000B35F, 0x0000B37B},
    0x01AF72C0, 102, 0x48,
};
constexpr FullInputProfile kFullInput27184849{
    0x0000B2D0, 0x000096A0, 0x0000B2FE, 0x000038B0, 0x0000A3B0, {0x007D1D84, 0x007D3AE0},
    0x00008CC0, 0x000085A0, 0x007C7382, 0x007C18B0, 0x007D5854,
    {0x0000B285, 0x0000B2A1, 0x0000B2BD, 0x0000B303, 0x0000B31F, 0x0000B33B},
    0x01B70520, 105, 0x60,
};
constexpr size_t kFullBindingStride = 0x120;
constexpr size_t kFullDeviceStride = 0x60;
constexpr size_t kFullSlotStride = 0x18;

const FullInputProfile* active_full_input_profile() {
    if (is_full_game_27140130(g_game_executable_hash)) return &kFullInput27140130;
    if (is_full_game_27184849(g_game_executable_hash)) return &kFullInput27184849;
    return nullptr;
}

struct ActionMeta {
    uint8_t kind = 0;   // 0 = trigger, 1 = hold, 2 = bipolar axis
    uint8_t flag1 = 0;  // ActionDesc + 0x2C
    uint8_t flag2 = 0;  // ActionDesc + 0x2D
    uint8_t group = 0;  // Full-build ActionDesc + 0x2A
    bool disabled = false;
    bool dispatches_event = false;
};

SimStepFn g_original_sim_step = nullptr;
const void* g_gameplay_sim_step_return = nullptr;
const float* g_sim_dt_ptr = nullptr;
std::atomic<unsigned long long> g_gameplay_tick_counter{0};

InputActiveCheckFn g_original_input_active = nullptr;
FullActionAxisFn g_original_full_action_axis = nullptr;
FullActionEventFn g_original_full_action_event = nullptr;
const FullInputProfile* g_full_input_profile = nullptr;
thread_local std::array<uint8_t, kMaxSupportedActions> tl_full_action_events{};
FullInputEvalFn g_full_eval = nullptr;
FullKeyboardContextFn g_full_keyboard_context = nullptr;
FullGamepadContextFn g_full_gamepad_context = nullptr;
uintptr_t g_full_input_base = 0;
InputEvalSlotFn g_eval_binding_slot = nullptr;
const void* g_input_frame_return = nullptr;
std::vector<ActionMeta> g_action_meta;
std::vector<uint8_t> g_eval_down_buf;
std::vector<float> g_eval_axis_buf;
std::atomic<bool> g_input_sampled_this_frame{false};

SdlGetWindowFlagsFn g_original_sdl_get_window_flags = nullptr;
const void* g_mouse_focus_return = nullptr;

uint64_t __fastcall sdl_get_window_flags_detour(void* window) {
    uint64_t flags = g_original_sdl_get_window_flags ? g_original_sdl_get_window_flags(window) : 0;
    if (g_mouse_focus_return && __builtin_return_address(0) == g_mouse_focus_return) {
        if (g_ui_cursor_mode.load(std::memory_order_acquire)) {
            // Clear SDL_WINDOW_INPUT_FOCUS (bit 9 = 0x200) at the gameplay relative-mouse gate
            // so Dirt Town cleanly disables SDL relative mouse mode, pauses camera look, and
            // clears ImGuiConfigFlags_NoMouse while keyboard/gamepad/simulation stay live.
            flags &= ~(1ULL << 9);
        }
    }
    return flags;
}

bool is_game_foreground_window() {
    HWND foreground = GetForegroundWindow();
    if (!foreground) return false;
    DWORD foreground_pid = 0;
    GetWindowThreadProcessId(foreground, &foreground_pid);
    return foreground_pid == GetCurrentProcessId();
}

void __fastcall sim_step_detour(void* sim) {
    const bool gameplay_step = g_gameplay_sim_step_return &&
        __builtin_return_address(0) == g_gameplay_sim_step_return;
    if (gameplay_step) world_hud_begin_vehicle_physics(sim);
    if (g_original_sim_step) {
        g_original_sim_step(sim);
    }
    if (!gameplay_step) return;
    world_hud_end_vehicle_physics();
    thread_local bool in_tick_detour = false;
    if (in_tick_detour) return;
    in_tick_detour = true;
    try {
        float dt = 1.0f / 60.0f;
        if (g_sim_dt_ptr) {
            const float candidate = *g_sim_dt_ptr;
            if (std::isfinite(candidate) && candidate >= 0.001f && candidate <= 0.25f) {
                dt = candidate;
            }
        }
        const unsigned long long tick_num =
            g_gameplay_tick_counter.fetch_add(1, std::memory_order_relaxed) + 1;
        world_hud_capture_sim_snapshot(sim, dt);
        world_hud_process_vehicle_commands(sim);
        script_host_dispatch_tick(dt, tick_num);
        world_hud_step_player_fly(sim, dt);
    } catch (...) {
        // Keep the simulation loop resilient to any unexpected failure.
    }
    world_hud_end_sim_tick();
    in_tick_detour = false;
}

bool __fastcall input_active_detour(const void* bindings, uint8_t scope, const void* snap) {
    const bool game_result = g_original_input_active
        ? g_original_input_active(bindings, scope, snap)
        : false;
    if (!g_input_frame_return || __builtin_return_address(0) != g_input_frame_return) {
        return game_result;
    }
    g_input_sampled_this_frame.store(true, std::memory_order_release);

    thread_local bool in_input_detour = false;
    if (in_input_detour) return game_result;
    in_input_detour = true;
    try {
        const bool muted = !is_game_foreground_window() || g_panel_open || ui_is_imgui_capturing_input();
        if (muted || !bindings || !snap || !g_eval_binding_slot || g_action_meta.empty()) {
            script_host_clear_input_state(true);
            in_input_detour = false;
            return game_result;
        }

        const auto* vec = reinterpret_cast<const uint8_t* const*>(bindings);
        const uint8_t* entries_begin = vec[0];
        const uint8_t* entries_end = vec[1];
        const size_t action_count = g_action_meta.size();
        const size_t required_bytes = action_count * kBindingEntryStride;
        if (!entries_begin || !entries_end || entries_end < entries_begin ||
            static_cast<size_t>(entries_end - entries_begin) < required_bytes) {
            script_host_clear_input_state(true);
            in_input_detour = false;
            return game_result;
        }

        if (g_eval_down_buf.size() != action_count) g_eval_down_buf.resize(action_count, 0);
        if (g_eval_axis_buf.size() != action_count) g_eval_axis_buf.resize(action_count, 0.0f);

        for (size_t i = 0; i < action_count; ++i) {
            const ActionMeta& meta = g_action_meta[i];
            const uint8_t* entry = entries_begin + i * kBindingEntryStride;
            float best_pos = 0.0f;
            float best_neg = 0.0f;

            for (size_t dev = 0; dev < 3; ++dev) {
                const uint8_t* dev_block = entry + dev * kDeviceBlockStride;
                const float s0 = g_eval_binding_slot(dev_block + 0x00, snap, meta.flag1, meta.flag2, 0);
                const float s1 = g_eval_binding_slot(dev_block + 0x0A, snap, meta.flag1, meta.flag2, 0);
                if (std::isfinite(s0) && s0 > best_pos) best_pos = s0;
                if (std::isfinite(s1) && s1 > best_pos) best_pos = s1;
                if (meta.kind == 2) {
                    const float s2 = g_eval_binding_slot(dev_block + 0x14, snap, meta.flag1, meta.flag2, 0);
                    const float s3 = g_eval_binding_slot(dev_block + 0x1E, snap, meta.flag1, meta.flag2, 0);
                    if (std::isfinite(s2) && s2 > best_neg) best_neg = s2;
                    if (std::isfinite(s3) && s3 > best_neg) best_neg = s3;
                }
            }

            if (meta.kind == 2) {
                const float axis = std::clamp(best_pos - best_neg, -1.0f, 1.0f);
                g_eval_axis_buf[i] = axis;
                g_eval_down_buf[i] = (best_pos >= kActionPressThreshold || best_neg >= kActionPressThreshold)
                    ? 1u : 0u;
            } else {
                const bool pressed = best_pos >= kActionPressThreshold;
                g_eval_down_buf[i] = pressed ? 1u : 0u;
                g_eval_axis_buf[i] = pressed ? 1.0f : 0.0f;
            }
        }

        script_host_update_input_state(g_eval_down_buf, g_eval_axis_buf, false);
    } catch (...) {
        script_host_clear_input_state(true);
    }
    in_input_detour = false;
    return game_result;
}

bool read_module_ascii_cstr(const uint8_t* base, size_t image_size, const char* ptr, std::string& out) {
    out.clear();
    if (!base || !ptr) return false;
    const auto base_addr = reinterpret_cast<uintptr_t>(base);
    const auto str_addr = reinterpret_cast<uintptr_t>(ptr);
    if (str_addr < base_addr || str_addr >= base_addr + image_size) return false;
    const size_t max_len = std::min<size_t>(64, (base_addr + image_size) - str_addr);
    size_t len = 0;
    while (len < max_len && ptr[len] != '\0') {
        const unsigned char ch = static_cast<unsigned char>(ptr[len]);
        if (ch < 32 || ch > 126) return false;
        ++len;
    }
    if (len == 0 || len == max_len) return false;
    out.assign(ptr, len);
    return true;
}

void* __fastcall full_action_event_detour(void* out, const void* bindings, const void* event, uint8_t scope) {
    auto* result = g_original_full_action_event(out, bindings, event, scope);
    const auto* profile = g_full_input_profile;
    const auto caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - g_full_input_base;
    if (!profile || !result || result != out || g_panel_open || !is_game_foreground_window() ||
        std::none_of(profile->action_event_calls.begin(), profile->action_event_calls.end(),
                     [caller](uintptr_t call) { return caller == call + 5; })) {
        return result;
    }
    const auto* vec = static_cast<const int32_t* const*>(out);
    const auto begin = reinterpret_cast<uintptr_t>(vec[0]);
    const auto end = reinterpret_cast<uintptr_t>(vec[1]);
    if (!begin || end < begin || end - begin > profile->action_count * sizeof(int32_t) ||
        (end - begin) % sizeof(int32_t)) return result;
    for (size_t i = 0; i < (end - begin) / sizeof(int32_t); ++i) {
        const auto action = static_cast<size_t>(vec[0][i]);
        if (action < g_action_meta.size() && action < tl_full_action_events.size() &&
            g_action_meta[action].dispatches_event &&
            !g_action_meta[action].disabled && g_action_meta[action].kind == 0) {
            tl_full_action_events[action] = 1u;
        }
    }
    return result;
}

float __fastcall full_action_axis_detour(const void* bindings, uint8_t action_group, uint8_t device_index,
                                         uint8_t scope, const void* snap) {
    const float game_result = g_original_full_action_axis(bindings, action_group, device_index, scope, snap);
    const auto* profile = g_full_input_profile;
    if (!profile) return game_result;
    const auto caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - g_full_input_base;
    // Both aggregate wrappers are called exclusively from this build's gameplay loop.
    const bool gameplay_call = (caller >= profile->gameplay_start_rva && caller < profile->gameplay_end_rva) ||
        std::find(profile->aggregate_returns.begin(), profile->aggregate_returns.end(), caller) !=
            profile->aggregate_returns.end();
    if (!gameplay_call || g_input_sampled_this_frame.exchange(true, std::memory_order_acq_rel)) return game_result;

    try {
        if (!bindings || !snap || scope > 6 || !is_game_foreground_window() ||
            g_panel_open || ui_is_imgui_capturing_input()) {
            tl_full_action_events.fill(0);
            script_host_clear_input_state(true);
            return game_result;
        }
        const auto* vec = static_cast<const uint8_t* const*>(bindings);
        const auto begin = reinterpret_cast<uintptr_t>(vec[0]);
        const auto end = reinterpret_cast<uintptr_t>(vec[1]);
        if (!begin || end < begin || end - begin != profile->action_count * kFullBindingStride) {
            tl_full_action_events.fill(0);
            script_host_clear_input_state(true);
            return game_result;
        }

        // The native reader provides 17 dwords to each evaluator. The first is
        // the gamepad modifier mask. The remaining 16 hold keyboard chords.
        std::array<std::array<uint32_t, 17>, 3> device_context{};
        const void* keyboard = nullptr;
        const void* gamepad = nullptr;
        const auto* snapshot_bytes = static_cast<const uint8_t*>(snap);
        std::memcpy(&keyboard, snapshot_bytes, sizeof(keyboard));
        std::memcpy(&gamepad, snapshot_bytes + 0x18, sizeof(gamepad));
        if (keyboard) g_full_keyboard_context(device_context[0].data() + 1, bindings, scope, snap);
        if (gamepad) device_context[1][0] = g_full_gamepad_context(bindings, scope, gamepad);

        for (size_t i = 0; i < g_action_meta.size(); ++i) {
            const auto& meta = g_action_meta[i];
            float positive = 0.0f;
            float negative = 0.0f;
            if (!meta.disabled) {
                const auto* entry = vec[0] + i * kFullBindingStride;
                const bool motion_group = meta.kind == 2 && meta.group <= 18 &&
                    ((0x60F06u >> meta.group) & 1u) != 0;
                for (size_t device = 0; device < device_context.size(); ++device) {
                    if ((device == 0 && !keyboard) || (device == 1 && !gamepad)) continue;
                    const auto* block = entry + device * kFullDeviceStride;
                    for (size_t slot = 0; slot < (meta.kind == 2 ? 4u : 2u); ++slot) {
                        const float value = g_full_eval(block + slot * kFullSlotStride, snap,
                            meta.flag1, meta.flag2, device_context[device].data(), motion_group);
                        float& best = slot < 2 ? positive : negative;
                        if (std::isfinite(value) && value > best) best = value;
                    }
                }
            }
            const bool pressed = tl_full_action_events[i] || std::max(positive, negative) >= kActionPressThreshold;
            g_eval_down_buf[i] = pressed;
            g_eval_axis_buf[i] = meta.kind == 2
                ? std::clamp(positive - negative, -1.0f, 1.0f)
                : static_cast<float>(pressed);
        }
        tl_full_action_events.fill(0);
        script_host_update_input_state(g_eval_down_buf, g_eval_axis_buf, false);
    } catch (...) {
        tl_full_action_events.fill(0);
        script_host_clear_input_state(true);
    }
    return game_result;
}

bool install_full_input_hook(const uint8_t* base, size_t image_size, const FullInputProfile& profile) {
    uintptr_t wrapper_rva = 0;
    uintptr_t target_rva = 0;
    if (profile.action_count == 0 || profile.action_count > kMaxSupportedActions ||
        image_size < profile.action_table_rva + profile.action_count * profile.action_desc_stride ||
        base[profile.gameplay_input_call_rva] != 0xE8 ||
        base[profile.action_pressed_axis_call_rva] != 0xE8 ||
        !decode_rip_relative_rva(base, image_size, profile.gameplay_input_call_rva, 1, 5, wrapper_rva) ||
        !decode_rip_relative_rva(base, image_size, profile.action_pressed_axis_call_rva, 1, 5, target_rva) ||
        wrapper_rva != profile.action_pressed_rva || target_rva != profile.action_axis_rva) {
        log_line("WARN", "input_api disabled: full-build gameplay input call mismatch");
        return false;
    }
    std::vector<ActionMeta> meta;
    std::vector<std::string> names;
    meta.reserve(profile.action_count);
    names.reserve(profile.action_count);
    for (size_t i = 0; i < profile.action_count; ++i) {
        const uint8_t* desc = base + profile.action_table_rva + i * profile.action_desc_stride;
        const auto* name_ptr = *reinterpret_cast<const char* const*>(desc);
        std::string name;
        if (desc[0x08] > 2 || !read_module_ascii_cstr(base, image_size, name_ptr, name)) {
            log_line("WARN", "input_api disabled: invalid full-build ActionDesc at index %zu", i);
            return false;
        }
        meta.push_back({desc[0x08], desc[0x2C], desc[0x2D], desc[0x2A], desc[0x2F] != 0, desc[0x29] != 0});
        names.push_back(std::move(name));
    }
    g_full_input_profile = &profile;
    g_action_meta = std::move(meta);
    g_eval_down_buf.assign(profile.action_count, 0);
    g_eval_axis_buf.assign(profile.action_count, 0.0f);
    script_host_register_input_actions(names);
    g_full_input_base = reinterpret_cast<uintptr_t>(base);
    g_full_eval = reinterpret_cast<FullInputEvalFn>(g_full_input_base + profile.input_eval_rva);
    g_full_keyboard_context = reinterpret_cast<FullKeyboardContextFn>(g_full_input_base + profile.keyboard_context_rva);
    g_full_gamepad_context = reinterpret_cast<FullGamepadContextFn>(g_full_input_base + profile.gamepad_context_rva);
    void* target = const_cast<uint8_t*>(base + target_rva);
    MH_STATUS status = MH_CreateHook(target, reinterpret_cast<void*>(&full_action_axis_detour),
                                      reinterpret_cast<void**>(&g_original_full_action_axis));
    if (status == MH_OK) {
        status = MH_EnableHook(target);
        if (status != MH_OK) MH_RemoveHook(target);
    }
    if (status != MH_OK) {
        log_line("WARN", "input_api full-build hook failed (%d)", static_cast<int>(status));
        return false;
    }
    const bool events_verified = std::all_of(profile.action_event_calls.begin(), profile.action_event_calls.end(),
        [&](uintptr_t call) {
            uintptr_t rva = 0;
            return base[call] == 0xE8 && decode_rip_relative_rva(base, image_size, call, 1, 5, rva) &&
                rva == profile.action_event_rva;
        });
    void* event_target = const_cast<uint8_t*>(base + profile.action_event_rva);
    bool events_active = false;
    if (events_verified && MH_CreateHook(event_target, reinterpret_cast<void*>(&full_action_event_detour),
            reinterpret_cast<void**>(&g_original_full_action_event)) == MH_OK) {
        events_active = MH_EnableHook(event_target) == MH_OK;
        if (!events_active) MH_RemoveHook(event_target);
    }
    g_input_api_active.store(true, std::memory_order_release);
    log_line("INFO", "input_api active (full Steam build, actions=%zu, action_events=%s)", profile.action_count,
             events_active ? "ACTIVE" : "INACTIVE");
    return true;
}

} // namespace

bool install_tick_hook() {
    HMODULE module = GetModuleHandleW(nullptr);
    if (!module) return false;
    const size_t image_size = module_pe_image_size(module);
    if (image_size == 0) return false;
    const auto* base = reinterpret_cast<const uint8_t*>(module);

    uintptr_t sim_step_rva = 0;
    const bool full_27140130 = is_full_game_27140130(g_game_executable_hash);
    const bool full_27184849 = is_full_game_27184849(g_game_executable_hash);
    const bool full = full_27140130 || full_27184849;
    const char* step_pattern = full_27184849 ? kFullSimStep27184849AobPattern
        : (full_27140130 ? kFullSimStepAobPattern : kSimStepAobPattern);
    const char* callsite_pattern = full_27184849 ? kFullSimStepCallsite27184849AobPattern
        : (full_27140130 ? kFullSimStepCallsiteAobPattern : kSimStepCallsiteAobPattern);
    const uintptr_t dt_offset = full ? 82 : 26;
    size_t step_matches = 0;
    if (!scan_module_text_unique(module, step_pattern, sim_step_rva, &step_matches)) {
        log_line("WARN", "tick_events disabled: Sim::step AOB matches=%zu", step_matches);
        return false;
    }

    uintptr_t callsite_rva = 0;
    size_t site_matches = 0;
    if (!scan_module_text_unique(module, callsite_pattern, callsite_rva, &site_matches)) {
        log_line("WARN", "tick_events disabled: Sim::step callsite AOB matches=%zu", site_matches);
        return false;
    }

    uintptr_t decoded_step_rva = 0;
    if (!decode_rip_relative_rva(base, image_size, callsite_rva + 16, 1, 5, decoded_step_rva) ||
        decoded_step_rva != sim_step_rva) {
        log_line("WARN", "tick_events disabled: callsite target mismatch (0x%08llX vs 0x%08llX)",
                 static_cast<unsigned long long>(decoded_step_rva),
                 static_cast<unsigned long long>(sim_step_rva));
        return false;
    }

    uintptr_t dt_rva = 0;
    if (!decode_rip_relative_rva(base, image_size, callsite_rva + dt_offset, 4, 8, dt_rva) ||
        dt_rva + sizeof(float) > image_size) {
        log_line("WARN", "tick_events disabled: could not decode g_sim_dt address");
        return false;
    }

    const auto* dt_ptr = reinterpret_cast<const float*>(base + dt_rva);
    const float initial_dt = *dt_ptr;
    if (!std::isfinite(initial_dt) || initial_dt < 0.001f || initial_dt > 0.25f) {
        log_line("WARN", "tick_events disabled: unexpected g_sim_dt value (%.6f)", initial_dt);
        return false;
    }

    g_sim_dt_ptr = dt_ptr;
    g_gameplay_sim_step_return = base + callsite_rva + 16 + 5;
    g_gameplay_tick_counter.store(0, std::memory_order_relaxed);

    void* const target = const_cast<uint8_t*>(base + sim_step_rva);
    MH_STATUS status = MH_CreateHook(target, reinterpret_cast<void*>(&sim_step_detour),
                                     reinterpret_cast<void**>(&g_original_sim_step));
    if (status == MH_OK) {
        status = MH_EnableHook(target);
        if (status != MH_OK) MH_RemoveHook(target);
    }
    if (status != MH_OK) {
        log_line("WARN", "tick_events hook failed (%d)", static_cast<int>(status));
        return false;
    }

    g_tick_hook_active.store(true, std::memory_order_release);
    log_line("INFO", "tick_events active (Sim::step RVA=0x%08llX, g_sim_dt RVA=0x%08llX, dt=%.6fs)",
             static_cast<unsigned long long>(sim_step_rva),
             static_cast<unsigned long long>(dt_rva),
             static_cast<double>(initial_dt));
    return true;
}

bool install_input_hook() {
    HMODULE module = GetModuleHandleW(nullptr);
    if (!module) return false;
    const size_t image_size = module_pe_image_size(module);
    if (image_size == 0) return false;
    const auto* base = reinterpret_cast<const uint8_t*>(module);
    if (const auto* profile = active_full_input_profile()) {
        return install_full_input_hook(base, image_size, *profile);
    }

    uintptr_t eval_slot_rva = 0;
    size_t eval_matches = 0;
    if (!scan_module_text_unique(module, kInputEvalSlotAobPattern, eval_slot_rva, &eval_matches)) {
        log_line("WARN", "input_api disabled: eval_binding_slot AOB matches=%zu", eval_matches);
        return false;
    }

    uintptr_t active_check_rva = 0;
    size_t active_matches = 0;
    if (!scan_module_text_unique(module, kInputActiveCheckAobPattern, active_check_rva, &active_matches)) {
        log_line("WARN", "input_api disabled: input_active_check AOB matches=%zu", active_matches);
        return false;
    }

    uintptr_t callsite_rva = 0;
    size_t site_matches = 0;
    if (!scan_module_text_unique(module, kInputFrameCallsiteAobPattern, callsite_rva, &site_matches)) {
        log_line("WARN", "input_api disabled: input frame callsite AOB matches=%zu", site_matches);
        return false;
    }

    uintptr_t decoded_callee_rva = 0;
    if (!decode_rip_relative_rva(base, image_size, callsite_rva + 50, 1, 5, decoded_callee_rva) ||
        decoded_callee_rva != active_check_rva) {
        log_line("WARN", "input_api disabled: callsite callee mismatch (0x%08llX vs 0x%08llX)",
                 static_cast<unsigned long long>(decoded_callee_rva),
                 static_cast<unsigned long long>(active_check_rva));
        return false;
    }

    uintptr_t desc_table_rva = 0;
    if (!decode_rip_relative_rva(base, image_size, active_check_rva + 0x40, 3, 7, desc_table_rva)) {
        log_line("WARN", "input_api disabled: could not decode ActionDesc table RVA");
        return false;
    }

    if (active_check_rva + 0x58 + sizeof(uint32_t) > image_size) {
        log_line("WARN", "input_api disabled: ActionDesc size offset out of range");
        return false;
    }
    uint32_t table_bytes = 0;
    std::memcpy(&table_bytes, base + active_check_rva + 0x58, sizeof(table_bytes));
    if (table_bytes == 0 || (table_bytes % kActionDescStride) != 0) {
        log_line("WARN", "input_api disabled: unexpected ActionDesc table size (0x%X)", table_bytes);
        return false;
    }
    const size_t action_count = table_bytes / kActionDescStride;
    if (action_count == 0 || action_count > kMaxSupportedActions ||
        desc_table_rva > image_size || table_bytes > image_size - desc_table_rva) {
        log_line("WARN", "input_api disabled: invalid ActionDesc count (%zu)", action_count);
        return false;
    }

    std::vector<ActionMeta> meta;
    std::vector<std::string> names;
    meta.reserve(action_count);
    names.reserve(action_count);

    for (size_t i = 0; i < action_count; ++i) {
        const uint8_t* desc = base + desc_table_rva + i * kActionDescStride;
        const char* name_ptr = *reinterpret_cast<const char* const*>(desc);
        std::string name;
        if (!read_module_ascii_cstr(base, image_size, name_ptr, name)) {
            log_line("WARN", "input_api disabled: invalid ActionDesc name at index %zu", i);
            return false;
        }
        meta.push_back({desc[0x08], desc[0x2C], desc[0x2D]});
        names.push_back(std::move(name));
    }

    g_action_meta = std::move(meta);
    g_eval_down_buf.assign(action_count, 0);
    g_eval_axis_buf.assign(action_count, 0.0f);
    script_host_register_input_actions(names);

    g_eval_binding_slot = reinterpret_cast<InputEvalSlotFn>(const_cast<uint8_t*>(base + eval_slot_rva));
    g_input_frame_return = base + callsite_rva + 50 + 5;
    g_input_sampled_this_frame.store(false, std::memory_order_release);

    void* const target = const_cast<uint8_t*>(base + active_check_rva);
    MH_STATUS status = MH_CreateHook(target, reinterpret_cast<void*>(&input_active_detour),
                                     reinterpret_cast<void**>(&g_original_input_active));
    if (status == MH_OK) {
        status = MH_EnableHook(target);
        if (status != MH_OK) MH_RemoveHook(target);
    }
    if (status != MH_OK) {
        log_line("WARN", "input_api hook failed (%d)", static_cast<int>(status));
        return false;
    }

    g_input_api_active.store(true, std::memory_order_release);
    log_line("INFO", "input_api active (actions=%zu, eval_slot RVA=0x%08llX, hook RVA=0x%08llX)",
             action_count,
             static_cast<unsigned long long>(eval_slot_rva),
             static_cast<unsigned long long>(active_check_rva));
    return true;
}

bool install_cursor_mode_hook() {
    HMODULE module = GetModuleHandleW(nullptr);
    if (!module) return false;
    const size_t image_size = module_pe_image_size(module);
    if (image_size == 0) return false;
    const auto* base = reinterpret_cast<const uint8_t*>(module);
    const bool full_27140130 = is_full_game_27140130(g_game_executable_hash);
    const bool full_27184849 = is_full_game_27184849(g_game_executable_hash);
    const bool full = full_27140130 || full_27184849;
    const auto* grab_pattern = full_27184849 ? kFullMouseGrabGate27184849AobPattern
        : (full_27140130 ? kFullMouseGrabGateAobPattern : kMouseGrabGateAobPattern);
    const auto* focus_pattern = full_27184849 ? kFullMouseFocusGate27184849AobPattern
        : (full_27140130 ? kFullMouseFocusGateAobPattern : kMouseFocusGateAobPattern);
    const uintptr_t expected_full_flags_rva = full_27184849 ? 0x013D0FA0 : 0x0135DDA0;

    uintptr_t grab_gate_rva = 0;
    size_t grab_matches = 0;
    if (!scan_module_text_unique(module, grab_pattern, grab_gate_rva, &grab_matches)) {
        log_line("WARN", "cursor mode disabled: mouse grab gate AOB matches=%zu", grab_matches);
        return false;
    }

    uintptr_t focus_gate_rva = 0;
    size_t focus_matches = 0;
    if (!scan_module_text_unique(module, focus_pattern, focus_gate_rva, &focus_matches)) {
        log_line("WARN", "cursor mode disabled: mouse focus gate AOB matches=%zu", focus_matches);
        return false;
    }

    uintptr_t grab_flags_rva = 0;
    uintptr_t focus_flags_rva = 0;
    uintptr_t focus_jmp_rva = 0;
    const bool grab_matches_flags = full ||
        decode_rip_relative_rva(base, image_size, grab_gate_rva + 8, 1, 5, grab_flags_rva);
    if (!grab_matches_flags ||
        !decode_rip_relative_rva(base, image_size, focus_gate_rva + 8, 1, 5, focus_flags_rva) ||
        !decode_rip_relative_rva(base, image_size, focus_gate_rva + (full ? 23 : 20), 1, 5, focus_jmp_rva) ||
        focus_flags_rva != (full ? expected_full_flags_rva : grab_flags_rva) ||
        focus_jmp_rva != grab_gate_rva + (full ? 0 : 34)) {
        log_line("WARN", "cursor mode disabled: mouse gate cross-check failed");
        return false;
    }

    g_mouse_focus_return = base + focus_gate_rva + 8 + 5;
    g_ui_cursor_mode.store(false, std::memory_order_release);

    void* const target = const_cast<uint8_t*>(base + focus_flags_rva);
    MH_STATUS status = MH_CreateHook(target, reinterpret_cast<void*>(&sdl_get_window_flags_detour),
                                     reinterpret_cast<void**>(&g_original_sdl_get_window_flags));
    if (status == MH_OK) {
        status = MH_EnableHook(target);
        if (status != MH_OK) MH_RemoveHook(target);
    }
    if (status != MH_OK) {
        log_line("WARN", "cursor mode hook failed (%d)", static_cast<int>(status));
        return false;
    }

    g_cursor_hook_active.store(true, std::memory_order_release);
    log_line("INFO", "in-game cursor mode active (Ctrl+F12 toggle, flags thunk RVA=0x%08llX)",
             static_cast<unsigned long long>(focus_flags_rva));
    return true;
}

void sim_input_on_frame_begin(bool in_menu) {
    const bool sampled = g_input_sampled_this_frame.exchange(false, std::memory_order_acq_rel);
    if (!g_input_api_active.load(std::memory_order_acquire)) return;
    // Only clear when no gameplay sample occurred this frame (main menu / pause) or MODS panel is open.
    // Avoid clearing after a valid gameplay sample on mid-frame ImGui focus transitions.
    if (in_menu || !sampled || g_panel_open) {
        tl_full_action_events.fill(0);
        script_host_clear_input_state(true);
    }
}

} // namespace dt_hook
