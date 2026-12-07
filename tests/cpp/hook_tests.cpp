#include "state.hpp"
#include "scanner.hpp"
#include "script_host.hpp"
#include "paint_shop.hpp"
#include "vehicle_paint.hpp"
#include "vehicle_paint_catalog.hpp"

using namespace dt_hook;

namespace {

void balance_hook_test_detour() {}

bool test_trampoline_resumes_at_avx_instruction() {
    // The full build's balance renderer has ten legacy prologue bytes,
    // followed by a VEX instruction. The jump back must land on the VEX prefix.
    constexpr uint8_t prologue[] = {
        0x57, 0x56, 0x53, 0x48, 0x81, 0xEC, 0x60, 0x01, 0x00, 0x00,
        0xC5, 0xF8, 0x11, 0xB4, 0x24, 0xF0, 0x00, 0x00, 0x00,
    };
    constexpr size_t copied_size = 10;
    auto* code = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!code) return false;
    std::memcpy(code, prologue, sizeof(prologue));
    auto* unsupported = code + 64;
    std::memcpy(unsupported, prologue + copied_size, sizeof(prologue) - copied_size);
    DWORD old_protection = 0;
    bool ok = VirtualProtect(code, 4096, PAGE_EXECUTE_READ, &old_protection) != FALSE;
    void* original = nullptr;
    auto* detour = reinterpret_cast<void*>(&balance_hook_test_detour);
    if (ok) {
        ok = MH_CreateHook(code, detour, &original) == MH_OK;
        if (ok) {
            const auto* trampoline = static_cast<const uint8_t*>(original);
            uintptr_t resume = 0;
            std::memcpy(&resume, trampoline + copied_size + 6, sizeof(resume));
            ok = std::memcmp(trampoline, prologue, copied_size) == 0 &&
                trampoline[copied_size] == 0xFF && trampoline[copied_size + 1] == 0x25 &&
                resume == reinterpret_cast<uintptr_t>(code + copied_size);
            if (ok) ok = MH_EnableHook(code) == MH_OK && code[0] == 0xE9;
            ok = (MH_RemoveHook(code) == MH_OK) && ok;
            ok = ok && std::memcmp(code, prologue, sizeof(prologue)) == 0;
        }
        const MH_STATUS unsupported_status = MH_CreateHook(unsupported, detour, nullptr);
        if (unsupported_status == MH_OK) MH_RemoveHook(unsupported);
        ok = ok && unsupported_status == MH_ERROR_UNSUPPORTED_FUNCTION;
    }
    VirtualFree(code, 0, MEM_RELEASE);
    return ok;
}

size_t g_test_allocations = 0;
size_t g_test_frees = 0;

void* __cdecl test_game_malloc(size_t size) {
    ++g_test_allocations;
    return std::malloc(size);
}

void __cdecl test_game_free(void* pointer) {
    if (pointer) ++g_test_frees;
    std::free(pointer);
}

void* __cdecl failing_game_malloc(size_t) {
    ++g_test_allocations;
    return nullptr;
}

int __cdecl passthrough_stub(unsigned long long, FILE*, const char*, void*, va_list) {
    return 123;
}

int invoke_vfprintf(const char* format, ...) {
    va_list arguments;
    va_start(arguments, format);
    g_original_common_vfprintf = &passthrough_stub;
    const int result = common_vfprintf_detour(0, stderr, format, nullptr, arguments);
    va_end(arguments);
    return result;
}

int invoke_ucrt_vfprintf(UcrtCommonVfprintfFunction target, FILE* stream, const char* format, ...) {
    va_list arguments;
    va_start(arguments, format);
    const int result = target(0, stream, format, nullptr, arguments);
    va_end(arguments);
    return result;
}

bool write_test_file(const std::wstring& path, const std::string& contents) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const BOOL ok = WriteFile(file, contents.data(), static_cast<DWORD>(contents.size()),
                              &written, nullptr);
    CloseHandle(file);
    return ok && written == contents.size();
}

}  // namespace

