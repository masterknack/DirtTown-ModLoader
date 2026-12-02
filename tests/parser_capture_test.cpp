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
