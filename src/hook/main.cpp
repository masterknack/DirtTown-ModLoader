#include "state.hpp"
#include "script_host.hpp"
#include "paint_shop.hpp"

namespace dt_hook {

DWORD WINAPI hook_thread(void*) {
    if (!read_session_metadata()) {
        log_line("ERROR", "active-mods.tsv is missing or invalid; hook not installed");
        return 1;
    }
    g_resource_status_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!g_resource_status_event) {
        g_resource_api_state = "HOOK_FAILED";
        log_line("ERROR", "failed to create status event (%lu)", GetLastError());
    } else {
        install_resource_api();
    }
    if (g_resource_api_state == "ACTIVE") {
        install_parser_diagnostic_hook();
        if (g_native_menu_requested && install_native_menu()) {
            g_native_menu_active.store(true, std::memory_order_release);
        }
        install_frame_ui_hook();
        install_tick_hook();
        install_input_hook();
        install_cursor_mode_hook();
        install_world_camera_hooks();
        install_map_and_hud_hooks();
        if (g_overlay_mode == "DYNAMIC" && !g_scripts.empty()) {
            log_line("DEBUG", "paint shop hook: %s", install_paint_shop_hook() ? "ACTIVE" : "INACTIVE");
            script_host_initialize_from_session();
        }
    } else {
        g_parser_hook_state = g_resource_api_state == "UNSUPPORTED_BUILD" ? "UNSUPPORTED_BUILD" : "HOOK_FAILED";
    }
    g_resource_status_dirty.store(true, std::memory_order_release);
    HANDLE status_thread = CreateThread(nullptr, 0, resource_status_writer_thread, nullptr, 0, nullptr);
    if (!status_thread) {
        g_resource_api_state = "HOOK_FAILED";
        log_line("ERROR", "failed to start status writer thread (%lu)", GetLastError());
    } else {
        CloseHandle(status_thread);
        if (g_resource_status_event) SetEvent(g_resource_status_event);
    }
    if (write_hook_ready(g_runtime_directory)) {
        log_line("INFO", "ready (session=%s, pid=%lu, api=%s, menu=%s, frame_ui=%s, tick=%s, input=%s, cursor=%s, world=%s, camera=%s, map=%s, hud=%s, vehicle=%s, features=%s, weather=%s, env=%s)",
                 g_session_id.c_str(), GetCurrentProcessId(), g_resource_api_state.c_str(),
                 g_native_menu_active.load(std::memory_order_acquire) ? "ACTIVE" : "INACTIVE",
                 g_in_game_ui_active.load(std::memory_order_acquire) ? "ACTIVE" : "INACTIVE",
                 g_tick_hook_active.load(std::memory_order_acquire) ? "ACTIVE" : "INACTIVE",
                 g_input_api_active.load(std::memory_order_acquire) ? "ACTIVE" : "INACTIVE",
                 g_cursor_hook_active.load(std::memory_order_acquire) ? "ACTIVE" : "INACTIVE",
                 g_world_api_active.load(std::memory_order_acquire) ? "ACTIVE" : "INACTIVE",
                 g_camera_api_active.load(std::memory_order_acquire) ? "ACTIVE" : "INACTIVE",
                 g_map_api_active.load(std::memory_order_acquire) ? "ACTIVE" : "INACTIVE",
                 g_native_hud_api_active.load(std::memory_order_acquire) ? "ACTIVE" : "INACTIVE",
                 g_vehicle_api_active.load(std::memory_order_acquire) ? "ACTIVE" : "INACTIVE",
                 g_game_features_active.load(std::memory_order_acquire) ? "ACTIVE" : "INACTIVE",
                 g_weather_control_active.load(std::memory_order_acquire) ? "ACTIVE" : "INACTIVE",
                 g_env_control_active.load(std::memory_order_acquire) ? "ACTIVE" : "INACTIVE");
    } else {
        log_line("WARN", "failed to write hook handshake (session=%s)", g_session_id.c_str());
    }
    return 0;
}

} // namespace dt_hook

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        dt_hook::g_module = instance;
        DisableThreadLibraryCalls(instance);
        HANDLE thread = CreateThread(nullptr, 0, dt_hook::hook_thread, nullptr, 0, nullptr);
        if (thread) CloseHandle(thread);
    }
    return TRUE;
}
