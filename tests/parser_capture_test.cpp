#include "../hook/dirt_town_mod_overlay.cpp"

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

int main() {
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
    if (latest_event_text.find(L"FALLBACK / PACK_FALLBACK") == std::wstring::npos ||
        latest_event_text.find(L"48 B") == std::wstring::npos ||
        latest_event_text.find(L"t+3s") == std::wstring::npos ||
        latest_event_text.find(L"source hash changed after activation") == std::wstring::npos) return 21;
    if (runtime_event_color(latest_event) != RGB(235, 190, 111) ||
        latest_resource_event_locked({L"machines/missing.toml", L"better-truck", L"BetterTruck"}) ||
        runtime_event_text(nullptr) != L"No runtime event recorded for this resource yet") return 22;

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
    const std::wstring api_test_path = module_directory() + L"\\resource-api." +
        std::to_wstring(GetCurrentProcessId()) + L".tsv";
    const auto write_test_status = [](const std::wstring& path, const std::string& contents) {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        const BOOL ok = WriteFile(file, contents.data(), static_cast<DWORD>(contents.size()),
                                  &written, nullptr);
        CloseHandle(file);
        return ok && written == contents.size();
    };
    if (api_test_path.empty() || !write_test_status(api_test_path, status_payload) ||
        !read_resource_api_status() || !g_runtime_status_valid || g_runtime_state != "ACTIVE" ||
        g_overlay_mode != "DYNAMIC" || g_resources[0].state != "READ_OK" ||
        g_resources[0].attempts != 1 || g_runtime_mod_resource_calls != 1) return 23;
    g_native_menu_requested = true;
    const std::string menu_status = kMenuResourceApiMagic + status_payload.substr(status_payload.find('\n'));
    const std::string menu_row = "NATIVE_MENU\tmodloader.mod_list\tACTIVE\t2\n";
    g_runtime_status_valid = false;
    if (!write_test_status(api_test_path, menu_status + menu_row) || !read_resource_api_status()) return 30;
    for (const std::string& row : std::vector<std::string>{
            "", menu_row + menu_row, "NATIVE_MENU\tmodloader.mod_list\tUNAVAILABLE\t1\n",
            "NATIVE_MENU\tmodloader.mod_list\tACTIVE\t18446744073709551616\n"}) {
        g_runtime_status_valid = false;
        if (!write_test_status(api_test_path, menu_status + row) || read_resource_api_status() ||
            g_runtime_status_valid) return 31;
    }
    g_native_menu_requested = false;
    DeleteFileW(api_test_path.c_str());

    // Verify full 32-bit PID parsing (PIDs > 1,000,000 are valid on Windows).
    unsigned int high_pid = 0;
    if (!parse_u32("2500000", high_pid) || high_pid != 2500000u) return 32;
    if (!parse_u32("4294967295", high_pid) || high_pid != 4294967295u) return 33;
    if (parse_u32("4294967296", high_pid)) return 34;

    // Verify live in-memory snapshot and filtering for the native ImGui Mods panel
    // work directly from memory without disk TSV round-trips.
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

    // Verify build-injected version macro is populated.
    if (std::strlen(MODLOADER_VERSION) == 0) return 40;

    // Verify signed priority parsing, draft load-order preview, reordering, toggling,
    // conflict recalculation, and atomic pending-config serialization.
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
    if (draft_has_changes(initial_catalog, draft_catalog)) return 44;
    DraftPreview preview = recompute_draft_preview(draft_catalog);
    if (preview.enabled_count != 2 || preview.effective_total != 2 ||
        preview.winning_counts[0] != 2 || preview.winning_counts[1] != 0 ||
        preview.lost_counts[1] != 1 || preview.conflicts.size() != 1 ||
        preview.conflicts[0].winner != L"ModA" || preview.conflicts[0].losers.size() != 1 ||
        preview.conflicts[0].losers[0] != L"ModB") return 45;

    // Move ModB above ModA: ModB should now win machines/truck.toml.
    if (!move_draft_mod(draft_catalog, 1, -1) || move_draft_mod(draft_catalog, 0, -1)) return 46;
    if (!draft_has_changes(initial_catalog, draft_catalog) ||
        !draft_mod_changed(initial_catalog, draft_catalog, 0)) return 47;
    preview = recompute_draft_preview(draft_catalog);
    if (preview.winning_counts[0] != 1 || preview.winning_counts[1] != 1 ||
        preview.lost_counts[1] != 1 || preview.conflicts.size() != 1 ||
        preview.conflicts[0].winner != L"ModB" || preview.conflicts[0].losers[0] != L"ModA") return 48;

    // Enable ModC and disable ModA: ModC should now win machines/dozer.toml with 0 conflicts.
    if (!toggle_draft_mod(draft_catalog, 2) || !toggle_draft_mod(draft_catalog, 1)) return 49;
    preview = recompute_draft_preview(draft_catalog);
    if (preview.enabled_count != 2 || preview.effective_total != 2 ||
        preview.winning_counts[0] != 1 || preview.winning_counts[1] != 0 ||
        preview.winning_counts[2] != 1 || !preview.conflicts.empty()) return 50;

    // Write and inspect pending-config.<PID>.tsv for APPLY_AND_RESTART with MODE and PROFILE.
    const std::wstring test_dir = module_directory();
    const DWORD test_pid = GetCurrentProcessId();
    if (!write_pending_mod_config(test_dir, g_session_id, test_pid, draft_catalog,
                                  "APPLY_AND_RESTART", "DYNAMIC", true, L"MyProfile")) return 51;
    std::string pending_contents;
    const std::wstring pending_file = test_dir + L"\\pending-config." + std::to_wstring(test_pid) + L".tsv";
    if (!read_file(pending_file, pending_contents)) return 52;
    DeleteFileW(pending_file.c_str());
    if (pending_contents.find(std::string(kPendingConfigMagic) + "\nSESSION\t" + g_session_id) != 0 ||
        pending_contents.find("\nACTION\tAPPLY_AND_RESTART\nMODE\tDYNAMIC\nPROFILE\t" +
                              encode_hex("MyProfile") + "\n") == std::string::npos ||
        pending_contents.find("MOD\t" + encode_hex("ModB") + "\t1\nMOD\t" + encode_hex("ModA") +
                              "\t0\nMOD\t" + encode_hex("ModC") + "\t1\n") == std::string::npos) return 53;

    // Verify V6 active-mods.tsv manifest parsing with CATALOG_META, CATALOG_ERROR, and AVAILABLE_PROFILE.
    const std::wstring manifest_path = test_dir + L"\\active-mods.tsv";
    const std::wstring log_file = test_dir + L"\\logs\\test.log";
    std::string log_utf8;
    if (!wide_to_utf8(log_file, log_utf8)) return 54;
    const std::string v6_manifest =
        "DIRTTOWN_MODS_V6\n"
        "SESSION\t" + g_session_id + "\n"
        "ARCHIVE\t" + g_archive_hash + "\n"
        "MODE\tARCHIVE\n"
        "LOG\t" + encode_hex(log_utf8) + "\n"
        "NATIVE_MENU\tMOD_LIST\n"
        "PROFILE\t" + encode_hex("MyProfile") + "\n"
        "MOD\t" + mod_id_hex + "\t" + mod_name_hex + "\t1\n"
        "FILE\t" + resource_path_hex + "\t" + mod_id_hex + "\t" + mod_name_hex + "\t" + std::string(64, 'a') + "\t\n"
        "CATALOG\t" + mod_id_hex + "\t" + mod_name_hex + "\t1\t1\t0\t2\t1\t1\n"
        "CATALOG\t" + encode_hex("disabled-mod") + "\t" + encode_hex("DisabledMod") + "\t0\t1\t1\t1\t1\t0\n"
        "CATALOG_FILE\t" + mod_name_hex + "\t" + resource_path_hex + "\n"
        "CATALOG_FILE\t" + encode_hex("DisabledMod") + "\t" + resource_path_hex + "\n"
        "CATALOG_META\t" + mod_name_hex + "\t" + encode_hex("Better Truck") + "\t" +
            encode_hex("1.4") + "\t" + encode_hex("Patryk") + "\t" + encode_hex("Fast truck") + "\n"
        "CATALOG_ERROR\t" + encode_hex("DisabledMod") + "\t" + encode_hex("Invalid TOML in bad.toml") + "\n"
        "AVAILABLE_PROFILE\t" + encode_hex("MyProfile") + "\n"
        "AVAILABLE_PROFILE_MOD\t" + encode_hex("MyProfile") + "\t" + mod_name_hex + "\n";
    if (!write_test_status(manifest_path, v6_manifest)) return 55;
    const bool v6_ok = read_session_metadata();
    DeleteFileW(manifest_path.c_str());
    if (!v6_ok || !g_has_catalog || g_profile_name != L"MyProfile" ||
        g_initial_catalog.size() != 2 || g_draft_catalog.size() != 2 ||
        !g_draft_catalog[0].enabled || g_draft_catalog[1].enabled ||
        g_draft_catalog[0].display_name != L"Better Truck" || g_draft_catalog[0].version != L"1.4" ||
        g_draft_catalog[0].author != L"Patryk" || g_draft_catalog[0].description != L"Fast truck" ||
        g_draft_catalog[1].validation_error != L"Invalid TOML in bad.toml" ||
        g_available_profiles.size() != 1 || g_available_profiles[0].name != L"MyProfile" ||
        g_draft_catalog[1].files.size() != 1 || g_panel_tab != 0) return 56;

    // Invalid disabled mod must not be enabled by toggle_draft_mod or set_all_draft_mods_enabled.
    if (toggle_draft_mod(g_draft_catalog, 1) || g_draft_catalog[1].enabled) return 57;
    if (set_all_draft_mods_enabled(g_draft_catalog, true) != 1 || g_draft_catalog[1].enabled) return 58;
    apply_draft_profile(g_draft_catalog, g_available_profiles, L"MyProfile");
    if (!g_draft_catalog[0].in_profile || g_draft_catalog[1].in_profile) return 59;
    apply_draft_profile(g_draft_catalog, g_available_profiles, L"");
    if (!g_draft_catalog[0].in_profile || !g_draft_catalog[1].in_profile) return 60;

    // Verify profile cycling (all -> MyProfile -> SecondProfile -> all) and unsaved mods* badge state.
    g_available_profiles.push_back({L"SecondProfile", {L"DisabledMod"}});
    g_draft_profile_name.clear();
    g_saved_catalog = g_draft_catalog;
    g_saved_overlay_mode = g_draft_overlay_mode;
    g_saved_profile_name = g_draft_profile_name;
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
    return 0;
}