int main() {
    const double teal[]{0.12, 0.64, 0.61};
    const double invalid_paint[]{0.5, 1.5, 0.7};
    if (paint_shop_add("mod.teal", teal) || paint_shop_count() != 1 ||
        strcmp(paint_shop_add("mod.teal", teal), "duplicate_id") != 0 ||
        strcmp(paint_shop_add("mod.bad", invalid_paint), "invalid_color") != 0 ||
        paint_shop_add("another.teal", teal) ||
        strcmp(paint_shop_add("third.teal", teal), "palette_full") != 0) return 234;
    paint_shop_truncate(1);
    if (paint_shop_count() != 1 || paint_shop_add("third.teal", teal)) return 235;
    paint_shop_truncate(0);
    const auto* excavator_bucket = find_vehicle_paint_area("excavator", "bucket");
    const auto* loader_bucket = find_vehicle_paint_area("large_loader", "bucket");
    constexpr std::array<float, 3> color{0.25f, 0.5f, 0.75f};
    if (std::size(kVehiclePaintAreas) != 43 || !excavator_bucket || !loader_bucket ||
        excavator_bucket->palette_model != "excavator_bucket" ||
        loader_bucket->palette_model != "large_bucket" ||
        vehicle_paint_input_error("dozer", "track_frames", color) ||
        find_vehicle_paint_area("bandvagn", "body") ||
        find_vehicle_paint_area("hauler", "hood")) return 245;
    const std::wstring test_dir = module_directory();
    const std::wstring runtime_dir = test_dir + L"\\.runtime";
    CreateDirectoryW(runtime_dir.c_str(), nullptr);
    g_runtime_directory = runtime_dir;

    g_mod_data_valid = true;
    g_mods.push_back({L"better-truck", L"BetterTruck", 1});
    g_resources.push_back({L"machines/truck.toml", L"better-truck", L"BetterTruck",
                           std::string(64, 'a'), "NOT_ACCESSED"});

    g_api_events.push_back({1, 2100, "RESOURCE_OPEN", L"machines/other.toml",
        L"better-truck", L"BetterTruck", "READ_OK", "PACK", 4, ""});
    g_api_events.push_back({2, 3250, "RESOURCE_OPEN", L"machines/truck.toml",
        L"better-truck", L"BetterTruck", "FALLBACK", "PACK_FALLBACK", 48,
        "source hash changed after activation"});
    const RuntimeEvent* latest_event = latest_resource_event_locked(g_resources[0]);
    if (!latest_event || latest_event->sequence != 2) return 20;
    const std::wstring latest_event_text = runtime_event_text(latest_event);
    if (latest_event_text.find(L"FALLBACK/PACK_FALLBACK") == std::wstring::npos ||
        latest_event_text.find(L"48 B") == std::wstring::npos ||
        latest_event_text.find(L"t+3s") == std::wstring::npos ||
        latest_event_text.find(L"source hash changed after activation") == std::wstring::npos) return 21;
    if (runtime_event_color(latest_event) != RGB(235, 190, 111) ||
        latest_resource_event_locked({L"machines/missing.toml", L"better-truck", L"BetterTruck"}) ||
        runtime_event_text(nullptr) != L"Not accessed yet") return 22;

    g_session_id = "0123456789abcdef0123456789abcdef";
    g_archive_hash = std::string(64, 'b');
    g_game_executable_hash = std::string(64, 'c');
    g_overlay_mode = "DYNAMIC";
    const std::string resource_path_hex = encode_hex("machines/truck.toml");
    const std::string mod_id_hex = encode_hex("better-truck");
    const std::string mod_name_hex = encode_hex("BetterTruck");
    const std::string status_payload = std::string(kResourceApiMagic) +
        "\nSESSION\t" + g_session_id + "\nPID\t" + std::to_string(GetCurrentProcessId()) +
        "\nSTATE\tACTIVE\nARCHIVE\t" + g_archive_hash + "\nGAME\t" + g_game_executable_hash +
        "\nHOOK_CALLS\t5\nMOD_RESOURCE_CALLS\t1\nPARSER_HOOK\tACTIVE\nMODE\tDYNAMIC" +
        "\nEVENTS_DROPPED\t0\nSUMMARY\t1\t0\t0\t1\t1\t0\nMOD\t" + mod_id_hex +
        "\t" + mod_name_hex + "\t1\t0\t0\t1\t1\nFILE\t" + resource_path_hex + "\t" +
        mod_id_hex + "\t" + mod_name_hex + "\t" + std::string(64, 'a') +
        "\tREAD_OK\t1\t1\t0\nEVENT\t1\t3250\tRESOURCE_OPEN\t" + resource_path_hex +
        "\t" + mod_id_hex + "\t" + mod_name_hex + "\tOVERRIDDEN\tMOD\t48\t" +
        encode_hex("source hash changed after activation") + "\n";
    const std::wstring api_test_path = runtime_dir + L"\\resource-api." +
        std::to_wstring(GetCurrentProcessId()) + L".tsv";
    if (api_test_path.empty() || !write_test_file(api_test_path, status_payload) ||
        !read_resource_api_status() || !g_runtime_status_valid || g_runtime_state != "ACTIVE" ||
        g_overlay_mode != "DYNAMIC" || g_resources[0].state != "READ_OK" ||
        g_resources[0].attempts != 1 || g_runtime_mod_resource_calls != 1) return 23;
    g_native_menu_requested = true;
    const std::string menu_status = kMenuResourceApiMagic + status_payload.substr(status_payload.find('\n'));
    const std::string menu_row = "NATIVE_MENU\tmodloader.mod_list\tACTIVE\t2\n";
    g_runtime_status_valid = false;
    if (!write_test_file(api_test_path, menu_status + menu_row) || !read_resource_api_status()) return 30;
    for (const std::string& row : std::vector<std::string>{
            "", menu_row + menu_row, "NATIVE_MENU\tmodloader.mod_list\tUNAVAILABLE\t1\n",
            "NATIVE_MENU\tmodloader.mod_list\tACTIVE\t18446744073709551616\n"}) {
        g_runtime_status_valid = false;
        if (!write_test_file(api_test_path, menu_status + row) || read_resource_api_status() ||
            g_runtime_status_valid) return 31;
    }
    g_native_menu_requested = false;
    DeleteFileW(api_test_path.c_str());

    unsigned int high_pid = 0;
    if (!parse_u32("2500000", high_pid) || high_pid != 2500000u) return 32;
    if (!parse_u32("4294967295", high_pid) || high_pid != 4294967295u) return 33;
    if (parse_u32("4294967296", high_pid)) return 34;

    g_resource_api_state = "ACTIVE";
    g_parser_hook_state = "ACTIVE";
    g_resources[0].attempts = 1;
    g_resources[0].successes = 1;
    g_resources[0].failures = 0;
    g_resources[0].state = "READ_OK";
    g_resources[0].parser_errors = 0;
    const LiveUiSnapshot live_ok = capture_live_ui_snapshot();
    if (!live_ok.mod_data_valid || live_ok.counts.confirmed != 1 || live_ok.counts.errors != 0 ||
        live_ok.mods.size() != 1 || live_ok.mods[0].confirmed != 1 ||
        !live_ok.resources[0].has_event || live_ok.resources[0].latest_event.sequence != 2) return 35;
    if (filtered_snapshot_rows(live_ok, 0).size() != 2) return 36;
    if (!filtered_snapshot_rows(live_ok, 1).empty()) return 37;
    if (!filtered_snapshot_rows(live_ok, 2).empty()) return 38;
    if (filtered_snapshot_rows(live_ok, 3).size() != 2) return 39;

    if (std::strlen(MODLOADER_VERSION) == 0) return 40;

    int parsed_priority = 0;
    if (!parse_i32("-42", parsed_priority) || parsed_priority != -42) return 41;
    if (!parse_i32("100", parsed_priority) || parsed_priority != 100) return 42;
    if (parse_i32("-", parsed_priority) || parse_i32("999999999999", parsed_priority)) return 43;

    std::vector<CatalogMod> initial_catalog = {
        {L"mod-a", L"ModA", true, true, 0, 2, 2, 2, {L"machines/truck.toml", L"machines/dozer.toml"}},
        {L"mod-b", L"ModB", true, true, 1, 1, 1, 0, {L"machines/truck.toml"}},
        {L"mod-c", L"ModC", false, true, 2, 0, 1, 0, {L"machines/dozer.toml"}},
    };
    std::vector<CatalogMod> draft_catalog = initial_catalog;
    g_draft_overlay_mode = g_overlay_mode;
    g_draft_profile_name = g_profile_name;
    g_draft_debug_mode = g_debug_mode;
    if (draft_has_changes(initial_catalog, draft_catalog)) return 44;
    DraftPreview preview = recompute_draft_preview(draft_catalog);
    if (preview.enabled_count != 2 || preview.effective_total != 2 ||
        preview.winning_counts[0] != 2 || preview.winning_counts[1] != 0 ||
        preview.lost_counts[1] != 1 || preview.conflicts.size() != 1 ||
        preview.conflicts[0].winner != L"ModA" || preview.conflicts[0].losers.size() != 1 ||
        preview.conflicts[0].losers[0] != L"ModB") return 45;

    if (!move_draft_mod(draft_catalog, 1, -1) || move_draft_mod(draft_catalog, 0, -1)) return 46;
    if (!draft_has_changes(initial_catalog, draft_catalog) ||
        !draft_mod_changed(initial_catalog, draft_catalog, 0)) return 47;
    preview = recompute_draft_preview(draft_catalog);
    if (preview.winning_counts[0] != 1 || preview.winning_counts[1] != 1 ||
        preview.lost_counts[1] != 1 || preview.conflicts.size() != 1 ||
        preview.conflicts[0].winner != L"ModB" || preview.conflicts[0].losers[0] != L"ModA") return 48;

    if (!toggle_draft_mod(draft_catalog, 2) || !toggle_draft_mod(draft_catalog, 1)) return 49;
    preview = recompute_draft_preview(draft_catalog);
    if (preview.enabled_count != 2 || preview.effective_total != 2 ||
        preview.winning_counts[0] != 1 || preview.winning_counts[1] != 0 ||
        preview.winning_counts[2] != 1 || !preview.conflicts.empty()) return 50;

    // Write and inspect pending-config.<PID>.tsv including DEBUG flag.
    const DWORD test_pid = GetCurrentProcessId();
    if (!write_pending_mod_config(runtime_dir, g_session_id, test_pid, draft_catalog,
                                  "APPLY_AND_RESTART", "DYNAMIC", true, L"MyProfile", true, true)) return 51;
    std::string pending_contents;
    const std::wstring pending_file = runtime_dir + L"\\pending-config." + std::to_wstring(test_pid) + L".tsv";
    if (!read_file(pending_file, pending_contents)) return 52;
    DeleteFileW(pending_file.c_str());
    if (pending_contents.find(std::string(kPendingConfigMagic) + "\nSESSION\t" + g_session_id) != 0 ||
        pending_contents.find("\nACTION\tAPPLY_AND_RESTART\nMODE\tDYNAMIC\nPROFILE\t" +
                              encode_hex("MyProfile") + "\nDEBUG\t1\n") == std::string::npos ||
        pending_contents.find("MOD\t" + encode_hex("ModB") + "\t1\nMOD\t" + encode_hex("ModA") +
                              "\t0\nMOD\t" + encode_hex("ModC") + "\t1\n") == std::string::npos) return 53;

    // Verify V6 active-mods.tsv under .runtime/ with DEBUG, CATALOG_META, CATALOG_ERROR, and AVAILABLE_PROFILE.
    const std::wstring manifest_path = runtime_dir + L"\\active-mods.tsv";
    const std::wstring log_file = test_dir + L"\\last.log";
    std::string log_utf8;
    if (!wide_to_utf8(log_file, log_utf8)) return 54;
    const std::string v6_manifest =
        "DIRTTOWN_MODS_V6\n"
        "SESSION\t" + g_session_id + "\n"
        "ARCHIVE\t" + g_archive_hash + "\n"
        "MODE\tARCHIVE\n"
        "LOG\t" + encode_hex(log_utf8) + "\n"
        "NATIVE_MENU\tMOD_LIST\n"
        "DEBUG\t1\n"
        "PROFILE\t" + encode_hex("MyProfile") + "\n"
        "MOD\t" + mod_id_hex + "\t" + mod_name_hex + "\t1\n"
        "FILE\t" + resource_path_hex + "\t" + mod_id_hex + "\t" + mod_name_hex + "\t" + std::string(64, 'a') + "\t\n"
        "CATALOG\t" + mod_id_hex + "\t" + mod_name_hex + "\t1\t1\t0\t2\t1\t1\n"
        "CATALOG\t" + encode_hex("disabled-mod") + "\t" + encode_hex("DisabledMod") + "\t0\t1\t1\t1\t1\t0\n"
        "CATALOG_FILE\t" + mod_name_hex + "\t" + resource_path_hex + "\n"
        "CATALOG_FILE\t" + encode_hex("DisabledMod") + "\t" + resource_path_hex + "\n"
        "CATALOG_META\t" + mod_name_hex + "\t" + encode_hex("Better Truck") + "\t" +
            encode_hex("1.4") + "\t" + encode_hex("John Doe") + "\t" + encode_hex("Fast truck") + "\n"
        "CATALOG_ERROR\t" + encode_hex("DisabledMod") + "\t" + encode_hex("Invalid TOML in bad.toml") + "\n"
        "SCRIPT\t" + mod_id_hex + "\t" + mod_name_hex + "\t" + encode_hex("BetterTruck/scripts/init.lua") +
            "\t" + std::string(64, 'd') + "\t0\n"
        "AVAILABLE_PROFILE\t" + encode_hex("MyProfile") + "\n"
        "AVAILABLE_PROFILE_MOD\t" + encode_hex("MyProfile") + "\t" + mod_name_hex + "\n";
    if (!write_test_file(manifest_path, v6_manifest)) return 55;
    const bool v6_ok = read_session_metadata();
    DeleteFileW(manifest_path.c_str());
    if (!v6_ok || !g_has_catalog || !g_debug_mode || !g_draft_debug_mode || g_profile_name != L"MyProfile" ||
        g_initial_catalog.size() != 2 || g_draft_catalog.size() != 2 ||
        g_scripts.size() != 1 || g_scripts[0].source_path != L"BetterTruck/scripts/init.lua" ||
        !g_draft_catalog[0].enabled || g_draft_catalog[1].enabled ||
        g_draft_catalog[0].display_name != L"Better Truck" || g_draft_catalog[0].version != L"1.4" ||
        g_draft_catalog[0].author != L"John Doe" || g_draft_catalog[0].description != L"Fast truck" ||
        g_draft_catalog[1].validation_error != L"Invalid TOML in bad.toml" ||
        g_available_profiles.size() != 1 || g_available_profiles[0].name != L"MyProfile" ||
        g_draft_catalog[1].files.size() != 1 || g_panel_tab != 0) return 56;

    if (toggle_draft_mod(g_draft_catalog, 1) || g_draft_catalog[1].enabled) return 57;
    if (set_all_draft_mods_enabled(g_draft_catalog, true) != 1 || g_draft_catalog[1].enabled) return 58;
    apply_draft_profile(g_draft_catalog, g_available_profiles, L"MyProfile");
    if (!g_draft_catalog[0].in_profile || g_draft_catalog[1].in_profile) return 59;
    apply_draft_profile(g_draft_catalog, g_available_profiles, L"");
    if (!g_draft_catalog[0].in_profile || !g_draft_catalog[1].in_profile) return 60;

    g_available_profiles.push_back({L"SecondProfile", {L"DisabledMod"}});
    g_draft_profile_name.clear();
    g_saved_catalog = g_draft_catalog;
    g_saved_overlay_mode = g_draft_overlay_mode;
    g_saved_profile_name = g_draft_profile_name;
    g_saved_debug_mode = g_draft_debug_mode;
    if (has_unsaved_manage_changes()) return 61;
    if (!cycle_draft_profile(g_draft_catalog, g_available_profiles, g_draft_profile_name) ||
        g_draft_profile_name != L"MyProfile" || !has_unsaved_manage_changes()) return 62;
    if (!cycle_draft_profile(g_draft_catalog, g_available_profiles, g_draft_profile_name) ||
        g_draft_profile_name != L"SecondProfile" || g_draft_catalog[0].in_profile ||
        !g_draft_catalog[1].in_profile) return 63;
    if (!cycle_draft_profile(g_draft_catalog, g_available_profiles, g_draft_profile_name) ||
        !g_draft_profile_name.empty() || !g_draft_catalog[0].in_profile ||
        !g_draft_catalog[1].in_profile) return 64;
    if (has_unsaved_manage_changes()) return 65;

    // Debug mode toggle should also trigger unsaved badge state.
    g_draft_debug_mode = !g_saved_debug_mode;
    if (!has_unsaved_manage_changes()) return 66;
    g_draft_debug_mode = g_saved_debug_mode;
    if (has_unsaved_manage_changes()) return 67;

    if (invoke_vfprintf("fatal: data/%s: invalid model value %d",
                        "machines/truck.toml", 42) != 123) return 1;
    if (g_parser_diagnostics.size() != 1 || g_resources[0].parser_errors != 1 ||
        g_mods[0].parser_errors != 1) return 2;
    if (g_parser_diagnostics[0].message !=
        "fatal: data/machines/truck.toml: invalid model value 42") return 3;

    invoke_vfprintf("warning: data/machines/truck.toml loaded");
    invoke_vfprintf("fatal: data/machines/other.toml: invalid model");
    if (g_parser_diagnostics.size() != 1 || g_resources[0].parser_errors != 1) return 4;

    invoke_vfprintf("fatal: data/%s: invalid model value %d",
                    "machines/truck.toml", 42);
    if (g_parser_diagnostics.size() != 1 || g_resources[0].parser_errors != 2 ||
        g_mods[0].parser_errors != 2 || g_parser_diagnostics[0].occurrences != 2) return 5;

    std::string known_hash;
    if (!sha256_bytes(std::vector<char>{'a', 'b', 'c'}, known_hash) ||
        known_hash != "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") return 12;

    GameByteString game_string{};
    game_string.data = game_string.storage.inline_data;
    game_string.size = 4;
    std::memcpy(game_string.storage.inline_data, "base", 5);
    void** game_output = reinterpret_cast<void**>(&game_string);
    std::string replacement_error;
    std::vector<char> heap_value(48, 'x');
    if (!replace_game_bytes_with_allocator(game_output, heap_value, replacement_error,
            &test_game_malloc, &test_game_free) ||
        game_string.data == game_string.storage.inline_data || game_string.size != heap_value.size() ||
        std::memcmp(game_string.data, heap_value.data(), heap_value.size()) != 0 ||
        game_string.data[game_string.size] != '\0' || g_test_allocations != 1 || g_test_frees != 0) return 13;

    const std::vector<char> inline_value{'n', 'e', 'w'};
    if (!replace_game_bytes_with_allocator(game_output, inline_value, replacement_error,
            &test_game_malloc, &test_game_free) ||
        game_string.data != game_string.storage.inline_data || game_string.size != inline_value.size() ||
        std::memcmp(game_string.data, inline_value.data(), inline_value.size()) != 0 ||
        g_test_frees != 1) return 14;

    if (!replace_game_bytes_with_allocator(game_output, heap_value, replacement_error,
            &test_game_malloc, &test_game_free)) return 15;
    char* heap_before_growth = game_string.data;
    std::vector<char> larger_value(64, 'z');
    if (!replace_game_bytes_with_allocator(game_output, larger_value, replacement_error,
            &test_game_malloc, &test_game_free) || game_string.data == heap_before_growth ||
        game_string.size != larger_value.size() || g_test_allocations != 3 || g_test_frees != 2 ||
        std::memcmp(game_string.data, larger_value.data(), larger_value.size()) != 0) return 18;
    char* heap_before_failed_growth = game_string.data;
    const size_t size_before_failed_growth = game_string.size;
    std::vector<char> too_large_value(80, 'q');
    if (replace_game_bytes_with_allocator(game_output, too_large_value, replacement_error,
            &failing_game_malloc, &test_game_free) ||
        game_string.data != heap_before_failed_growth || game_string.size != size_before_failed_growth ||
        g_test_frees != 2) return 16;
    if (!replace_game_bytes_with_allocator(game_output, inline_value, replacement_error,
            &test_game_malloc, &test_game_free) || g_test_frees != 3) return 17;

    HMODULE ucrt = GetModuleHandleW(L"ucrtbase.dll");
    if (!ucrt) ucrt = LoadLibraryW(L"ucrtbase.dll");
    if (!ucrt) return 6;
    auto get_ucrt_stream = reinterpret_cast<FILE*(__cdecl*)(unsigned int)>(
        GetProcAddress(ucrt, "__acrt_iob_func"));
    auto ucrt_vfprintf = reinterpret_cast<UcrtCommonVfprintfFunction>(
        GetProcAddress(ucrt, "__stdio_common_vfprintf"));
    if (!get_ucrt_stream || !ucrt_vfprintf) return 7;
    FILE* ucrt_stderr = get_ucrt_stream(2);
    if (!ucrt_stderr || MH_Initialize() != MH_OK) return 8;
    if (!test_trampoline_resumes_at_avx_instruction()) return 233;
    g_parser_diagnostics.clear();
    g_resources[0].parser_errors = 0;
    g_mods[0].parser_errors = 0;
    if (!install_parser_diagnostic_hook()) return 9;
    invoke_ucrt_vfprintf(ucrt_vfprintf, ucrt_stderr,
                         "fatal: data/%s: invalid model value %d\n", "machines/truck.toml", 42);
    if (g_parser_diagnostics.size() != 1 || g_resources[0].parser_errors != 1 ||
        g_mods[0].parser_errors != 1 || g_parser_diagnostics[0].occurrences != 1) return 10;
    invoke_ucrt_vfprintf(ucrt_vfprintf, ucrt_stderr, "warning: data/machines/truck.toml loaded\n");
    invoke_ucrt_vfprintf(ucrt_vfprintf, ucrt_stderr, "fatal: data/machines/other.toml: invalid model\n");
    if (g_parser_diagnostics.size() != 1 || g_resources[0].parser_errors != 1) return 11;
    MH_DisableHook(MH_ALL_HOOKS);
    MH_Uninitialize();

    // --- Lua 5.4 script host, sandbox, TOML patch chaining, and error isolation tests ---
    script_host_shutdown();
    std::string lua_err;

    // 1. Sandbox check + capability check + low-priority wildcard hook.
    const std::string mod_low_lua = R"LUA(
        assert(os == nil and io == nil and package == nil and debug == nil)
        assert(dofile == nil and loadfile == nil and load == nil)
        assert(dt.has("logging") and dt.has("resource_patch") and dt.has("toml_patch"))
        assert(not dt.has("vehicle_api"))
        assert(dt.mod.id == "mod-low" and dt.mod.name == "ModLow")
        dt.on_resource("machines/*.toml", function(ctx)
            local t = dt.toml.mul(ctx.text, "engine.max_torque", 1.5)
            t = dt.toml.add(t, "mass", 250)
            return t
        end)
    )LUA";
    if (!script_host_load_source(L"mod-low", L"ModLow", L"ModLow/scripts/init.lua", mod_low_lua, lua_err)) return 70;

    // 2. High-priority exact-path hook (runs second and preserves comments).
    const std::string mod_high_lua = R"LUA(
        dt.on_resource("machines/truck.toml", function(ctx)
            assert(dt.toml.get(ctx.text, "mass") == 1250)
            assert(dt.toml.get(ctx.text, "engine.max_torque") == 600)
            local color = dt.toml.get(ctx.text, "body.color")
            assert(type(color) == "table" and #color == 3 and color[1] == 0.88 and color[3] == 0.1)
            local t = dt.toml.set(ctx.text, "engine.turbo", true)
            t = dt.toml.set(t, "engine.name", "Super V8")
            t = dt.toml.set(t, "body.color", {0.1, 0.72, 0.95})
            return t
        end)
    )LUA";
    if (!script_host_load_source(L"mod-high", L"ModHigh", L"ModHigh/scripts/init.lua", mod_high_lua, lua_err)) return 71;

    // 3. Broken mod hook must be isolated and not wipe previous patches.
    const std::string mod_bad_lua = R"LUA(
        dt.on_resource("machines/truck.toml", function(ctx)
            error("intentional callback error")
        end)
    )LUA";
    if (!script_host_load_source(L"mod-bad", L"ModBad", L"ModBad/scripts/init.lua", mod_bad_lua, lua_err)) return 72;

    if (!script_host_has_matching_hooks(L"machines/truck.toml") ||
        script_host_has_matching_hooks(L"ui/start.toml")) return 73;

    const std::string sample_toml =
        "mass = 1000 # base mass\n"
        "[body]\n"
        "color = [0.88, 0.62, 0.10] # paint\n"
        "[engine]\n"
        "max_torque = 400 # stock\n"
        "name = \"Stock V6\"\n";
    std::vector<char> toml_bytes(sample_toml.begin(), sample_toml.end());
    const ScriptTransformResult patch_res = apply_resource_scripts(L"machines/truck.toml", toml_bytes);
    const std::string patched_str(toml_bytes.begin(), toml_bytes.end());
    if (!patch_res.modified || patch_res.hooks_matched != 3 || patch_res.hooks_modified != 2 ||
        patch_res.error.find("intentional callback error") == std::string::npos) return 74;
    if (patched_str.find("mass = 1250 # base mass") == std::string::npos ||
        patched_str.find("color = [0.1, 0.72, 0.95] # paint") == std::string::npos ||
        patched_str.find("max_torque = 600 # stock") == std::string::npos ||
        patched_str.find("name = \"Super V8\"") == std::string::npos ||
        patched_str.find("turbo = true") == std::string::npos) return 75;

    // 4. Reject binary Lua bytecode chunks.
    const std::string fake_bytecode("\x1bLua\x54\x00", 6);
    if (script_host_load_source(L"mod-bin", L"ModBin", L"ModBin/scripts/bin.lua", fake_bytecode, lua_err)) return 76;

    // 5. Abort runaway infinite loop via instruction limit hook.
    if (script_host_load_source(L"mod-loop", L"ModLoop", L"ModLoop/scripts/loop.lua", "while true do end", lua_err) ||
        lua_err.find("instruction limit") == std::string::npos) return 77;

    // 6. Enforce 8 MiB memory cap without crashing.
    const std::string oom_lua = "local t = {}; for i = 1, 20000 do t[i] = string.rep('A', 2048) end";
    if (script_host_load_source(L"mod-oom", L"ModOom", L"ModOom/scripts/oom.lua", oom_lua, lua_err)) return 78;

    const ScriptHostSummary summary = script_host_summary();
    if (summary.loaded_scripts != 3 || summary.failed_scripts != 3 ||
        summary.registered_hooks != 3 || summary.patches_applied != 2 ||
        summary.runtime_errors < 4) return 79;

    // --- v0.8.5 AOB scanner & PE section/IAT tests ---
    std::vector<PatternByte> aob;
    if (!parse_aob_pattern("41 57 ?? 89 ?? C3", aob) || aob.size() != 6 || !aob[2].wildcard) return 80;
    const uint8_t sample_code[] = {0x90, 0x90, 0x41, 0x57, 0x12, 0x89, 0x34, 0xC3, 0x90};
    size_t match_off = 0, match_cnt = 0;
    if (!scan_unique_aob(sample_code, sizeof(sample_code), aob, match_off, &match_cnt) ||
        match_off != 2 || match_cnt != 1) return 81;
    const uint8_t dup_code[] = {0x41,0x57,0x01,0x89,0x02,0xC3, 0x41,0x57,0x03,0x89,0x04,0xC3};
    if (scan_unique_aob(dup_code, sizeof(dup_code), aob, match_off, &match_cnt) || match_cnt != 2) return 82;
    const uint8_t* self_text = nullptr;
    size_t self_text_size = 0;
    if (!find_pe_section(GetModuleHandleW(nullptr), ".text", self_text, self_text_size) ||
        !self_text || self_text_size == 0) return 83;
    if (!resolve_pe_iat_function(GetModuleHandleW(nullptr), "malloc") ||
        !resolve_pe_iat_function(GetModuleHandleW(nullptr), "free")) return 84;

    // --- v0.8.5 Lua dt.events.on_frame & dt.ui.* tests (mock draw bridge + circuit breaker) ---
    script_host_shutdown();
    g_frame_hook_active.store(true, std::memory_order_release);
    g_in_game_ui_active.store(true, std::memory_order_release);

    const std::string ui_mod_lua = R"LUA(
        assert(dt.has("in_game_ui") and dt.has("frame_events"))
        local frames = 0
        local turbo = false
        local boost = 1.0
        local clicks = 0
        local saved_ui = nil
        dt.events.on_frame(function(f)
            frames = frames + 1
            assert(f.frame == frames and f.width == 1920 and f.height == 1080)
        end)
        dt.ui.panel("status", "Turbo HUD", function(ui)
            saved_ui = ui
            ui.header("Vehicle")
            ui.text("Frames: " .. tostring(frames), "ok")
            ui.separator()
            local changed
            turbo, changed = ui.checkbox("Turbo", turbo)
            boost = ui.slider("Boost", boost, 1.0, 2.0, 0.25)
            ui.progress(0.5, "Half")
            if ui.button("Reset") then clicks = clicks + 1 end
            ui.same_line(4)
            ui.spacer(6)
        end, { x = 30, y = 40, width = 300, open = true })
        -- Crashing on_frame callback must be auto-disabled after 3 errors.
        local bad_calls = 0
        dt.events.on_frame(function()
            bad_calls = bad_calls + 1
            error("frame boom")
        end)
        -- Verify scoped UI helper cannot be called outside draw callback.
        dt.events.on_frame(function()
            if saved_ui then
                local ok = pcall(function() saved_ui.text("illegal") end)
                assert(not ok)
                saved_ui = nil
            end
        end)
    )LUA";
    if (!script_host_load_source(L"ui-mod", L"UiMod", L"UiMod/scripts/ui.lua", ui_mod_lua, lua_err)) return 85;
    if (script_host_panel_count() != 1) return 86;

    struct MockUiState {
        int begins = 0, ends = 0, texts = 0, headers = 0, buttons = 0, progress = 0, seps = 0, same_lines = 0, spacers = 0;
        std::string last_title;
        std::string last_text;
    } mock_ui;
    UiDrawBridge mock_bridge{};
    mock_bridge.user = &mock_ui;
    mock_bridge.begin_panel = [](void* u, const char*, const char* title, float, float, float, bool, bool, uint8_t, bool*) -> bool {
        auto* s = static_cast<MockUiState*>(u); ++s->begins; s->last_title = title; return true;
    };
    mock_bridge.end_panel = [](void* u) { ++static_cast<MockUiState*>(u)->ends; };
    mock_bridge.text = [](void* u, const char* txt, uint32_t) {
        auto* s = static_cast<MockUiState*>(u); ++s->texts; s->last_text = txt;
    };
    mock_bridge.header = [](void* u, const char*) { ++static_cast<MockUiState*>(u)->headers; };
    mock_bridge.button = [](void* u, const char* lbl, bool) -> bool {
        auto* s = static_cast<MockUiState*>(u); ++s->buttons;
        return std::strstr(lbl, "+##") != nullptr || std::strstr(lbl, "[ ] Turbo") != nullptr;
    };
    mock_bridge.progress = [](void* u, float, const char*) { ++static_cast<MockUiState*>(u)->progress; };
    mock_bridge.separator = [](void* u) { ++static_cast<MockUiState*>(u)->seps; };
    mock_bridge.same_line = [](void* u, float) { ++static_cast<MockUiState*>(u)->same_lines; };
    mock_bridge.spacer = [](void* u, float) { ++static_cast<MockUiState*>(u)->spacers; };

    for (unsigned long long f = 1; f <= 5; ++f) {
        script_host_dispatch_frame({0.016f, f, 1920.0f, 1080.0f, false});
        script_host_render_ui_panels(mock_bridge);
    }
    const ScriptHostSummary ui_sum = script_host_summary();
    if (mock_ui.begins != 5 || mock_ui.ends != 5 || mock_ui.headers != 5 ||
        mock_ui.texts != 5 || mock_ui.last_title != "Turbo HUD" ||
        mock_ui.last_text != "Frames: 5" || mock_ui.progress != 10 ||
        mock_ui.seps != 5 || mock_ui.same_lines != 10 || mock_ui.spacers != 5 ||
        mock_ui.buttons != 20) return 87;
    // Crashing on_frame ran 3 times then auto-disabled (so exactly 3 errors across 5 frames!).
    if (ui_sum.registered_panels != 1 || ui_sum.registered_frame_hooks != 3 ||
        ui_sum.runtime_errors != 3) return 88;
    const std::vector<LuaPanelStatus> panel_list = script_host_list_panels();
    if (panel_list.size() != 1 || panel_list[0].title != "Turbo HUD" || !panel_list[0].open) return 89;
    if (!script_host_set_panel_open_by_key(panel_list[0].key, false) ||
        script_host_list_panels()[0].open) return 90;
    if (!script_host_set_panel_open_by_key(panel_list[0].key, true) ||
        !script_host_list_panels()[0].open) return 91;

    // Live Lua CLI log stream + per-mod rate limiting test.
    g_runtime_directory = runtime_dir;
    g_session_id = "0123456789abcdef0123456789abcdef";
    reset_lua_log_state();
    const std::wstring test_lua_log = lua_log_path();
    DeleteFileW(test_lua_log.c_str());

    const char* log_mod_lua = R"LUA(
        dt.log("hello\tfrom\nlua")
        dt.warn("careful")
        dt.error("boom")
        for i = 1, 40 do
            dt.log("spam " .. tostring(i))
        end
    )LUA";
    if (!script_host_load_source(L"log-mod", L"LogMod", L"LogMod/scripts/log.lua", log_mod_lua, lua_err)) return 92;
    std::string lua_log_raw;
    if (!read_file(test_lua_log, lua_log_raw) || lua_log_raw.empty()) return 93;
    std::vector<std::string> log_lines;
    size_t pos = 0;
    while (pos < lua_log_raw.size()) {
        const size_t nl = lua_log_raw.find('\n', pos);
        if (nl == std::string::npos) break;
        log_lines.push_back(lua_log_raw.substr(pos, nl - pos));
        pos = nl + 1;
    }
    // 32 burst messages + 1 rate-limit WARN = 33 lines (not 43).
    if (log_lines.size() != 33) return 94;
    const std::vector<std::string> first_fields = split_fields(log_lines[0]);
    std::string decoded_mod;
    std::string decoded_msg;
    if (first_fields.size() != 4 || first_fields[0] != g_session_id || first_fields[1] != "INFO" ||
        !decode_hex(first_fields[2], decoded_mod) || !decode_hex(first_fields[3], decoded_msg) ||
        decoded_mod != "log-mod" || decoded_msg != "hello from lua") return 95;
    const std::vector<std::string> last_fields = split_fields(log_lines.back());
    std::string decoded_last;
    if (last_fields.size() != 4 || last_fields[1] != "WARN" ||
        !decode_hex(last_fields[3], decoded_last) ||
        decoded_last.find("rate-limited") == std::string::npos) return 96;

    // dt_hook log_line routes INFO->DEBUG and WARN->WARN through the live stream without throttling.
    log_line("INFO", "hook ready check");
    log_line("WARN", "hook warn check");
    std::string hook_log_raw;
    if (!read_file(test_lua_log, hook_log_raw)) return 97;
    std::vector<std::string> all_lines;
    pos = 0;
    while (pos < hook_log_raw.size()) {
        const size_t nl = hook_log_raw.find('\n', pos);
        if (nl == std::string::npos) break;
        all_lines.push_back(hook_log_raw.substr(pos, nl - pos));
        pos = nl + 1;
    }
    if (all_lines.size() != 35) return 98;
    const std::vector<std::string> hook_info = split_fields(all_lines[33]);
    const std::vector<std::string> hook_warn = split_fields(all_lines[34]);
    std::string h_mod1, h_msg1, h_mod2, h_msg2;
    if (hook_info.size() != 4 || hook_info[1] != "DEBUG" ||
        !decode_hex(hook_info[2], h_mod1) || !decode_hex(hook_info[3], h_msg1) ||
        h_mod1 != "dt_hook" || h_msg1 != "hook ready check") return 99;
    if (hook_warn.size() != 4 || hook_warn[1] != "WARN" ||
        !decode_hex(hook_warn[2], h_mod2) || !decode_hex(hook_warn[3], h_msg2) ||
        h_mod2 != "dt_hook" || h_msg2 != "hook warn check") return 100;

    DeleteFileW(test_lua_log.c_str());
    g_runtime_directory.clear();

    // v0.8.6 tests: decode_rip_relative_rva, tick_events (dt.events.on_tick), and input_api (dt.input.*).
    {
        std::vector<uint8_t> fake_img(0x2000, 0x90);
        // CALL rel32 at 0x1000 -> target 0x1205 (disp = +0x200)
        fake_img[0x1000] = 0xE8;
        const int32_t pos_disp = 0x200;
        std::memcpy(fake_img.data() + 0x1001, &pos_disp, sizeof(pos_disp));
        uintptr_t target_rva = 0;
        if (!decode_rip_relative_rva(fake_img.data(), fake_img.size(), 0x1000, 1, 5, target_rva) ||
            target_rva != 0x1205) return 101;
        // Negative displacement out-of-bounds must fail closed.
        const int32_t bad_disp = -0x5000;
        std::memcpy(fake_img.data() + 0x1001, &bad_disp, sizeof(bad_disp));
        if (decode_rip_relative_rva(fake_img.data(), fake_img.size(), 0x1000, 1, 5, target_rva)) return 102;
    }

    script_host_shutdown();
    g_tick_hook_active.store(false, std::memory_order_release);
    g_input_api_active.store(false, std::memory_order_release);
    script_host_register_input_actions({"machines.drive", "machines.brake", "player.camera"});

    // When tick_events/input_api are inactive, dt.has reports false and dt.input.* returns safe defaults.
    const std::string gated_lua = R"LUA(
        assert(not dt.has("tick_events"))
        assert(not dt.has("input_api"))
        assert(not dt.input.is_down("machines.brake"))
        assert(not dt.input.just_pressed("machines.brake"))
        assert(dt.input.axis("machines.drive") == 0.0)
        assert(dt.input.is_captured())
    )LUA";
    if (!script_host_load_source(L"gate-mod", L"GateMod", L"GateMod/scripts/gate.lua", gated_lua, lua_err)) return 103;

    script_host_shutdown();
    g_tick_hook_active.store(true, std::memory_order_release);
    g_input_api_active.store(true, std::memory_order_release);

    const std::string tick_input_lua = R"LUA(
        assert(dt.has("tick_events") and dt.has("input_api"))
        local tick_count = 0
        local tick_brake_edges = 0
        local frame_brake_edges = 0
        local last_dt = 0
        local last_axis = 0

        dt.events.on_tick(function(step_dt, tick)
            tick_count = tick_count + 1
            last_dt = step_dt
            assert(tick == tick_count)
            -- Unknown action must never throw and must return false / 0.0.
            assert(not dt.input.is_down("does.not.exist"))
            assert(not dt.input.just_pressed("does.not.exist"))
            assert(dt.input.axis("does.not.exist") == 0.0)
            if dt.input.just_pressed("MACHINES.BRAKE") then
                tick_brake_edges = tick_brake_edges + 1
            end
            last_axis = dt.input.axis("machines.drive")
        end)

        -- Crashing on_tick callback must auto-disable after 3 consecutive errors.
        dt.events.on_tick(function()
            error("tick boom")
        end)

        dt.events.on_frame(function()
            if dt.input.just_pressed("machines.brake") then
                frame_brake_edges = frame_brake_edges + 1
            end
        end)

        -- Expose counts via dt.ui.panel text for assertion.
        dt.ui.panel("tick_check", "Tick Check", function(ui)
            ui.text(string.format("ticks=%d t_edge=%d f_edge=%d axis=%.2f cap=%s dt=%.4f",
                tick_count, tick_brake_edges, frame_brake_edges, last_axis,
                tostring(dt.input.is_captured()), last_dt))
        end)
    )LUA";
    if (!script_host_load_source(L"tick-mod", L"TickMod", L"TickMod/scripts/tick.lua", tick_input_lua, lua_err)) return 104;
    if (script_host_tick_hook_count() != 2) return 105;

    // Frame 0: transition out of captured/menu state while a key is already held.
    // Must NOT emit a fake rising edge on the menu->gameplay transition.
    script_host_update_input_state({1, 0, 0}, {0.75f, 0.0f, 0.0f}, false);
    script_host_dispatch_frame({0.008f, 1, 1920.0f, 1080.0f, false});
    // Frame 1: press brake + drive axis +0.75 (no sim tick yet — high-FPS scenario).
    script_host_update_input_state({1, 1, 0}, {0.75f, 1.0f, 0.0f}, false);
    script_host_dispatch_frame({0.008f, 2, 1920.0f, 1080.0f, false});
    // Frame 2: release brake before the sim tick runs — latched tick edge must STILL fire once!
    script_host_update_input_state({1, 0, 0}, {0.75f, 0.0f, 0.0f}, false);
    script_host_dispatch_frame({0.008f, 3, 1920.0f, 1080.0f, false});
    // Two sim ticks in one frame (low-FPS scenario): tick 1 consumes latched edge, tick 2 sees 0!
    script_host_dispatch_tick(1.0f / 60.0f, 1);
    script_host_dispatch_tick(1.0f / 60.0f, 2);
    // Two more ticks to confirm circuit breaker disabled crashing on_tick after 3 errors (not 4).
    script_host_dispatch_tick(1.0f / 60.0f, 3);
    script_host_dispatch_tick(1.0f / 60.0f, 4);

    // Render once before muting to verify live axis & edges.
    mock_ui.last_text.clear();
    script_host_render_ui_panels(mock_bridge);
    if (mock_ui.last_text != "ticks=4 t_edge=1 f_edge=1 axis=0.75 cap=false dt=0.0167") return 106;

    // Now simulate menu / ImGui capture muting: down/axis/just_pressed must all mute and cap=true.
    script_host_clear_input_state(true);
    script_host_dispatch_tick(1.0f / 60.0f, 5);
    mock_ui.last_text.clear();
    script_host_render_ui_panels(mock_bridge);
    if (mock_ui.last_text != "ticks=5 t_edge=1 f_edge=1 axis=0.00 cap=true dt=0.0167") return 107;

    // Returning from menu while holding brake must NOT emit a fake rising edge.
    script_host_update_input_state({0, 1, 0}, {0.0f, 1.0f, 0.0f}, false);
    script_host_dispatch_frame({0.008f, 4, 1920.0f, 1080.0f, false});
    script_host_dispatch_tick(1.0f / 60.0f, 6);
    mock_ui.last_text.clear();
    script_host_render_ui_panels(mock_bridge);
    if (mock_ui.last_text != "ticks=6 t_edge=1 f_edge=1 axis=0.00 cap=false dt=0.0167") return 108;

    const ScriptHostSummary tick_sum = script_host_summary();
    if (tick_sum.registered_tick_hooks != 2 || tick_sum.input_action_count != 3 ||
        tick_sum.runtime_errors != 3) return 109;

    // The full build can continue sampling mouse/camera actions while paused.
    // After pause detection, those samples must still appear muted to Lua.
    for (unsigned int frame = 5; frame <= 8; ++frame) {
        script_host_update_input_state({0, 1, 0}, {0.0f, 1.0f, 0.0f}, false);
        script_host_dispatch_frame({0.06f, frame, 1920.0f, 1080.0f, false});
    }
    mock_ui.last_text.clear();
    script_host_render_ui_panels(mock_bridge);
    if (mock_ui.last_text != "ticks=6 t_edge=1 f_edge=1 axis=0.00 cap=true dt=0.0167") return 214;

    // Cursor mode API (v0.8.6-dev3): gated by g_cursor_hook_active, reset by set_visible(false).
    script_host_shutdown();
    g_cursor_hook_active.store(false, std::memory_order_release);
    g_ui_cursor_mode.store(false, std::memory_order_release);
    script_host_set_ui_visible(true);
    const std::string cursor_gated_lua = R"LUA(
        assert(not dt.ui.is_cursor_mode())
        dt.ui.set_cursor_mode(true)
        assert(not dt.ui.is_cursor_mode())
    )LUA";
    if (!script_host_load_source(L"cursor-mod", L"CursorMod", L"CursorMod/scripts/cursor.lua", cursor_gated_lua, lua_err)) return 110;

    script_host_shutdown();
    g_cursor_hook_active.store(true, std::memory_order_release);
    g_ui_cursor_mode.store(false, std::memory_order_release);
    script_host_set_ui_visible(true);
    const std::string cursor_active_lua = R"LUA(
        assert(not dt.ui.is_cursor_mode())
        dt.ui.set_cursor_mode(true)
        assert(dt.ui.is_cursor_mode())
        dt.ui.set_visible(false)
        assert(not dt.ui.is_cursor_mode())
        dt.ui.set_visible(true)
        dt.ui.set_cursor_mode(true)
        assert(dt.ui.is_cursor_mode())
        dt.ui.set_cursor_mode(false)
        assert(not dt.ui.is_cursor_mode())
    )LUA";
    if (!script_host_load_source(L"cursor-mod2", L"CursorMod2", L"CursorMod2/scripts/cursor2.lua", cursor_active_lua, lua_err)) return 111;

    // Per-panel hotkey & auto_cursor tests (v0.8.6-dev4).
    script_host_shutdown();
    g_cursor_hook_active.store(true, std::memory_order_release);
    g_ui_cursor_mode.store(false, std::memory_order_release);
    g_in_game_ui_active.store(true, std::memory_order_release);
    script_host_set_ui_visible(true);
    const std::string hotkey_lua = R"LUA(
        dt.ui.panel("p1", "Panel One", function(ui)
            ui.text("one")
        end, { open = false, hotkey = "f9", auto_cursor = true })

        dt.ui.panel("p2", "Panel Two", function(ui)
            ui.text("two")
        end, { open = false, hotkey = "ctrl+shift+m", auto_cursor = true })

        -- Reserved hotkey must be ignored gracefully without failing panel registration.
        dt.ui.panel("p3", "Reserved Key", function(ui)
            ui.text("three")
        end, { open = true, hotkey = "Ctrl+F11" })

        -- Panel without hotkey has empty hotkey_label.
        dt.ui.panel("p4", "No Hotkey", function(ui)
            ui.text("four")
        end, { open = true })
    )LUA";
    if (!script_host_load_source(L"hk-mod", L"HkMod", L"HkMod/scripts/hk.lua", hotkey_lua, lua_err)) return 112;

    auto hk_panels = script_host_list_panels();
    if (hk_panels.size() != 4) return 113;
    if (hk_panels[0].hotkey_label != "F9" || !hk_panels[0].auto_cursor || hk_panels[0].open) return 114;
    if (hk_panels[1].hotkey_label != "Ctrl+Shift+M" || !hk_panels[1].auto_cursor) return 115;
    if (!hk_panels[2].hotkey_label.empty() || !hk_panels[3].hotkey_label.empty()) return 116;

    // Press F9 in gameplay -> opens p1 AND activates cursor mode.
    if (!script_host_trigger_hotkey_for_test(VK_F9, 0, false)) return 117;
    if (!g_ui_cursor_mode.load(std::memory_order_acquire)) return 118;
    hk_panels = script_host_list_panels();
    if (!hk_panels[0].open) return 119;

    // Press Ctrl+Shift+M -> opens p2 as well; cursor remains ON.
    if (!script_host_trigger_hotkey_for_test('M', 1u | 4u, false)) return 120;
    if (!g_ui_cursor_mode.load(std::memory_order_acquire)) return 121;

    // Close p1 by clicking X (simulated via bridge setting *open_inout = false):
    // p2 is still open with auto_cursor=true, so cursor must STAY ON.
    struct CloseOneBridgeState { std::string target_key; };
    CloseOneBridgeState close_state{"hk-mod:p1"};
    UiDrawBridge close_bridge = mock_bridge;
    close_bridge.user = &close_state;
    close_bridge.begin_panel = [](void* user, const char* id, const char*,
                                  float, float, float, bool, bool, uint8_t, bool* open_inout) -> bool {
        auto* st = static_cast<CloseOneBridgeState*>(user);
        if (open_inout && id && st->target_key == id) {
            *open_inout = false;
        }
        return true;
    };
    close_bridge.end_panel = [](void*) {};
    close_bridge.text = [](void*, const char*, uint32_t) {};
    script_host_render_ui_panels(close_bridge);
    hk_panels = script_host_list_panels();
    if (hk_panels[0].open || !hk_panels[1].open) return 122;
    if (!g_ui_cursor_mode.load(std::memory_order_acquire)) return 123;

    // Now close p2 via its hotkey Ctrl+Shift+M -> no auto_cursor panel remains -> cursor turns OFF!
    if (!script_host_trigger_hotkey_for_test('M', 1u | 4u, false)) return 124;
    if (g_ui_cursor_mode.load(std::memory_order_acquire)) return 125;

    // Hide global UI (Ctrl+F11), then press F9 -> must restore global UI, open p1, and enable cursor!
    script_host_set_ui_visible(false);
    g_ui_cursor_mode.store(false, std::memory_order_release);
    if (!script_host_trigger_hotkey_for_test(VK_F9, 0, false)) return 126;
    if (!script_host_is_ui_visible() || !g_ui_cursor_mode.load(std::memory_order_acquire)) return 127;
    hk_panels = script_host_list_panels();
    if (!hk_panels[0].open) return 128;

    // Close p1 via X when it is the only auto_cursor panel -> cursor turns OFF!
    close_state.target_key = "hk-mod:p1";
    script_host_render_ui_panels(close_bridge);
    if (g_ui_cursor_mode.load(std::memory_order_acquire)) return 129;

    // v0.8.6-dev5 tests: panel show_in filtering, lifecycle events (menu/game/pause/focus),
    // dt.time.now/sim, dt.events.after/every/off (with cross-mod isolation), and dt.input.on_hotkey.
    script_host_shutdown();
    g_tick_hook_active.store(true, std::memory_order_release);
    g_in_game_ui_active.store(true, std::memory_order_release);
    script_host_set_ui_visible(true);

    const std::string dev5_mod_a = R"LUA(
        local log_events = {}
        local after_hits = 0
        local every_real_hits = 0
        local every_sim_hits = 0
        local frame_hits = 0
        local hotkey_hits = 0

        dt.events.on("loading_enter", function() log_events[#log_events + 1] = "loading_enter" end)
        dt.events.on("loading_exit", function() log_events[#log_events + 1] = "loading_exit" end)
        dt.events.on("menu_enter", function() log_events[#log_events + 1] = "menu_enter" end)
        dt.events.on("game_enter", function() log_events[#log_events + 1] = "game_enter" end)
        dt.events.on("pause_enter", function() log_events[#log_events + 1] = "pause_enter" end)
        dt.events.on("pause_exit", function() log_events[#log_events + 1] = "pause_exit" end)
        dt.events.on("focus_lost", function() log_events[#log_events + 1] = "focus_lost" end)
        dt.events.on("focus_gained", function() log_events[#log_events + 1] = "focus_gained" end)
        dt.events.on("state_change", function(ns, ps)
            log_events[#log_events + 1] = ps .. "->" .. ns
        end)

        -- Export handle via panel text for Mod B isolation check.
        local frame_id
        frame_id = dt.events.on_frame(function(f)
            frame_hits = frame_hits + 1
            if frame_hits == 2 then
                assert(dt.events.off(frame_id))
            end
        end)
        assert(type(frame_id) == "number" and frame_id > 0)

        dt.events.after(0.10, function() after_hits = after_hits + 1 end)
        local real_timer_id = dt.events.every(0.10, function() every_real_hits = every_real_hits + 1 end)
        local sim_timer_id = dt.events.every(0.05, function() every_sim_hits = every_sim_hits + 1 end, { sim = true })
        assert(real_timer_id > 0 and sim_timer_id > 0)

        local hk_id
        hk_id = dt.input.on_hotkey("Alt+B", function()
            hotkey_hits = hotkey_hits + 1
            if hotkey_hits == 1 then
                assert(dt.input.off_hotkey(hk_id))
            end
        end, { when = "gameplay" })
        assert(type(hk_id) == "number" and hk_id > 0)
        assert(dt.input.on_hotkey("Ctrl+F11", function() end) == nil)

        -- Panels with explicit and default show_in contexts.
        dt.ui.panel("gp_only", "GP Only", function(ui)
            ui.text("gp")
        end, { open = true, hotkey = "F9" })

        dt.ui.panel("menu_only", "Menu Only", function(ui)
            ui.text("menu")
        end, { open = true, show_in = "menu" })

        dt.ui.panel("loading_only", "Loading Only", function(ui)
            ui.text("loading")
        end, { open = true, show_in = "loading" })

        dt.ui.panel("all_ctx", "All Ctx", function(ui)
            ui.text(string.format("st=%s f=%d a=%d er=%d es=%d hk=%d now=%.2f sim=%.2f ev=%s",
                dt.events.state(), frame_hits, after_hits, every_real_hits, every_sim_hits, hotkey_hits,
                dt.time.now(), dt.time.sim(), table.concat(log_events, ",")))
        end, { open = true, show_in = "all" })
    )LUA";
    if (!script_host_load_source(L"mod-a", L"ModA", L"ModA/scripts/a.lua", dev5_mod_a, lua_err)) return 130;

    // Mod B must NOT be allowed to unsubscribe Mod A's handles (handle 1 belongs to Mod A).
    const std::string dev5_mod_b = R"LUA(
        assert(not dt.events.off(1))
        assert(not dt.input.off_hotkey(1))
    )LUA";
    if (!script_host_load_source(L"mod-b", L"ModB", L"ModB/scripts/b.lua", dev5_mod_b, lua_err)) return 131;

    // Track which panels actually render in Menu vs Gameplay.
    struct VisiblePanelRecorder {
        std::vector<std::string> rendered;
        std::string all_text;
    };
    VisiblePanelRecorder vis_rec{};
    UiDrawBridge vis_bridge = mock_bridge;
    vis_bridge.user = &vis_rec;
    vis_bridge.begin_panel = [](void* user, const char* id, const char*,
                                float, float, float, bool, bool, uint8_t, bool*) -> bool {
        static_cast<VisiblePanelRecorder*>(user)->rendered.push_back(id ? id : "");
        return true;
    };
    vis_bridge.end_panel = [](void*) {};
    vis_bridge.text = [](void* user, const char* text, uint32_t) {
        if (text && std::strncmp(text, "st=", 3) == 0) {
            static_cast<VisiblePanelRecorder*>(user)->all_text = text;
        }
    };

    // 1. In Main Menu: menu_only & all_ctx render; gp_only does NOT; gameplay hotkeys do NOT fire.
    script_host_dispatch_frame({0.06f, 1, 1920.0f, 1080.0f, true, true});
    if (script_host_game_state() != "menu") return 132;
    if (script_host_trigger_hotkey_for_test(VK_F9, 0, true)) return 133;
    if (script_host_trigger_hotkey_for_test('B', 2u, true)) return 134;
    vis_rec.rendered.clear();
    script_host_render_ui_panels(vis_bridge);
    if (vis_rec.rendered.size() != 2 || vis_rec.rendered[0] != "mod-a:menu_only" || vis_rec.rendered[1] != "mod-a:all_ctx") return 135;

    // 2. Leave Main Menu (no sim tick yet -> Loading screen): gp_only & menu_only hidden; gameplay hotkeys blocked!
    script_host_dispatch_frame({0.06f, 2, 1920.0f, 1080.0f, false, true});
    if (script_host_game_state() != "loading") return 136;
    if (script_host_trigger_hotkey_for_test(VK_F9, 0, false)) return 143;
    if (script_host_trigger_hotkey_for_test('B', 2u, false)) return 144;
    vis_rec.rendered.clear();
    script_host_render_ui_panels(vis_bridge);
    if (vis_rec.rendered.size() != 2 || vis_rec.rendered[0] != "mod-a:loading_only" || vis_rec.rendered[1] != "mod-a:all_ctx") return 145;

    // 3. First sim ticks arrive -> Loading exits, Gameplay enters! (0.06s total -> sim timer fires once at 0.05s)
    script_host_dispatch_tick(0.02f, 1);
    if (script_host_game_state() != "gameplay") return 146;
    script_host_dispatch_tick(0.02f, 2);
    script_host_dispatch_tick(0.02f, 3);
    // Alt+B fires once and self-unsubscribes; second trigger must return false.
    if (!script_host_trigger_hotkey_for_test('B', 2u, false)) return 137;
    if (script_host_trigger_hotkey_for_test('B', 2u, false)) return 138;

    vis_rec.rendered.clear();
    script_host_render_ui_panels(vis_bridge);
    if (vis_rec.rendered.size() != 2 || vis_rec.rendered[0] != "mod-a:gp_only" || vis_rec.rendered[1] != "mod-a:all_ctx") return 139;

    // 4. Simulate Pause (3+ frames totaling >= 0.15s with no sim ticks) + Focus Lost/Gained.
    script_host_dispatch_frame({0.06f, 3, 1920.0f, 1080.0f, false, false});
    script_host_dispatch_frame({0.06f, 4, 1920.0f, 1080.0f, false, true});
    script_host_dispatch_frame({0.06f, 5, 1920.0f, 1080.0f, false, true});
    if (script_host_game_state() != "pause") return 140;

    // 5. Resume via sim tick -> pause_exit -> gameplay.
    script_host_dispatch_tick(0.02f, 4);
    if (script_host_game_state() != "gameplay") return 141;

    vis_rec.all_text.clear();
    script_host_render_ui_panels(vis_bridge);
    // Expected: f=2 (self-unsubscribed on frame 2), a=1 (one-shot), er=2 (0.12s + 0.24s), es=1 (0.06s, 4th tick=0.08s < 0.10s), hk=1
    const std::string expected_dev5 =
        "st=gameplay f=2 a=1 er=2 es=1 hk=1 now=0.30 sim=0.08 "
        "ev=menu_enter,none->menu,loading_enter,menu->loading,loading_exit,game_enter,loading->gameplay,"
        "focus_lost,focus_gained,pause_enter,gameplay->pause,pause_exit,pause->gameplay";
    if (vis_rec.all_text != expected_dev5) {
        std::fprintf(stderr, "dev5 mismatch:\n got: %s\n exp: %s\n",
                     vis_rec.all_text.c_str(), expected_dev5.c_str());
        return 142;
    }

    // v0.8.7-dev1 tests: dt.storage persistence + isolation, Custom Event Bus (dt.events.emit),
    // simple HUD anchoring (anchor), dt.notify() toasts + rate-limit + expiry, and Opt-in Mod Toolbar.
    script_host_shutdown();
    g_runtime_directory = runtime_dir;
    g_in_game_ui_active.store(true, std::memory_order_release);
    g_cursor_hook_active.store(true, std::memory_order_release);
    g_tick_hook_active.store(true, std::memory_order_release);
    script_host_set_ui_visible(true);

    // Before any opt-in toolbar registration, toolbar must be completely empty (hidden).
    if (script_host_toolbar_count() != 0) return 147;

    const std::string storage_write_lua = R"LUA(
        assert(dt.has("storage"))
        assert(dt.has("hud_api"))
        dt.storage.clear()
        assert(dt.storage.get("missing", 42) == 42)
        assert(dt.storage.set("flag", true))
        assert(dt.storage.set("count", 17))
        assert(dt.storage.set("ratio", 1.5))
        assert(dt.storage.set("name", "Dozer \"X\"\nLine2"))
        assert(dt.storage.set("nested", { tags = { "a", "b" }, power = 2.25 }))
        assert(dt.storage.set("temp", "gone"))
        assert(dt.storage.delete("temp"))
        assert(not dt.storage.delete("temp"))
        assert(dt.storage.save())
    )LUA";
    if (!script_host_load_source(L"store-mod", L"StoreMod", L"StoreMod/scripts/s.lua", storage_write_lua, lua_err)) return 148;

    // Reload clean Lua VM -> persisted storage must load back identically, while another mod stays isolated!
    script_host_shutdown();
    g_in_game_ui_active.store(true, std::memory_order_release);
    g_cursor_hook_active.store(true, std::memory_order_release);
    g_tick_hook_active.store(true, std::memory_order_release);
    script_host_set_ui_visible(true);

    const std::string storage_read_and_bus_a = R"LUA(
        assert(dt.storage.get("flag") == true)
        assert(dt.storage.get("count") == 17)
        assert(dt.storage.get("ratio") == 1.5)
        assert(dt.storage.get("name") == "Dozer \"X\"\nLine2")
        local n = dt.storage.get("nested")
        assert(type(n) == "table" and n.power == 2.25 and n.tags[1] == "a" and n.tags[2] == "b")
        assert(dt.storage.get("temp") == nil)

        -- Event Bus: receiver 1 mutates its payload copy; receiver 2 must still see original!
        local bus_log = {}
        local l1 = dt.events.on("turbo:changed", function(p)
            bus_log[#bus_log + 1] = "r1:" .. tostring(p.enabled) .. ":" .. tostring(p.factor)
            p.enabled = false
            p.factor = 999
        end)
        dt.events.on("turbo:changed", function(p)
            bus_log[#bus_log + 1] = "r2:" .. tostring(p.enabled) .. ":" .. tostring(p.factor)
        end)

        -- Reserved lifecycle events must not be emittable.
        local ok_reserved = pcall(function() dt.events.emit("game_enter") end)
        assert(not ok_reserved)

        -- Infinite recursion must stop cleanly at depth limit (8) without hanging or crashing.
        local loop_calls = 0
        local hit_depth_err = false
        dt.events.on("loop:ping", function()
            loop_calls = loop_calls + 1
            local ok, err = pcall(function() dt.events.emit("loop:ping") end)
            if not ok and tostring(err):find("recursion", 1, true) then
                hit_depth_err = true
            end
        end)
        dt.events.emit("loop:ping")
        assert(loop_calls == 8 and hit_depth_err)

        -- Emit from this mod -> 2 listeners delivered.
        assert(dt.events.emit("turbo:changed", { enabled = true, factor = 2.5 }) == 2)
        assert(bus_log[1] == "r1:true:2.5" and bus_log[2] == "r2:true:2.5")
        assert(dt.events.off(l1))
        assert(dt.events.emit("turbo:changed", { enabled = true, factor = 3.0 }) == 1)

        -- Toasts: burst 6 succeeds, 7th in same instant is rate-limited.
        for i = 1, 6 do
            assert(dt.notify("Toast " .. tostring(i), i == 1 and "ok" or "info", 0.5))
        end
        assert(not dt.notify("Rate limited", "warn", 0.5))

        -- Anchored HUD panel + Opt-in Mod Toolbar (panel & standalone button).
        local btn_clicks = 0
        dt.ui.panel("anchored_hud", "Anchored", function(ui)
            ui.text("clicks=" .. tostring(btn_clicks))
        end, { open = false, hud = false, anchor = "top_right", offset_x = -20, offset_y = 24,
               auto_cursor = true, toolbar = "ANCH" })

        local tb_id
        tb_id = dt.ui.toolbar_button("ping", "PING", function()
            btn_clicks = btn_clicks + 1
            if btn_clicks == 1 then
                assert(dt.ui.remove_toolbar_button(tb_id))
            end
        end)
        assert(type(tb_id) == "number" and tb_id > 0)
    )LUA";
    if (!script_host_load_source(L"store-mod", L"StoreMod", L"StoreMod/scripts/r.lua", storage_read_and_bus_a, lua_err)) {
        std::fprintf(stderr, "149 lua_err: %s\n", lua_err.c_str());
        return 149;
    }

    // Different mod must not see store-mod's keys.
    const std::string storage_other_mod = R"LUA(
        assert(dt.storage.get("flag") == nil)
    )LUA";
    if (!script_host_load_source(L"other-mod", L"OtherMod", L"OtherMod/scripts/o.lua", storage_other_mod, lua_err)) return 150;

    // Verify toast count (6) and expiry after 0.6s frame time.
    if (script_host_toast_count() != 6) return 151;
    const auto toasts_now = script_host_active_toasts();
    if (toasts_now.size() != 6 || toasts_now[0].kind != 1 || toasts_now[0].message != "Toast 1") return 152;

    // In Main Menu: toolbar must hide gameplay items; after 0.6s toasts expire.
    script_host_dispatch_frame({0.6f, 1, 1920.0f, 1080.0f, true, true});
    if (script_host_toast_count() != 0) return 153;
    if (!script_host_list_toolbar_items().empty()) return 154;

    // Enter gameplay (tick arrives) -> toolbar exposes both ANCH and PING.
    script_host_dispatch_frame({0.016f, 2, 1920.0f, 1080.0f, false, true});
    script_host_dispatch_tick(1.0f / 60.0f, 1);
    auto tb_items = script_host_list_toolbar_items();
    if (tb_items.size() != 2 || tb_items[0].label != "ANCH" || tb_items[1].label != "PING") return 155;

    // Clicking ANCH opens panel + enables auto_cursor; clicking PING runs callback and self-removes PING.
    if (!script_host_click_toolbar_item(tb_items[0].key)) return 156;
    if (!g_ui_cursor_mode.load(std::memory_order_acquire)) return 157;
    if (!script_host_click_toolbar_item(tb_items[1].key)) return 158;
    tb_items = script_host_list_toolbar_items();
    if (tb_items.size() != 1 || !tb_items[0].active) return 159;

    // Verify anchor & offset passed to begin_panel.
    struct AnchorProbe { uint8_t anchor = 0; float x = 0; float y = 0; std::string text; } anchor_probe;
    UiDrawBridge anchor_bridge = mock_bridge;
    anchor_bridge.user = &anchor_probe;
    anchor_bridge.begin_panel = [](void* u, const char*, const char*, float x, float y,
                                   float, bool, bool, uint8_t anchor, bool*) -> bool {
        auto* p = static_cast<AnchorProbe*>(u);
        p->anchor = anchor; p->x = x; p->y = y;
        return true;
    };
    anchor_bridge.end_panel = [](void*) {};
    anchor_bridge.text = [](void* u, const char* txt, uint32_t) {
        if (txt) static_cast<AnchorProbe*>(u)->text = txt;
    };
    script_host_render_ui_panels(anchor_bridge);
    if (anchor_probe.anchor != static_cast<uint8_t>(UiAnchor::TopRight) ||
        anchor_probe.x != -20.0f || anchor_probe.y != 24.0f ||
        anchor_probe.text != "clicks=1") return 160;

    // v0.8.7-dev2 regression: panel starting with open=true + auto_cursor=true must automatically
    // unlock cursor on GameEnter (Loading -> Gameplay), remain locked in Menu/Loading, and lock back on close.
    script_host_shutdown();
    g_in_game_ui_active.store(true, std::memory_order_release);
    g_cursor_hook_active.store(true, std::memory_order_release);
    g_tick_hook_active.store(true, std::memory_order_release);
    g_ui_cursor_mode.store(false, std::memory_order_release);
    script_host_set_ui_visible(true);
    const std::string auto_open_cursor_lua = R"LUA(
        dt.ui.panel("auto_open", "AutoOpen", function(ui)
            ui.text("open on load")
        end, { open = true, hud = false, show_in = "gameplay", auto_cursor = true })
    )LUA";
    if (!script_host_load_source(L"auto-mod", L"AutoMod", L"AutoMod/scripts/a.lua", auto_open_cursor_lua, lua_err)) return 161;
    // Menu and Loading must keep cursor locked (false).
    script_host_dispatch_frame({0.016f, 1, 1920.0f, 1080.0f, true, true});
    if (g_ui_cursor_mode.load(std::memory_order_acquire)) return 162;
    script_host_dispatch_frame({0.016f, 2, 1920.0f, 1080.0f, false, true});
    if (g_ui_cursor_mode.load(std::memory_order_acquire)) return 163;
    // First gameplay tick transitions Loading -> Gameplay (GameEnter) -> cursor must unlock immediately!
    script_host_dispatch_tick(1.0f / 60.0f, 1);
    if (!g_ui_cursor_mode.load(std::memory_order_acquire)) return 164;
    // Closing the panel locks cursor back to game.
    if (!script_host_set_panel_open_by_key("auto-mod:auto_open", false)) return 165;
    if (g_ui_cursor_mode.load(std::memory_order_acquire)) return 166;

    script_host_shutdown();
    const WorldTimeSnapshot world_time{true, 120, 2.0, 1.0f / 60.0f};
    const WorldWeatherSnapshot weather{true, 14.5f, 4.0f, 0.0f};
    CameraSnapshot camera{};
    camera.valid = true;
    camera.mode_code = 1;
    camera.eye_x = 6.0;
    const MapBoundsSnapshot bounds{true, -4.0f, -2.0f, 0.0f, 2.0f, 4.0f, 4.0f, 2.0f};
    const float height_grid[]{8.0f, 9.0f, 10.0f, 11.0f};
    world_hud_set_test_state(&world_time, &weather, &camera, &bounds, true, true,
                            height_grid, 2, 2, -2, -1, 2.0f, -3.0f);
    g_world_api_active.store(true);
    g_camera_api_active.store(true);
    g_map_api_active.store(true);
    g_native_hud_api_active.store(true);
    world_hud_note_native_window(0x011FC7CB, true);  // Balance.
    world_hud_note_native_window(0x011FC7CB, true);  // Duplicate draw.
    world_hud_note_native_window(0x0127ED50, true);  // Station board.
    world_hud_note_native_window(0x0079B33D, true);  // Tool belt, without Begin.
    world_hud_note_native_window(0x0076DAB1, true);  // Diagnostics without a dump button.
    world_hud_note_native_window(0x011F3B46, false); // Collapsed pause menu.
    world_hud_note_native_window(0x00001000, true);  // Unrecognized Begin caller.
    if (!world_hud_list_drawn_windows().empty()) return 232;
    world_hud_on_frame_begin(false, 1280, 720);
    const std::string world_hud_lua = R"LUA(
        assert(dt.has("world_api") and dt.has("camera_api") and dt.has("map_api") and dt.has("native_hud_api"))
        assert(dt.world.time().tick == 120 and dt.world.time().seconds == 2)
        assert(dt.world.weather().raining and not dt.world.weather().snowing)
        assert(dt.world.height_at(-3, -1) == 8 and dt.world.height_at(-1, 1) == 11)
        assert(dt.world.height_at(-4.01, -1) == -3 and dt.world.height_at(1e30, 0) == -3)
        assert(dt.camera.get().pos.x == 6 and dt.camera.get().mode == "cab")
        assert(dt.map.is_open() and dt.map.minimap_visible() and dt.map.bounds().min_x == -4)
        assert(dt.map.set_marker("same-id", { x = -2, z = 0, label = "First" }))
        assert(dt.map.set_marker("same-id", { x = -1, z = 1, label = "Updated" }))
        assert(not pcall(dt.map.set_marker, "bad", { x = 1e100, z = 0 }))
        assert(#dt.hud.list() == 6)
        local drawn = dt.hud.windows()
        assert(#drawn == 3 and drawn[1] == "balance" and drawn[2] == "tool_belt" and drawn[3] == "station_board")
        assert(dt.hud.set_pos("vehicle_hud", { anchor = "top_right", x = -16, y = 20 }))
        assert(not pcall(dt.hud.set_pos, "vehicle_hud", { anchor = "invalid" }))
        assert(dt.hud.set_visible("mission_note", false) and not dt.hud.is_visible("mission_note"))
        local extension
        extension = dt.hud.extend("vehicle_hud", function(ui)
            ui.text("extension")
            assert(dt.events.off(extension))
        end)
        assert(dt.hud.replace("vehicle_hud", function(ui) ui.text("replacement") end))
        assert(not pcall(dt.hud.replace, "vehicle_hud", false))
        assert(dt.hud.replace("stick_card", function() error("broken HUD callback") end))
    )LUA";
    if (!script_host_load_source(L"world-test", L"WorldTest", L"WorldTest/scripts/a.lua", world_hud_lua, lua_err)) return 167;
    const std::string second_marker_lua = R"LUA(
        assert(not dt.map.remove_marker("same-id"))
        assert(dt.map.set_marker("same-id", { x = 0, z = 0 }))
        assert(dt.map.clear_markers() == 1)
        assert(dt.hud.set_visible("mission_note", false))
        assert(dt.hud.set_visible("mission_note", true))
        assert(not dt.hud.is_visible("mission_note"))
        assert(not dt.has("vehicle_model_paint"))
        assert(not dt.has("vehicle_model_paint_profile"))
        assert(#dt.paint.model_parts() == 0)
        assert(not pcall(dt.paint.set_model_part, "truck", "hood", 0.1, 0.2, 0.3, "yes"))
        local ok, why = dt.paint.set_model_part("truck", "hood", 0.1, 0.2, 0.3)
        assert(not ok and why == "unsupported_build")
        ok, why = dt.paint.set_model_part("truck", "hood", -1e-100, 0.2, 0.3)
        assert(not ok and why == "invalid_color")
    )LUA";
    if (!script_host_load_source(L"other-test", L"OtherTest", L"OtherTest/scripts/a.lua", second_marker_lua, lua_err)) return 168;
    auto markers = script_host_list_map_markers();
    if (markers.size() != 1 || markers.front().label != "Updated" || markers.front().x != -1) return 169;
    const int vehicle_slot = world_hud_slot_index("vehicle_hud");
    const int mission_slot = world_hud_slot_index("mission_note");
    const int stick_slot = world_hud_slot_index("stick_card");
    if (script_host_hud_is_visible(mission_slot)) return 170;
    anchor_probe.text.clear();
    script_host_render_hud_extensions(vehicle_slot, anchor_bridge);
    if (anchor_probe.text != "extension" || script_host_hud_has_extend(vehicle_slot)) return 171;
    if (!script_host_render_hud_replacement(vehicle_slot, anchor_bridge, 0, 0, 0, 240) ||
        anchor_probe.text != "replacement" || anchor_probe.anchor != static_cast<uint8_t>(UiAnchor::TopRight) ||
        anchor_probe.x != -16 || anchor_probe.y != 20) return 172;
    for (int i = 0; i < 3; ++i) {
        if (script_host_render_hud_replacement(stick_slot, anchor_bridge, 0, 0, 0, 240)) return 173;
    }
    if (script_host_hud_has_replace(stick_slot)) return 174;
    // Regression: offset_x / offset_y aliases in dt.hud.set_pos, collapsed begin_panel not falling back,
    // and dt.hud.is_visible reflecting global Ctrl+F11 visibility toggle.
    const std::string hud_regress_lua = R"LUA(
        assert(dt.hud.set_pos("vehicle_hud", { anchor = "bottom_right", offset_x = -24, offset_y = -12 }))
        assert(not dt.hud.is_visible("mission_note"))
    )LUA";
    if (!script_host_load_source(L"world-test", L"WorldTest", L"WorldTest/scripts/b.lua", hud_regress_lua, lua_err)) return 177;
    if (!script_host_render_hud_replacement(vehicle_slot, anchor_bridge, 0, 0, 0, 240) ||
        anchor_probe.anchor != static_cast<uint8_t>(UiAnchor::BottomRight) ||
        anchor_probe.x != -24 || anchor_probe.y != -12) return 178;
    UiDrawBridge collapsed_bridge = anchor_bridge;
    collapsed_bridge.begin_panel = [](void*, const char*, const char*, float, float, float, bool, bool, uint8_t, bool*) -> bool {
        return false;
    };
    if (!script_host_render_hud_replacement(vehicle_slot, collapsed_bridge, 0, 0, 0, 240)) return 179;
    script_host_set_ui_visible(false);
    if (!script_host_hud_is_visible(mission_slot) || script_host_map_marker_count() != 0) return 175;
    const std::string hud_ctrl_f11_lua = R"LUA(
        assert(dt.hud.is_visible("mission_note"))
    )LUA";
    if (!script_host_load_source(L"world-test", L"WorldTest", L"WorldTest/scripts/c.lua", hud_ctrl_f11_lua, lua_err)) return 180;
    script_host_shutdown();
    if (script_host_map_marker_count() != 0 || !script_host_hud_is_visible(mission_slot) ||
        script_host_hud_has_replace(vehicle_slot)) return 176;
    world_hud_reset_test_state();
    g_world_api_active.store(false);
    g_camera_api_active.store(false);
    g_map_api_active.store(false);
    g_native_hud_api_active.store(false);

    // v0.8.8-dev2 regression: >4.5 MiB TOML zero-copy patching (dt.on_toml + ctx.toml)
    // without raising the 8 MiB Lua VM cap, plus actionable OOM diagnostics & VM recovery.
    script_host_shutdown();
    {
        std::string large_toml = "name = \"Flower Hill\"\n# preserve this comment\n[build]\ncost = 100\n\n[[ops]]\n";
        const std::string filler_line = "data = \"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"\n";
        large_toml.reserve(4700000);
        while (large_toml.size() < 4600000) {
            large_toml += filler_line;
        }
        large_toml += "# tail sentinel marker\n";

        const std::string on_toml_lua = R"LUA(
            assert(dt.has("toml_doc"))
            local leaked_doc = nil
            dt.on_toml("sites/demo2/demo2.toml", function(doc, path)
                assert(path == "sites/demo2/demo2.toml")
                assert(doc:get("name") == "Flower Hill")
                assert(doc:get("minimap") == nil)
                assert(doc:size() > 4500000)
                doc:set("minimap", true):mul("build.cost", 1.5)
                assert(doc:get("minimap") == true)
                assert(doc:get("build.cost") == 150)
                leaked_doc = doc
            end)
            dt.events.on("check_leaked_doc", function()
                assert(leaked_doc ~= nil)
                local ok = pcall(function() return leaked_doc:get("name") end)
                assert(not ok, "expired TomlDoc handle must fail closed outside callback")
            end)
        )LUA";
        if (!script_host_load_source(L"large-toml", L"LargeToml", L"LargeToml/scripts/init.lua", on_toml_lua, lua_err)) return 181;

        std::vector<char> large_bytes(large_toml.begin(), large_toml.end());
        const ScriptTransformResult res_native = apply_resource_scripts(L"sites/demo2/demo2.toml", large_bytes);
        if (!res_native.modified || res_native.hooks_modified != 1 || !res_native.error.empty()) return 182;
        const std::string patched_str(large_bytes.begin(), large_bytes.end());
        const size_t minimap_pos = patched_str.find("minimap = true");
        const size_t build_pos = patched_str.find("[build]");
        if (minimap_pos == std::string::npos || build_pos == std::string::npos || minimap_pos > build_pos) return 183;
        if (patched_str.find("# preserve this comment") == std::string::npos) return 184;
        if (patched_str.find("cost = 150") == std::string::npos) return 185;
        if (patched_str.find("# tail sentinel marker") == std::string::npos) return 186;
        if (patched_str.size() <= 4600000) return 187;

        // Verify expired TomlDoc userdata fails closed outside the callback.
        const std::string emit_check_lua = R"LUA(assert(dt.events.emit("check_leaked_doc") == 1))LUA";
        if (!script_host_load_source(L"large-toml-check", L"LargeTomlCheck", L"LargeTomlCheck/scripts/init.lua", emit_check_lua, lua_err)) return 188;

        // Verify dt.on_resource + ctx.toml works on >4.5 MiB without copying ctx.text into Lua heap.
        script_host_shutdown();
        const std::string ctx_toml_lua = R"LUA(
            dt.on_resource("sites/demo2/demo2.toml", function(ctx)
                assert(ctx.size > 4500000)
                ctx.toml:set("minimap", true)
            end)
        )LUA";
        if (!script_host_load_source(L"ctx-toml", L"CtxToml", L"CtxToml/scripts/init.lua", ctx_toml_lua, lua_err)) return 189;
        std::vector<char> ctx_bytes(large_toml.begin(), large_toml.end());
        const ScriptTransformResult res_ctx = apply_resource_scripts(L"sites/demo2/demo2.toml", ctx_bytes);
        if (!res_ctx.modified || !res_ctx.error.empty()) return 190;
        const std::string ctx_patched(ctx_bytes.begin(), ctx_bytes.end());
        if (ctx_patched.find("minimap = true") == std::string::npos ||
            ctx_patched.find("# tail sentinel marker") == std::string::npos) return 191;

        // Verify legacy ctx.text + dt.toml.set on >4.5 MiB fails cleanly under the 8 MiB cap
        // with actionable diagnostics and leaves the Lua VM healthy for subsequent hooks.
        script_host_shutdown();
        const std::string oom_lua = R"LUA(
            dt.on_resource("sites/demo2/demo2.toml", function(ctx)
                return dt.toml.set(ctx.text, "minimap", true)
            end)
            dt.on_resource("small.toml", function(ctx)
                return dt.toml.set(ctx.text, "ok", true)
            end)
        )LUA";
        if (!script_host_load_source(L"oom-mod", L"OomMod", L"OomMod/scripts/init.lua", oom_lua, lua_err)) return 192;
        std::vector<char> oom_bytes(large_toml.begin(), large_toml.end());
        const ScriptTransformResult res_oom = apply_resource_scripts(L"sites/demo2/demo2.toml", oom_bytes);
        if (res_oom.modified || res_oom.error.empty()) return 193;
        if (res_oom.error.find("not enough memory") == std::string::npos ||
            res_oom.error.find("8 MiB") == std::string::npos ||
            res_oom.error.find("dt.on_toml") == std::string::npos) return 194;
        // Ensure original bytes remained untouched on OOM.
        if (oom_bytes.size() != large_toml.size()) return 195;
        // Subsequent small resource patch must still succeed after GC recovery.
        const std::string small_src = "ok = false\n";
        std::vector<char> small_bytes(small_src.begin(), small_src.end());
        const ScriptTransformResult res_small = apply_resource_scripts(L"small.toml", small_bytes);
        if (!res_small.modified || !res_small.error.empty() ||
            std::string(small_bytes.begin(), small_bytes.end()).find("ok = true") == std::string::npos) return 196;
    }

    // v0.8.8-dev2 regression: dt.map.current() and map_loaded / map_unloading / map_unloaded lifecycle.
    script_host_shutdown();
    world_hud_reset_test_state();
    {
        const std::string map_lifecycle_lua = R"LUA(
            assert(dt.map.current() == nil)
            assert(not pcall(dt.events.emit, "map_loaded"))
            assert(not pcall(dt.events.emit, "map_unloading"))
            assert(not pcall(dt.events.emit, "map_unloaded"))

            local log = {}
            dt.events.on("map_loaded", function(m)
                log[#log + 1] = "loaded:" .. m.id .. ":" .. m.name .. ":" .. tostring(m.loaded) .. ":" .. tostring(m.resource)
                local cur = dt.map.current()
                assert(cur ~= nil and cur.id == m.id and cur.name == m.name and cur.loaded == true)
                assert(cur.bounds ~= nil and cur.bounds.min_x == -4)
            end)
            dt.events.on("map_unloading", function(m)
                log[#log + 1] = "unloading:" .. m.id .. ":" .. tostring(m.loaded)
            end)
            dt.events.on("map_unloaded", function(m)
                log[#log + 1] = "unloaded:" .. m.id .. ":" .. tostring(m.loaded)
            end)
            dt.events.on("verify_map_log", function(expected)
                assert(#log == #expected, "log length mismatch: " .. tostring(#log) .. " vs " .. tostring(#expected))
                for i = 1, #expected do
                    assert(log[i] == expected[i], "mismatch at " .. i .. ": " .. tostring(log[i]) .. " vs " .. tostring(expected[i]))
                end
            end)
            dt.events.on("verify_map_nil", function()
                assert(dt.map.current() == nil, "expected dt.map.current() == nil outside active world")
            end)
        )LUA";
        if (!script_host_load_source(L"map-life", L"MapLife", L"MapLife/scripts/init.lua", map_lifecycle_lua, lua_err)) return 197;

        MapCurrentSnapshot map_a{};
        map_a.valid = true;
        map_a.loaded = true;
        map_a.id = "demo2";
        map_a.name = "Flower Hill";
        map_a.resource = "sites/demo2/demo2.toml";
        map_a.bounds = MapBoundsSnapshot{true, -4.0f, -2.0f, 4.0f, 6.0f, 8.0f, 8.0f, 1.0f};
        world_hud_set_test_map(&map_a, true);

        MapCurrentSnapshot map_b{};
        map_b.valid = true;
        map_b.loaded = true;
        map_b.id = "crossroads";
        map_b.name = "Crossroads";
        map_b.resource = "sites/crossroads/crossroads.toml";
        map_b.bounds = MapBoundsSnapshot{true, -4.0f, -2.0f, 10.0f, 10.0f, 14.0f, 12.0f, 1.0f};
        world_hud_set_test_map(&map_b, true);

        // Return to menu -> unloads Crossroads, dt.map.current() becomes nil.
        world_hud_set_test_map(nullptr, true);

        const std::string verify_lua = R"LUA(
            assert(dt.events.emit("verify_map_nil") == 1)
            assert(dt.events.emit("verify_map_log", {
                "loaded:demo2:Flower Hill:true:sites/demo2/demo2.toml",
                "unloading:demo2:false",
                "unloaded:demo2:false",
                "loaded:crossroads:Crossroads:true:sites/crossroads/crossroads.toml",
                "unloading:crossroads:false",
                "unloaded:crossroads:false",
            }) == 1)
        )LUA";
        if (!script_host_load_source(L"map-life-verify", L"MapLifeVerify", L"MapLifeVerify/scripts/init.lua", verify_lua, lua_err)) return 198;
    }
    world_hud_reset_test_state();

    // v0.8.9-dev1 regression: dt.vehicle.* snapshots and reversible allowlisted dt.game.features.
    script_host_shutdown();
    {
        VehicleSnapshot v1{};
        v1.id = 1; v1.slot = 1; v1.name = "dozer"; v1.active = true;
        v1.pos_x = 12.5; v1.pos_y = 3.0; v1.pos_z = -8.0;
        v1.dir_x = 0.0f; v1.dir_y = 0.0f; v1.dir_z = 1.0f; v1.yaw = 0.0f;
        v1.vel_x = 3.0f; v1.vel_y = 0.0f; v1.vel_z = 4.0f;
        v1.speed = 5.0f; v1.speed_kmh = 18.0f;
        v1.rpm = 0.0f; v1.rpm_max = 2200.0f;
        v1.has_drive_info = true; v1.has_top_speed = true; v1.stock_top_speed = 9.5f; v1.top_speed = 11.5f; v1.range = 2; v1.range_count = 3;
        v1.has_physics = true; v1.has_gear_ratios = true;
        v1.stock_engine_torque = 650.0f; v1.engine_torque = 780.0f;
        v1.stock_engine_max_rpm = 2000.0f; v1.engine_max_rpm = 2200.0f;
        v1.idle_rpm = 700.0f; v1.gear_ratio_scale = 1.125f; v1.drive_force = 100.0f;

        VehicleSnapshot v2{};
        v2.id = 2; v2.slot = 2; v2.name = "truck"; v2.active = false;
        v2.pos_x = -20.0; v2.pos_y = 2.0; v2.pos_z = 15.0;
        v2.dir_x = 1.0f; v2.dir_y = 0.0f; v2.dir_z = 0.0f; v2.yaw = 1.5707963f;

        world_hud_set_test_vehicles({v1, v2});
        world_hud_set_test_feature_defaults(true, false, true, true, false);
        g_vehicle_api_active.store(true);
        g_game_features_active.store(true);
        if (!world_hud_set_game_feature_override(L"other-mod", "open_edge_water", false)) return 199;

        const std::string v089_lua = R"LUA(
            assert(dt.has("vehicle_api") and dt.has("game_features"))
            assert(dt.vehicle.count() == 2)
            local list = dt.vehicle.list()
            assert(#list == 2 and list[1].id == 1 and list[1].name == "dozer" and list[1].active == true)
            assert(list[2].id == 2 and list[2].name == "truck" and list[2].active == false)
            local act = dt.vehicle.active()
            assert(act ~= nil and act.id == 1 and act.speed == 5 and act.speed_kmh == 18)
            assert(act.rpm == 0 and act.rpm_max == 2200)
            assert(act.physics.stock_engine_torque == 650 and act.physics.engine_torque == 780)
            assert(act.physics.stock_engine_max_rpm == 2000 and act.physics.engine_max_rpm == 2200)
            assert(act.physics.idle_rpm == 700 and act.physics.gear_ratio_scale == 1.125)
            assert(act.physics.drive_force == 100)
            assert(act.traction == nil)
            assert(act.top_speed == 11.5 and act.stock_top_speed == 9.5 and act.range == 2 and act.range_count == 3)
            local got = dt.vehicle.get(2)
            assert(got ~= nil and got.name == "truck" and got.pos.x == -20)
            assert(got.rpm == nil and got.rpm_max == nil and got.physics == nil and got.stock_top_speed == nil)
            assert(dt.vehicle.get(999) == nil)
            assert(not dt.has("vehicle_lifecycle") and not dt.has("entity_api"))
            assert(dt.entity.count() == 0 and #dt.entity.list() == 0 and dt.entity.get(act.id) == nil)
            local request, rejected = dt.vehicle.spawn("dirtbike")
            assert(request == nil and rejected == "unsupported_build")
            request, rejected = dt.vehicle.remove(act.id)
            assert(request == nil and rejected == "unsupported_build")
            assert(dt.vehicle.result(42) == nil)
            assert(not pcall(dt.vehicle.remove, 0))
            assert(not dt.has("player_teleport"))
            assert(not dt.has("vehicle_teleport"))
            assert(not dt.has("player_fly"))
            local moved, move_reason = dt.player.teleport({x = 10, z = 20})
            assert(moved == false and move_reason == "unsupported_build")
            moved, move_reason = dt.player.teleport(10, 20, {with_vehicle = true})
            assert(moved == false and move_reason == "unsupported_build")
            moved, move_reason = dt.vehicle.teleport(act.id, {x = 10, z = 20})
            assert(moved == false and move_reason == "unsupported_build")
            moved, move_reason = dt.vehicle.teleport(0, 10, 20)
            assert(moved == false and move_reason == "vehicle_not_found")
            assert(dt.player.fly() == nil)
            local fly_ok, fly_reason = dt.player.set_fly(true, {noclip = true, speed = 25})
            assert(fly_ok == false and fly_reason == "unsupported_build")
            fly_ok, fly_reason = dt.player.set_fly("bad")
            assert(fly_ok == false and fly_reason == "invalid_enabled")
            assert(dt.economy.stats() == nil)
            for _, point in ipairs({{}, {x = 1, z = math.huge}, {x = 1e100, z = -1}}) do
                moved, move_reason = dt.player.teleport(point)
                assert(moved == false and move_reason == "invalid_position")
            end
            assert(not dt.has("vehicle_tuning"))
            local accepted, reason = dt.vehicle.set(act.id, "range", 1)
            assert(not accepted and reason == "unsupported_build")
            assert(not pcall(dt.vehicle.set, act.id, "range", 0))
            assert(not pcall(dt.vehicle.set, act.id, "range\0x", 1))
            assert(not pcall(dt.vehicle.set, act.id, "unknown_property", 100))
            assert(not dt.has("vehicle_top_speed"))
            accepted, reason = dt.vehicle.set(act.id, "top_speed", 12.0)
            assert(not accepted and reason == "unsupported_build")
            accepted, reason = dt.vehicle.set(act.id, "top_speed", nil)
            assert(not accepted and reason == "unsupported_build")
            assert(not pcall(dt.vehicle.set, act.id, "top_speed", 0))
            assert(not pcall(dt.vehicle.set, act.id, "top_speed", math.huge))
            assert(not dt.has("vehicle_physics"))
            accepted, reason = dt.vehicle.set(act.id, "engine_torque", 780)
            assert(not accepted and reason == "unsupported_build")
            assert(not pcall(dt.vehicle.set, act.id, "engine_max_rpm", math.huge))
            assert(not pcall(dt.vehicle.set, act.id, "gear_ratio_scale", 0))

            local feats = dt.game.features()
            assert(#feats == 5)
            local wc = dt.game.feature("weather_cycle")
            assert(wc ~= nil and wc.enabled == true and wc.default_enabled == true and wc.overridden == false and wc.reversible == true)
            assert(dt.game.feature("unknown_feature") == nil)
            assert(not pcall(dt.game.set_feature_enabled, "arbitrary_editor_cmd", true))
            assert(not pcall(dt.game.set_feature_enabled, "weather_cycle", false, "save"))

            assert(dt.game.set_feature_enabled("weather_cycle", false, "session"))
            wc = dt.game.feature("weather_cycle")
            assert(wc.enabled == false and wc.default_enabled == true and wc.overridden == true)

            assert(dt.game.set_feature_enabled("weather_cycle", nil))
            wc = dt.game.feature("weather_cycle")
            assert(wc.enabled == true and wc.overridden == false)

            assert(dt.game.set_feature_enabled("weather_cycle", false))
            assert(dt.game.set_feature_enabled("weather_precipitation", true))
            assert(dt.game.clear_feature())
            assert(not dt.game.clear_feature())
            assert(dt.game.feature("weather_cycle").enabled)
            assert(not dt.game.feature("weather_precipitation").enabled)
            assert(not dt.game.feature("open_edge_water").enabled and dt.game.feature("open_edge_water").overridden)

            -- Leave drive_right overridden to verify script_host_shutdown restores prior state.
            assert(dt.game.set_feature_enabled("drive_right", false))
            assert(dt.game.feature("drive_right").enabled == false)
        )LUA";
        if (!script_host_load_source(L"veh-feat-test", L"VehFeatTest", L"VehFeatTest/scripts/init.lua", v089_lua, lua_err)) return 199;

        v1.has_physics = false;
        v1.has_traction = true;
        v1.stock_rimpull = 100000; v1.rimpull = 110000;
        v1.stock_engine_power = 150000; v1.engine_power = 165000;
        world_hud_set_test_vehicles({v1, v2});
        const std::string traction_lua = R"LUA(
            local vehicle = assert(dt.vehicle.active())
            assert(vehicle.physics == nil and dt.vehicle.get(2).traction == nil)
            local drive = assert(vehicle.traction)
            assert(drive.stock_rimpull == 100000 and drive.rimpull == 110000)
            assert(drive.stock_engine_power == 150000 and drive.engine_power == 165000)
            assert(drive.drive_force == 100)
            assert(not dt.has("vehicle_traction"))
            local accepted, reason = dt.vehicle.set(vehicle.id, "rimpull", 110000)
            assert(not accepted and reason == "unsupported_build")
            accepted, reason = dt.vehicle.set(vehicle.id, "engine_power", nil)
            assert(not accepted and reason == "unsupported_build")
            assert(not pcall(dt.vehicle.set, vehicle.id, "engine_power", math.huge))
        )LUA";
        if (!script_host_load_source(L"veh-traction-test", L"VehTractionTest",
                                     L"VehTractionTest/scripts/init.lua", traction_lua, lua_err)) return 199;

        // Shutdown must automatically restore all overridden feature flags.
        script_host_shutdown();
        GameFeatureSnapshot restored{};
        if (!world_hud_get_game_feature("drive_right", restored) ||
            !restored.enabled || restored.overridden) return 200;
    }
    world_hud_reset_test_state();
    g_vehicle_api_active.store(false);
    g_game_features_active.store(false);

    // v0.8.10-dev1 local economy through the Lua host and a synthetic Sim buffer.
    {
        std::vector<uint8_t> sim(0x157EB);
        constexpr size_t credits_offset = 0x111E8;
        double balance = 20.25;
        std::memcpy(sim.data() + credits_offset, &balance, sizeof(balance));
        VehicleSnapshot walker{};
        walker.id = 42;
        walker.name = "walker";
        walker.pos_x = 12.5;
        g_world_api_active.store(true);
        g_vehicle_api_active.store(true);
        world_hud_set_test_vehicles({walker});
        world_hud_set_test_local_context(sim.data());
        const auto initial_errors = script_host_summary().runtime_errors;
        const std::string source = R"LUA(
            assert(dt.has("economy_api") and dt.has("player_api"))
            assert(dt.has("game_session"))
            local session = assert(dt.game.session())
            assert(session.mode == "local" and session.local_mutations and session.role == nil)
            assert(not dt.has("vehicle_spawn_catalog") and #dt.vehicle.spawn_options() == 0)
            assert(dt.economy.balance() == 20.25)
            local player = assert(dt.player.current())
            assert(player.mode == "on_foot" and player.pos.x == 12.5 and player.id == 42)
            local balance, reason = dt.economy.add(4)
            assert(balance == nil and reason == "tick_required")
            dt.events.on_tick(function(_, tick)
                if tick == 1 then
                    assert(dt.economy.add(2.5) == 22.75)
                    assert(dt.economy.spend(2.75) == 20)
                    local updated, why = dt.economy.spend(25)
                    assert(updated == nil and why == "insufficient_funds")
                    updated, why = dt.economy.add(math.huge)
                    assert(updated == nil and why == "invalid_amount")
                    updated, why = dt.economy.set_balance(1000000001)
                    assert(updated == nil and why == "balance_out_of_range")
                    assert(dt.economy.balance() == 20 and dt.economy.set_balance(0) == 0)
                    assert(dt.economy.add(36.75) == 36.75)
                else
                    assert(dt.economy.balance() == nil and dt.player.current() == nil)
                    local state = assert(dt.game.session())
                    local modes = {"local", "multiplayer", "replay", "editor",
                                   "multiplayer", "multiplayer", "multiplayer", "multiplayer"}
                    local roles = {[2] = "client", [5] = "host"}
                    assert(state.mode == modes[tick] and not state.local_mutations)
                    assert(state.role == roles[tick])
                    local updated, why = dt.economy.add(100)
                    assert(updated == nil and why == "local_gameplay_required")
                end
            end)
        )LUA";
        if (!script_host_load_source(L"economy-test", L"EconomyTest", L"EconomyTest/scripts/init.lua",
                                     source, lua_err)) return 230;
        script_host_dispatch_tick(1.0f / 60.0f, 1);
        sim[0x157E8] = 1;
        world_hud_set_test_local_context(sim.data());
        script_host_dispatch_tick(1.0f / 60.0f, 2);
        sim[0x157EA] = 1;
        world_hud_set_test_local_context(sim.data());
        script_host_dispatch_tick(1.0f / 60.0f, 3);
        sim[0x157E8] = 0;
        sim[0x157EA] = 0;
        sim[0x10490] = 1;
        world_hud_set_test_local_context(sim.data());
        script_host_dispatch_tick(1.0f / 60.0f, 4);
        sim[0x10490] = 0;
        sim[0x157E8] = 1;
        sim[0x15069] = 1;
        world_hud_set_test_local_context(sim.data());
        script_host_dispatch_tick(1.0f / 60.0f, 5);
        sim[0x15790] = 1;
        world_hud_set_test_local_context(sim.data());
        script_host_dispatch_tick(1.0f / 60.0f, 6);
        sim[0x15790] = 0;
        sim[0x15069] = 2;
        world_hud_set_test_local_context(sim.data());
        script_host_dispatch_tick(1.0f / 60.0f, 7);
        sim[0x15069] = 1;
        sim[0x157E8] = 2;
        world_hud_set_test_local_context(sim.data());
        script_host_dispatch_tick(1.0f / 60.0f, 8);
        std::memcpy(&balance, sim.data() + credits_offset, sizeof(balance));
        if (balance != 36.75 || script_host_summary().runtime_errors != initial_errors) return 231;
        script_host_shutdown();
        world_hud_reset_test_state();
        g_world_api_active.store(false);
        g_vehicle_api_active.store(false);
    }

    // v0.8.9-dev2 regression: reversible live weather & Look* sky/environment control.
    script_host_shutdown();
    {
        WorldWeatherSnapshot base_wx{};
        base_wx.valid = true;
        base_wx.temp_c = 14.0f;
        base_wx.rain_mm_h = 0.0f;
        base_wx.snow_m_h = 0.0f;
        base_wx.cycle = true;
        base_wx.precipitation = false;
        world_hud_set_test_state(nullptr, &base_wx, nullptr, nullptr, false, false,
                                 nullptr, 0, 0, 0, 0, 1.0f, 0.0f);

        WorldEnvSnapshot base_env{};
        base_env.valid = true;
        base_env.sun_hour = 10.5f;
        base_env.sun_azimuth_deg = 120.0f;
        base_env.sun_latitude_deg = 45.0f;
        base_env.day_minutes = 30.0f;
        base_env.cloud_coverage = 0.25f;
        base_env.cloud_height = 600.0f;
        base_env.cloud_shadow = 0.4f;
        base_env.night_stars = 0.2f;
        base_env.night_cycle_minutes = 15.0f;
        world_hud_set_test_env(&base_env);

        g_weather_control_active.store(true);
        g_env_control_active.store(true);

        const std::string v089_dev2_lua = R"LUA(
            assert(dt.has("weather_control") and dt.has("env_control"))
            local w = dt.world.weather()
            assert(w ~= nil and w.temp_c == 14 and w.cycle == true and w.overridden == false)

            -- Invalid calls rejected cleanly
            assert(not pcall(dt.world.set_weather, {}))
            assert(not pcall(dt.world.set_weather, { temp_c = "hot" }))
            assert(not pcall(dt.world.set_env, {}))
            assert(not pcall(dt.world.set_env, { sun_hour = 0/0 }))

            -- Set weather with clamping & auto-pause cycle + precipitation flag
            assert(dt.world.set_weather({ temp_c = -120, rain_mm_h = 0, snow_m_h = 2.5 }))
            w = dt.world.weather()
            assert(w.temp_c == -50 and w.snow_m_h == 2.5 and w.snowing == true)
            assert(w.cycle == false and w.precipitation == true and w.overridden == true)

            assert(dt.world.set_weather({ rain_mm_h = 6, snow_m_h = 0 }))
            w = dt.world.weather()
            assert(w.temp_c == 14 and w.rain_mm_h == 6 and w.overridden)

            assert(dt.world.clear_weather() == true)
            w = dt.world.weather()
            assert(w.temp_c == 14 and w.snow_m_h == 0 and w.cycle == true and w.overridden == false)

            -- Set environment with clamping
            local e = dt.world.env()
            assert(e ~= nil and e.sun_hour == 10.5 and e.overridden == false)
            assert(dt.world.set_env({ sun_hour = 21.5, day_minutes = 0, cloud_coverage = 1.5, night_stars = 0.9 }))
            e = dt.world.env()
            assert(e.sun_hour == 21.5 and e.day_minutes == 0 and e.cloud_coverage == 1.0 and e.night_stars == 0.5 and e.overridden == true)

            -- Leave weather & env overridden to verify automatic rollback on script_host_shutdown.
            assert(dt.world.set_weather({ rain_mm_h = 40, temp_c = 8 }))
        )LUA";
        if (!script_host_load_source(L"wx-env-test", L"WxEnvTest", L"WxEnvTest/scripts/init.lua", v089_dev2_lua, lua_err)) return 201;

        script_host_shutdown();
        WorldWeatherSnapshot wx_after{};
        WorldEnvSnapshot env_after{};
        if (!world_hud_get_weather(wx_after) || wx_after.overridden ||
            wx_after.temp_c != 14.0f || wx_after.rain_mm_h != 0.0f || !wx_after.cycle) return 202;
        if (!world_hud_get_env(env_after) || env_after.overridden ||
            env_after.sun_hour != 10.5f || env_after.day_minutes != 30.0f || env_after.cloud_coverage != 0.25f) return 203;
    }
    world_hud_reset_test_state();
    g_weather_control_active.store(false);
    g_env_control_active.store(false);

    // v0.8.12-dev3 native UI widget suite (ui_widgets capability, draggable slider track,
    // tabs, combo, presets, stepper, toggle, row, badge, banner, section, scroll auto-unwind,
    // color_swatch, color_picker, colored progress, and dt.ui.screen_size).
    script_host_shutdown();
    {
        g_in_game_ui_active.store(true, std::memory_order_release);
        g_frame_hook_active.store(true, std::memory_order_release);

        struct RichUiState {
            int rows = 0;
            int badges = 0;
            int banners = 0;
            int swatches = 0;
            int scroll_begins = 0;
            int scroll_ends = 0;
            int colored_progress = 0;
            int slider_tracks = 0;
            int tooltips = 0;
            int selectables = 0;
            int segmenteds = 0;
            int drags = 0;
            int inputs = 0;
            int keybinds = 0;
            int tables = 0;
            int cards_begin = 0;
            int cards_end = 0;
            int cols_begin = 0;
            int cols_end = 0;
            int plots = 0;
            int canvases = 0;
            int pixel_images = 0;
            int text_boxes = 0;
            int comboboxes = 0;
            int tab_views_begin = 0;
            int tab_views_end = 0;
            int dynamic_images = 0;
            bool hover_on = true;
            bool drag_first_slider = true;
            std::string click_prefix;
        } rich{};

        UiDrawBridge rich_bridge{};
        rich_bridge.user = &rich;
        rich_bridge.begin_panel = [](void*, const char*, const char*, float, float, float, bool, bool, uint8_t, bool*) { return true; };
        rich_bridge.end_panel = [](void*) {};
        rich_bridge.text = [](void*, const char*, uint32_t) {};
        rich_bridge.header = [](void*, const char*) {};
        rich_bridge.button = [](void* u, const char* lbl, bool) {
            auto* s = static_cast<RichUiState*>(u);
            return !s->click_prefix.empty() && lbl && std::strncmp(lbl, s->click_prefix.c_str(), s->click_prefix.size()) == 0;
        };
        rich_bridge.small_button = rich_bridge.button;
        rich_bridge.progress = [](void*, float, const char*) {};
        rich_bridge.progress_colored = [](void* u, float, const char*, uint32_t) { ++static_cast<RichUiState*>(u)->colored_progress; };
        rich_bridge.slider_track = [](void* u, const char*, float* frac, const char*, const char*) {
            auto* s = static_cast<RichUiState*>(u);
            ++s->slider_tracks;
            if (s->drag_first_slider && s->slider_tracks == 1 && frac) {
                *frac = 0.75f;
                return true;
            }
            return false;
        };
        rich_bridge.row = [](void* u, const char*, const char*, uint32_t) { ++static_cast<RichUiState*>(u)->rows; };
        rich_bridge.badge = [](void* u, const char*, uint32_t, uint32_t) { ++static_cast<RichUiState*>(u)->badges; };
        rich_bridge.banner = [](void* u, const char*, int) { ++static_cast<RichUiState*>(u)->banners; };
        rich_bridge.color_swatch = [](void* u, const char*, uint32_t, float) { ++static_cast<RichUiState*>(u)->swatches; };
        rich_bridge.begin_scroll = [](void* u, const char*, float) { ++static_cast<RichUiState*>(u)->scroll_begins; return true; };
        rich_bridge.end_scroll = [](void* u) { ++static_cast<RichUiState*>(u)->scroll_ends; };
        rich_bridge.is_hovered = [](void* u) { return static_cast<RichUiState*>(u)->hover_on; };
        rich_bridge.tooltip = [](void* u, const char* txt) { if (txt && *txt) ++static_cast<RichUiState*>(u)->tooltips; };
        rich_bridge.selectable = [](void* u, const char* lbl, bool, const char*, uint32_t) {
            auto* s = static_cast<RichUiState*>(u);
            ++s->selectables;
            return !s->click_prefix.empty() && lbl && std::strncmp(lbl, s->click_prefix.c_str(), s->click_prefix.size()) == 0;
        };
        rich_bridge.segmented = [](void* u, const char* const*, int count, int sel) {
            auto* s = static_cast<RichUiState*>(u);
            ++s->segmenteds;
            return (s->segmenteds == 1 && count > 1) ? ((sel + 1) % count) : -1;
        };
        rich_bridge.drag_number = [](void* u, const char*, const char*, double* val, double, double, double, const char*) {
            auto* s = static_cast<RichUiState*>(u);
            ++s->drags;
            if (s->drags == 1 && val) { *val = 42.0; return true; }
            return false;
        };
        rich_bridge.input_text = [](void* u, const char*, const char*, std::string& txt, size_t) {
            auto* s = static_cast<RichUiState*>(u);
            ++s->inputs;
            if (s->inputs == 1) { txt = "cab"; return 3; }
            return 0;
        };
        rich_bridge.keybind = [](void* u, const char*, const char*, std::string& combo) {
            auto* s = static_cast<RichUiState*>(u);
            ++s->keybinds;
            if (s->keybinds == 1) { combo = "Alt+F"; return true; }
            return false;
        };
        rich_bridge.table = [](void* u, const char*, const char* const*, int, const float*, const char* const*, int rows, int, float) {
            auto* s = static_cast<RichUiState*>(u);
            ++s->tables;
            return (s->tables == 1 && rows >= 2) ? 2 : 0;
        };
        rich_bridge.begin_card = [](void* u, const char*, const char*, int) { ++static_cast<RichUiState*>(u)->cards_begin; };
        rich_bridge.end_card = [](void* u) { ++static_cast<RichUiState*>(u)->cards_end; };
        rich_bridge.begin_columns = [](void* u, int) { ++static_cast<RichUiState*>(u)->cols_begin; };
        rich_bridge.next_column = [](void*) {};
        rich_bridge.end_columns = [](void* u) { ++static_cast<RichUiState*>(u)->cols_end; };
        rich_bridge.plot = [](void* u, const char*, const float*, int, bool, float, float, float, uint32_t, const char*) {
            ++static_cast<RichUiState*>(u)->plots;
        };
        rich_bridge.canvas = [](void* u, const char*, float, float, const UiCanvasCmd*, size_t, float* rx, float* ry, bool* hov) {
            auto* s = static_cast<RichUiState*>(u);
            ++s->canvases;
            if (rx) *rx = 50.0f;
            if (ry) *ry = 25.0f;
            if (hov) *hov = true;
            return s->canvases == 1;
        };
        rich_bridge.pixel_image = [](void* u, const char*, int, int, const uint32_t*, float) {
            ++static_cast<RichUiState*>(u)->pixel_images;
        };
        rich_bridge.text_box = [](void* u, const char*, const char*, std::string& txt, size_t, float, bool ml, bool ro, const char*) {
            auto* s = static_cast<RichUiState*>(u);
            ++s->text_boxes;
            if (s->text_boxes == 1 && ml && !ro) { txt = "line1\nline2"; return 3; }
            return 0;
        };
        rich_bridge.combobox = [](void* u, const char*, const char*, const char* const*, const char* const*, int count, int sel, float, bool, const char*) {
            auto* s = static_cast<RichUiState*>(u);
            ++s->comboboxes;
            return (s->comboboxes == 1 && count > 1) ? ((sel + 1) % count) : -1;
        };
        rich_bridge.begin_tab_view = [](void* u, const char*, const char* const*, const char* const*, int count, int active) {
            auto* s = static_cast<RichUiState*>(u);
            ++s->tab_views_begin;
            return (s->tab_views_begin == 1 && count > 1) ? ((active + 1) % count) : active;
        };
        rich_bridge.end_tab_view = [](void* u) { ++static_cast<RichUiState*>(u)->tab_views_end; };
        rich_bridge.dynamic_image = [](void* u, const char*, const char*, int iw, int ih, const uint32_t*, float, float,
                                       const UiCanvasCmd*, size_t oc, float* rx, float* ry, bool* hov) {
            auto* s = static_cast<RichUiState*>(u);
            ++s->dynamic_images;
            if (rx) *rx = static_cast<float>(iw);
            if (ry) *ry = static_cast<float>(ih + static_cast<int>(oc));
            if (hov) *hov = true;
            return s->dynamic_images == 1;
        };
        rich_bridge.separator = [](void*) {};
        rich_bridge.same_line = [](void*, float) {};
        rich_bridge.spacer = [](void*, float) {};

        const std::string rich_lua = R"LUA(
            assert(dt.has("in_game_ui") and dt.has("ui_widgets"))
            local tab, combo_idx, spd, int_v, step_v = 1, 1, 100, 2, 10
            local tog, cr, cg, cb = false, 0.2, 0.4, 0.6
            local lb_idx, seg_idx, drag_v, inp_s, kb_s = 1, 1, 10, "", ""
            local ms_map = {a = true, b = false}
            local saw_drag, saw_tab, saw_combo, saw_preset, saw_sec = false, false, false, false, false
            local saw_seg, saw_drag_num, saw_inp, saw_kb, saw_tbl, saw_cvs = false, false, false, false, false, false
            local saw_tb, saw_cb, saw_tv, saw_dyn_img = false, false, false, false
            local tv_idx, cb_idx, tb_s = 1, 1, ""
            local dyn_img = dt.ui.create_image("mini", 16, 12)
            local iw, ih = dyn_img:size()
            assert(iw == 16 and ih == 12)
            assert(dt.ui.get_image("mini") ~= nil)
            dyn_img:clear("#182028")
            dyn_img:set_pixel(2, 3, "ok")
            dyn_img:fill_rect(4, 4, 4, 3, "info")
            dyn_img:draw_line(0, 0, 15, 11, "warn")
            dyn_img:draw_circle(8, 6, 3, "error", true)
            dt.ui.panel("rich_ui", "Rich UI", function(ui)
                local w, h = dt.ui.screen_size()
                assert(w == 1920 and h == 1080)
                local ntv, tvc = ui.begin_tab_view("main_tv", {{label = "A", badge = "FLY"}, {label = "B"}}, tv_idx)
                if tvc and ntv == 2 then tv_idx = ntv; saw_tv = true end
                local nt, tc = ui.tabs({"One", "Two"}, tab, 2)
                if tc then tab = nt; saw_tab = true end
                ui.row("Speed", "42 km/h", "ok")
                assert(ui.is_hovered() == true)
                assert(ui.tooltip("Current vehicle speed") == true)
                ui.badge("LIVE", "live")
                ui.banner("Ready", "ok")
                ui.progress(0.5, "Load", "info")
                local ns, sc = ui.slider("Top speed", spd, 50, 150, 5, "%")
                if sc then spd = ns; saw_drag = true end
                int_v = ui.slider_int("Range", int_v, 1, 4, 1)
                step_v = ui.stepper("Step", step_v, 0, 100, 10, "m")
                tog = ui.toggle("Compact HUD", tog)
                local nc, cc = ui.combo("Model", {"Truck", "Dozer", "Hauler"}, combo_idx)
                if cc then combo_idx = nc; saw_combo = true end
                local pv, pc = ui.presets("Quick", {{label = "75%", value = 75}, {label = "125%", value = 125}}, 75)
                if pc and pv == 125 then saw_preset = true end
                if ui.section("Advanced", false) then saw_sec = true end
                ui.color_swatch("Preview", {0.5, 0.25, 0.75}, 18)
                cr, cg, cb = ui.color_picker("Paint", cr, cg, cb)
                if ui.begin_scroll("list", 120) then
                    ui.small_button("Item")
                    ui.end_scroll()
                end
                lb_idx = ui.listbox("Vehicles", {{label = "Truck", right = "12 m"}, {label = "Dozer", right = "40 m"}}, lb_idx, 100)
                ui.multi_select("HUD", {{key = "a", label = "Minimap"}, {key = "b", label = "Balance"}}, ms_map, 80)
                local nseg, seg_ch = ui.segmented("Weather", {"Dry", "Rain", "Snow"}, seg_idx)
                if seg_ch then seg_idx = nseg; saw_seg = true end
                local nd, d_ch = ui.drag_number("X", drag_v, 1, 0, 100, "m")
                if d_ch and nd == 42 then drag_v = nd; saw_drag_num = true end
                local ni, i_ch, i_sub = ui.input_text("Filter", inp_s, 32)
                if i_ch and i_sub and ni == "cab" then inp_s = ni; saw_inp = true end
                local nkb, kb_ch = ui.keybind("Fly", kb_s)
                if kb_ch and nkb == "Alt+F" then kb_s = nkb; saw_kb = true end
                local trow = ui.table({"Name", "Dist"}, {{"Truck", "12 m"}, {"Dozer", "40 m"}}, {height = 80, selected = 1})
                if trow == 2 then saw_tbl = true end
                ui.begin_card("Telemetry", "Live", "ok")
                ui.begin_columns(2)
                ui.plot_lines("Speed", {0, 12, 24, 18}, {min = 0, height = 48, color = "ok"})
                ui.next_column()
                ui.plot_bars("Econ", {500, 400, 150, 50}, {min = 0, height = 48, color = "info"})
                ui.end_columns()
                local c_click, cx, cy, c_hov = ui.canvas("radar", 120, 80, {
                    {"border", 0, 0, 120, 80, "info", 1},
                    {"line", 10, 10, 60, 40, "ok", 2},
                    {"dot", 60, 40, 4, "warn"},
                    {"text", 4, 4, "N"},
                })
                if c_click and c_hov and cx == 50 and cy == 25 then saw_cvs = true end
                ui.pixel_image("Heightmap", 2, 2, {"ok", "info", "warn", "error"}, 8)
                local ntb, tb_ch, tb_sub = ui.text_box("Notes", tb_s, {multiline = true, height = 64, placeholder = "Write..."})
                if tb_ch and tb_sub and ntb == "line1\nline2" then tb_s = ntb; saw_tb = true end
                local ncb, cb_ch = ui.combobox("Site", {{label = "Alpha", right = "OK"}, {label = "Beta"}}, cb_idx, {searchable = true})
                if cb_ch and ncb == 2 then cb_idx = ncb; saw_cb = true end
                local iclk, irx, iry, ihov = ui.image(dyn_img, {label = "Minimap", width = 128, height = 96, overlays = {{"dot", 64, 48, 3, "ok"}}})
                if iclk and ihov and irx == 16 and iry == 13 then saw_dyn_img = true end
                ui.end_card()
                ui.end_tab_view()
            end, { open = true, show_in = "all" })
            dt.ui.panel("scroll_err", "ScrollErr", function(ui)
                ui.begin_tab_view("err_tv", {"Err"}, 1)
                ui.begin_card("ErrCard", nil, "error")
                ui.begin_columns(2)
                if ui.begin_scroll("leak", 80) then
                    error("boom inside scroll")
                end
            end, { open = true, show_in = "all" })
            dt.events.on("rich_check", function()
                assert(saw_drag and spd == 125)
                assert(saw_tab and tab == 2)
                assert(saw_combo and combo_idx == 2)
                assert(saw_preset)
                assert(saw_sec)
                assert(saw_seg and seg_idx == 2)
                assert(saw_drag_num and drag_v == 42)
                assert(saw_inp and inp_s == "cab")
                assert(saw_kb and kb_s == "Alt+F")
                assert(saw_tbl)
                assert(saw_cvs)
                assert(saw_tb and tb_s == "line1\nline2")
                assert(saw_cb and cb_idx == 2)
                assert(saw_tv and tv_idx == 2)
                assert(saw_dyn_img)
                dyn_img:destroy()
                local dw, dh = dyn_img:size()
                assert(dw == 0 and dh == 0 and dt.ui.get_image("mini") == nil)
            end)
        )LUA";
        if (!script_host_load_source(L"rich-ui-test", L"RichUiTest", L"RichUiTest/scripts/init.lua", rich_lua, lua_err)) return 204;

        FrameContext fc{};
        fc.dt = 1.0f / 60.0f; fc.frame = 1; fc.width = 1920.0f; fc.height = 1080.0f; fc.in_menu = false; fc.focused = true;
        script_host_dispatch_frame(fc);

        // Pass 1: drag first slider to 0.75 (50..150 -> 125), click tab "Two"
        rich.click_prefix = "Two";
        script_host_render_ui_panels(rich_bridge);
        rich.drag_first_slider = false;
        // Pass 2: click ">" on combo (1 -> 2)
        rich.click_prefix = ">";
        script_host_render_ui_panels(rich_bridge);
        // Pass 3: click preset "125%"
        rich.click_prefix = "125%";
        script_host_render_ui_panels(rich_bridge);
        // Pass 4: click collapsible section "[+] Advanced"
        rich.click_prefix = "[+] Advanced";
        script_host_render_ui_panels(rich_bridge);
        // Pass 5: verify section stays open persistently without clicking
        rich.click_prefix.clear();
        script_host_render_ui_panels(rich_bridge);

        if (rich.rows < 5 || rich.badges < 5 || rich.banners < 5 || rich.swatches < 10 ||
            rich.colored_progress < 5 || rich.tooltips < 5 ||
            rich.selectables < 20 || rich.segmenteds < 5 || rich.drags < 5 ||
            rich.inputs < 5 || rich.keybinds < 5 || rich.tables < 5 ||
            rich.cards_begin != rich.cards_end || rich.cards_begin < 6 ||
            rich.cols_begin != rich.cols_end || rich.cols_begin < 6 ||
            rich.plots < 10 || rich.canvases < 5 || rich.pixel_images < 5 ||
            rich.text_boxes < 5 || rich.comboboxes < 5 ||
            rich.tab_views_begin != rich.tab_views_end || rich.tab_views_begin < 6 ||
            rich.dynamic_images < 5 ||
            rich.scroll_begins != rich.scroll_ends || rich.scroll_begins < 16) {
            return 205;
        }
        const std::string check_lua = R"LUA(
            assert(dt.events.emit("rich_check") == 1)
        )LUA";
        if (!script_host_load_source(L"rich-ui-verify", L"RichUiVerify", L"RichUiVerify/scripts/init.lua", check_lua, lua_err)) return 206;

        // Verify dt.config registration, get/set/all/reset, on_change callback, and MODS gear config rendering.
        const std::string cfg_lua = R"LUA(
            assert(dt.has("mod_config"))
            local seen_key, seen_val = nil, nil
            local cur = dt.config.register({
                {key = "enabled", label = "Enabled", type = "bool", default = true, section = "Main"},
                {key = "speed", label = "Speed", type = "float", default = 20, min = 5, max = 100, step = 5, unit = "m/s"},
                {key = "mode", label = "Mode", type = "choice", options = {"Safe", "Fast"}, default = "Safe"},
                {key = "tag", label = "Tag", type = "string", default = "abc"},
            }, function(k, v) seen_key, seen_val = k, v end)
            assert(cur.enabled == true and cur.speed == 20 and cur.mode == "Safe" and cur.tag == "abc")
            assert(dt.config.set("speed", 45) == true and dt.config.get("speed") == 45)
            assert(seen_key == "speed" and seen_val == 45)
            assert(dt.config.reset("speed") == true and dt.config.get("speed") == 20)
            local all = dt.config.all()
            assert(all.mode == "Safe" and all.tag == "abc")
        )LUA";
        if (!script_host_load_source(L"cfg-mod", L"CfgMod", L"CfgMod/scripts/init.lua", cfg_lua, lua_err)) return 207;
        if (!script_host_mod_has_config(L"cfg-mod") || !script_host_mod_has_config(L"CFG-MOD") ||
            script_host_mod_has_config(L"no-such-mod")) return 208;
        int cfg_sliders = 0, cfg_combos = 0, cfg_boxes = 0;
        UiDrawBridge cfg_bridge{};
        struct CfgBridgeState { int* s; int* c; int* b; } cbs{&cfg_sliders, &cfg_combos, &cfg_boxes};
        cfg_bridge.user = &cbs;
        cfg_bridge.header = [](void*, const char*) {};
        cfg_bridge.separator = [](void*) {};
        cfg_bridge.button = [](void*, const char*, bool) { return false; };
        cfg_bridge.slider_track = [](void* u, const char*, float*, const char*, const char*) { ++(*static_cast<CfgBridgeState*>(u)->s); return false; };
        cfg_bridge.combobox = [](void* u, const char*, const char*, const char* const*, const char* const*, int, int, float, bool, const char*) { ++(*static_cast<CfgBridgeState*>(u)->c); return -1; };
        cfg_bridge.text_box = [](void* u, const char*, const char*, std::string&, size_t, float, bool, bool, const char*) { ++(*static_cast<CfgBridgeState*>(u)->b); return 0; };
        script_host_render_mod_config(L"cfg-mod", cfg_bridge);
        if (cfg_sliders != 1 || cfg_combos != 1 || cfg_boxes != 1) return 209;
    }
    script_host_shutdown();

    {
        // Verify site_minimap capability, frameless HUD panels, dt.map.textures(), dt.map.markers(), and ui.map_circle().
        g_map_api_active.store(true, std::memory_order_release);
        g_map_circle_textured_active.store(true, std::memory_order_release);
        MapTexturesSnapshot mts{};
        mts.site_map = {true, nullptr, 0x11223344ULL, 0.0f, 0.0f, 1.0f, 1.0f, 42ULL};
        mts.minimap = {true, nullptr, 0x55667788ULL, 0.0f, 0.0f, 1.0f, 1.0f, 43ULL};
        world_hud_set_test_map_textures(&mts);

        const std::string minimap_lua = R"LUA(
            assert(dt.has("site_minimap"))
            local tex = dt.map.textures()
            assert(tex.site_map.available == true and tex.site_map.captured_frame == 42)
            assert(tex.minimap.available == true and tex.minimap.captured_frame == 43)
            assert(tex.textured_circle == true)
            dt.map.clear_markers()
            assert(dt.map.set_marker("wp1", { x = 40, z = -60, label = "Dump", color = "warn" }) == true)
            local ms = dt.map.markers()
            assert(#ms == 1 and ms[1].label == "Dump" and ms[1].x == 40 and ms[1].z == -60)
            dt.ui.panel("mm_circle", "Circle", function(ui)
                local clicked, info = ui.map_circle("mm", {
                    radius = 84,
                    zoom_meters = 160,
                    rotate = true,
                    heading = 1.5,
                    center_x = 12,
                    center_z = -24,
                    source = "auto",
                    show_markers = true,
                    show_vehicles = true,
                    show_north = true,
                    show_compass = true,
                    top_label = "14:25",
                    bg_color = {0, 0, 0, 0},
                })
                assert(clicked == true and info.source == "site_map" and info.hovered == true)
            end, { hud = true, frameless = true, anchor = "bottom_left", width = 176 })
            dt.events.on("map_loaded", function() end)
        )LUA";
        if (!script_host_load_source(L"mm-mod", L"CircleMinimapTest", L"CircleMinimapTest/scripts/init.lua", minimap_lua, lua_err)) return 210;
        struct MapCircleProbe {
            bool saw_frameless = false;
            float panel_w = 0.0f;
            int circle_calls = 0;
            size_t marker_count = 0;
            UiMapCircleOpts last_opts{};
        } mc_probe{};
        UiDrawBridge mc_bridge{};
        mc_bridge.user = &mc_probe;
        mc_bridge.begin_panel = [](void* u, const char*, const char*, float, float, float w, bool hud, bool frameless, uint8_t, bool*) {
            auto* p = static_cast<MapCircleProbe*>(u);
            if (hud && frameless) p->saw_frameless = true;
            p->panel_w = w;
            return true;
        };
        mc_bridge.end_panel = [](void*) {};
        mc_bridge.map_circle = [](void* u, const char*, const UiMapCircleOpts& opts,
                                  const MapMarkerEntry*, size_t marker_count,
                                  const char** source_used_out, float* rx_out, float* ry_out, bool* hov_out) {
            auto* p = static_cast<MapCircleProbe*>(u);
            ++p->circle_calls;
            p->marker_count = marker_count;
            p->last_opts = opts;
            if (source_used_out) *source_used_out = "site_map";
            if (rx_out) *rx_out = 10.0f;
            if (ry_out) *ry_out = 20.0f;
            if (hov_out) *hov_out = true;
            return true;
        };
        script_host_render_ui_panels(mc_bridge);
        if (!mc_probe.saw_frameless || mc_probe.panel_w != 176.0f || mc_probe.circle_calls != 1 ||
            mc_probe.marker_count != 1 ||
            mc_probe.last_opts.radius != 84.0f || mc_probe.last_opts.zoom_meters != 160.0f ||
            !mc_probe.last_opts.rotate_with_heading || !mc_probe.last_opts.has_center ||
            mc_probe.last_opts.center_x != 12.0f || mc_probe.last_opts.center_z != -24.0f ||
            !mc_probe.last_opts.show_compass || mc_probe.last_opts.top_label != "14:25" ||
            !mc_probe.last_opts.has_bg_rgba || mc_probe.last_opts.bg_rgba != 0) {
            return 211;
        }
        world_hud_on_gpu_texture_released(0x11223344ULL);
        MapTexturesSnapshot after_rel{};
        world_hud_get_map_textures(after_rel);
        if (after_rel.site_map.available || !after_rel.minimap.available) return 212;
        uint64_t live_slot_val = 0x55667788ULL;
        MapTextureSlotSnapshot live_check = after_rel.minimap;
        live_check.live_slot_ptr = &live_slot_val;
        if (!world_hud_validate_live_map_texture(live_check)) return 212;
        live_slot_val = 0ULL;
        if (world_hud_validate_live_map_texture(live_check)) return 212;
        world_hud_reset_test_state();
        MapTexturesSnapshot cleared{};
        world_hud_get_map_textures(cleared);
        if (cleared.site_map.available || cleared.minimap.available) return 212;
        g_map_api_active.store(false, std::memory_order_release);
        g_map_circle_textured_active.store(false, std::memory_order_release);
    }
    script_host_shutdown();

    {
        // Verify vehicle_seat capability defaults, seat_count/drivable fields, and fail-closed enter/exit outside gameplay.
        VehicleSnapshot drivable_v{};
        drivable_v.id = 10; drivable_v.slot = 1; drivable_v.name = "excavator"; drivable_v.active = false;
        drivable_v.seat_count = 1;
        VehicleSnapshot trailer_v{};
        trailer_v.id = 11; trailer_v.slot = 2; trailer_v.name = "trailer"; trailer_v.active = false;
        trailer_v.seat_count = 0;
        world_hud_set_test_vehicles({drivable_v, trailer_v});
        g_vehicle_api_active.store(true, std::memory_order_release);

        const std::string seat_lua = R"LUA(
            assert(not dt.has("vehicle_seat"))
            local list = dt.vehicle.list()
            assert(#list == 2)
            assert(list[1].seats == 1 and list[1].drivable == true)
            assert(list[2].seats == 0 and list[2].drivable == false)
            local ok1, r1 = dt.vehicle.enter(list[1].id)
            assert(ok1 == false and r1 == "unsupported_build")
            local ok1f, r1f = dt.vehicle.enter(list[1].id, 0, false)
            assert(ok1f == false and r1f == "unsupported_build")
            local ok1t, r1t = dt.vehicle.enter(list[1].id, 0, true)
            assert(ok1t == false and r1t == "unsupported_build")
            local ok2, r2 = dt.vehicle.enter(0)
            assert(ok2 == false and r2 == "vehicle_not_found")
            local ok3, r3 = dt.vehicle.enter(list[1].id, 99)
            assert(ok3 == false and r3 == "invalid_seat")
            local ok4, r4 = dt.vehicle.exit()
            assert(ok4 == false and r4 == "unsupported_build")
        )LUA";
        if (!script_host_load_source(L"vehicle-seat-mod", L"VehicleSeatTest", L"VehicleSeatTest/scripts/init.lua", seat_lua, lua_err)) return 213;
        world_hud_reset_test_state();
        g_vehicle_api_active.store(false, std::memory_order_release);
    }
    script_host_shutdown();

    {
        // Verify extended ui.canvas primitives (clear, circle, ring, arc, tri, aligned text).
        const std::string canvas_v2_lua = R"LUA(
            dt.ui.panel("cv2", "CanvasV2", function(ui)
                ui.canvas("gauges", 320, 140, {
                    { "clear" },
                    { "circle", 80, 70, 50, {0.1, 0.1, 0.1, 0.9} },
                    { "ring", 80, 70, 48, 52, "warn" },
                    { "arc", 80, 70, 40, 46, 225, 360, "ok" },
                    { "tri", 80, 24, 77, 72, 83, 72, "error" },
                    { "text", 80, 96, "42 km/h", "default", "center" },
                })
            end, { hud = true, frameless = true, width = 340 })
        )LUA";
        if (!script_host_load_source(L"cv2-mod", L"CanvasV2Test", L"CanvasV2Test/scripts/init.lua", canvas_v2_lua, lua_err)) return 214;
        struct CanvasV2Probe {
            int calls = 0;
            size_t count = 0;
            bool saw_clear = false;
            bool saw_circle = false;
            bool saw_ring = false;
            bool saw_arc = false;
            bool saw_tri = false;
            bool saw_center_text = false;
        } cv2_probe{};
        UiDrawBridge cv2_bridge{};
        cv2_bridge.user = &cv2_probe;
        cv2_bridge.begin_panel = [](void*, const char*, const char*, float, float, float, bool, bool, uint8_t, bool*) { return true; };
        cv2_bridge.end_panel = [](void*) {};
        cv2_bridge.canvas = [](void* u, const char*, float, float, const UiCanvasCmd* cmds, size_t count, float*, float*, bool*) {
            auto* p = static_cast<CanvasV2Probe*>(u);
            ++p->calls;
            p->count = count;
            for (size_t i = 0; i < count; ++i) {
                if (cmds[i].kind == UiCanvasCmd::Clear) p->saw_clear = true;
                else if (cmds[i].kind == UiCanvasCmd::Circle) p->saw_circle = true;
                else if (cmds[i].kind == UiCanvasCmd::Ring) p->saw_ring = true;
                else if (cmds[i].kind == UiCanvasCmd::Arc && cmds[i].param == 225.0f && cmds[i].param2 == 360.0f) p->saw_arc = true;
                else if (cmds[i].kind == UiCanvasCmd::Tri) p->saw_tri = true;
                else if (cmds[i].kind == UiCanvasCmd::Text && cmds[i].align == 1 && cmds[i].text == "42 km/h") p->saw_center_text = true;
            }
            return false;
        };
        script_host_render_ui_panels(cv2_bridge);
        if (cv2_probe.calls != 1 || cv2_probe.count != 6 ||
            !cv2_probe.saw_clear || !cv2_probe.saw_circle || !cv2_probe.saw_ring ||
            !cv2_probe.saw_arc || !cv2_probe.saw_tri || !cv2_probe.saw_center_text) {
            return 215;
        }
    }
    script_host_shutdown();

    // Clean up test storage file & folder.
    script_host_shutdown();
    const std::wstring storage_dir = test_dir + L"\\mod-data";
    DeleteFileW((storage_dir + L"\\store-mod.json").c_str());
    RemoveDirectoryW(storage_dir.c_str());
    g_runtime_directory.clear();

    g_cursor_hook_active.store(false, std::memory_order_release);
    g_ui_cursor_mode.store(false, std::memory_order_release);
    g_tick_hook_active.store(false, std::memory_order_release);
    g_input_api_active.store(false, std::memory_order_release);
    g_frame_hook_active.store(false, std::memory_order_release);
    g_in_game_ui_active.store(false, std::memory_order_release);
    RemoveDirectoryW(runtime_dir.c_str());
    return 0;
}
