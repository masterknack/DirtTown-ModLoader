#include "state.hpp"
#include "scanner.hpp"
#include "script_host.hpp"

namespace dt_hook {

static bool memory_range_accessible(const void* address, size_t size, bool writable) {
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
        if (writable && protect != PAGE_READWRITE && protect != PAGE_WRITECOPY &&
            protect != PAGE_EXECUTE_READWRITE && protect != PAGE_EXECUTE_WRITECOPY) {
            return false;
        }
        const uintptr_t region_end = reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
        if (region_end <= current) return false;
        current = region_end;
    }
    return true;
}

static bool read_dynamic_override(const ActiveResource& resource, std::vector<char>& bytes,
                                  std::string& failure) {
    if (resource.source_relative.empty() || !valid_relative_path(resource.source_relative)) {
        failure = "invalid manifest source path";
        return false;
    }
    const std::wstring* base_root = nullptr;
    const std::wstring* final_root = nullptr;
    std::wstring sub_relative;
    if (!resolve_dynamic_source_root(resource.source_relative, base_root, final_root, sub_relative)) {
        failure = "dynamic mods root unavailable";
        return false;
    }
    std::wstring source = *base_root + L"\\" + sub_relative;
    std::replace(source.begin(), source.end(), L'/', L'\\');
    HANDLE file = CreateFileW(source.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        failure = "source open failed (win32=" + std::to_string(GetLastError()) + ")";
        return false;
    }
    const std::wstring final_file = final_path_for_handle(file);
    if (final_file.empty() || final_file.size() <= final_root->size() ||
        CompareStringOrdinal(final_file.data(), static_cast<int>(final_root->size()),
            final_root->data(), static_cast<int>(final_root->size()), TRUE) != CSTR_EQUAL) {
        CloseHandle(file);
        failure = "source resolved outside mods directory";
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 ||
        static_cast<unsigned long long>(size.QuadPart) > kMaxDynamicResourceBytes) {
        CloseHandle(file);
        failure = "source size exceeds limit";
        return false;
    }
    bytes.assign(static_cast<size_t>(size.QuadPart), '\0');
    size_t offset = 0;
    while (offset < bytes.size()) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(bytes.size() - offset, 1024 * 1024));
        DWORD read = 0;
        if (!ReadFile(file, bytes.data() + offset, chunk, &read, nullptr) || !read) {
            CloseHandle(file);
            failure = "source read failed";
            return false;
        }
        offset += read;
    }
    CloseHandle(file);

    std::string actual_hash;
    if (!sha256_bytes(bytes, actual_hash) || actual_hash != resource.sha256) {
        failure = "source hash changed after activation";
        return false;
    }
    return true;
}

bool replace_game_bytes_with_allocator(void** output, const std::vector<char>& bytes,
                                       std::string& failure, GameMalloc game_malloc, GameFree game_free) {
    if (!output || !memory_range_accessible(output, sizeof(GameByteString), true)) {
        failure = "game output buffer is not writable";
        return false;
    }
    auto* target = reinterpret_cast<GameByteString*>(output);
    GameByteString current{};
    std::memcpy(&current, target, sizeof(current));
    char* const inline_pointer = target->storage.inline_data;
    const bool was_inline = current.data == inline_pointer;
    size_t old_capacity = 15;
    if (was_inline) {
        if (current.size > 15) {
            failure = "invalid inline string size";
            return false;
        }
    } else {
        old_capacity = current.storage.capacity;
        if (!current.data || current.size > old_capacity || old_capacity > kMaxDynamicResourceBytes ||
            !memory_range_accessible(current.data, old_capacity + 1, false)) {
            failure = "invalid game string allocation";
            return false;
        }
    }
    if (!game_malloc || !game_free) {
        failure = "game allocator unavailable";
        return false;
    }
    if (bytes.size() <= 15) {
        char inline_value[16]{};
        if (!bytes.empty()) std::memcpy(inline_value, bytes.data(), bytes.size());
        inline_value[bytes.size()] = '\0';
        if (!was_inline) game_free(current.data);
        std::memcpy(target->storage.inline_data, inline_value, sizeof(inline_value));
        target->size = bytes.size();
        target->data = target->storage.inline_data;
        return true;
    }
    if (bytes.size() > kMaxDynamicResourceBytes) {
        failure = "override exceeds 256 MiB limit";
        return false;
    }
    char* replacement = static_cast<char*>(game_malloc(bytes.size() + 1));
    if (!replacement) {
        failure = "game allocator failed";
        return false;
    }
    std::memcpy(replacement, bytes.data(), bytes.size());
    replacement[bytes.size()] = '\0';
    if (!was_inline) game_free(current.data);
    target->data = replacement;
    target->size = bytes.size();
    target->storage.capacity = bytes.size();
    return true;
}

static bool replace_game_bytes(void** output, const std::vector<char>& bytes, std::string& failure) {
    GameMalloc game_malloc = g_resolved_game_malloc;
    GameFree game_free = g_resolved_game_free;
    if (!game_malloc || !game_free) {
        HMODULE executable = GetModuleHandleW(nullptr);
        if (!executable) {
            failure = "game module base unavailable";
            return false;
        }
        game_malloc = reinterpret_cast<GameMalloc>(resolve_pe_iat_function(executable, "malloc"));
        game_free = reinterpret_cast<GameFree>(resolve_pe_iat_function(executable, "free"));
        if ((!game_malloc || !game_free) && g_game_executable_hash == kSupportedGameSha256) {
            game_malloc = reinterpret_cast<GameMalloc>(reinterpret_cast<uintptr_t>(executable) + kGameMallocRva);
            game_free = reinterpret_cast<GameFree>(reinterpret_cast<uintptr_t>(executable) + kGameFreeRva);
        }
    }
    return replace_game_bytes_with_allocator(output, bytes, failure, game_malloc, game_free);
}

static size_t game_string_size(const void* output) {
    if (!output || !memory_range_accessible(output, sizeof(GameByteString), false)) return 0;
    GameByteString value{};
    std::memcpy(&value, output, sizeof(value));
    if (value.data != reinterpret_cast<const char*>(output) + offsetof(GameByteString, storage)) {
        if (value.storage.capacity < value.size || value.storage.capacity > kMaxDynamicResourceBytes) return 0;
    } else if (value.size > 15) {
        return 0;
    }
    return value.size;
}

static bool read_game_string_view(const void* address, std::string& output) {
    struct GameStringView {
        const char* data;
        size_t size;
    } view{};
    SIZE_T read = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), address, &view, sizeof(view), &read) ||
        read != sizeof(view) || !view.data || view.size == 0 || view.size > 4096) {
        return false;
    }
    output.assign(view.size, '\0');
    return ReadProcessMemory(GetCurrentProcess(), view.data, output.data(), view.size, &read) &&
        read == view.size;
}

static bool resource_relative_path(const std::string& raw, std::wstring& relative) {
    std::wstring path;
    if (!utf8_to_wide(raw, path)) return false;
    std::replace(path.begin(), path.end(), L'/', L'\\');
    if (!g_game_data_prefix.empty() && path.size() >= g_game_data_prefix.size() &&
        CompareStringOrdinal(path.data(), static_cast<int>(g_game_data_prefix.size()),
            g_game_data_prefix.data(), static_cast<int>(g_game_data_prefix.size()), TRUE) == CSTR_EQUAL) {
        path.erase(0, g_game_data_prefix.size());
    } else if (path.size() >= 5 && CompareStringOrdinal(path.data(), 5, L"data\\", 5, TRUE) == CSTR_EQUAL) {
        path.erase(0, 5);
    } else if (path.find(L':') != std::wstring::npos) {
        return false;
    }
    while (path.starts_with(L".\\")) path.erase(0, 2);
    std::replace(path.begin(), path.end(), L'\\', L'/');
    if (!valid_relative_path(path)) return false;
    relative = std::move(path);
    return true;
}

static std::string resource_state(const ActiveResource& resource) {
    if (resource.successes && resource.failures) return "READ_OK_WITH_ERRORS";
    if (resource.successes) return "READ_OK";
    if (resource.failures) return "READ_ERROR";
    return "NOT_ACCESSED";
}

static void refresh_mod_counts_locked() {
    for (ActiveMod& mod : g_mods) {
        mod.confirmed = 0;
        mod.errors = 0;
        mod.pending = 0;
        mod.observed = 0;
    }
    for (const ActiveResource& resource : g_resources) {
        const auto mod = std::find_if(g_mods.begin(), g_mods.end(),
            [&resource](const ActiveMod& item) {
                return item.name == resource.mod && item.id == resource.mod_id;
            });
        if (mod == g_mods.end()) continue;
        if (resource.successes) ++mod->confirmed;
        if (resource.failures) ++mod->errors;
        if (!resource.attempts) ++mod->pending;
        else ++mod->observed;
    }
}

static void record_resource_open(size_t resource_index, bool success, const char* result,
                                 const char* source, size_t bytes, const std::string& detail) {
    g_mod_resource_open_calls.fetch_add(1, std::memory_order_release);
    {
        std::lock_guard<std::mutex> guard(g_state_mutex);
        ActiveResource& resource = g_resources[resource_index];
        ++resource.attempts;
        if (success) ++resource.successes;
        else ++resource.failures;
        resource.state = resource_state(resource);
        refresh_mod_counts_locked();
        append_event_locked(resource, "RESOURCE_OPEN", result, source, bytes, detail);
    }
    g_resource_status_dirty.store(true, std::memory_order_release);
    if (g_resource_status_event) SetEvent(g_resource_status_event);
}

static bool read_game_bytes(void** output, std::vector<char>& bytes_out) {
    if (!output || !memory_range_accessible(output, sizeof(GameByteString), false)) return false;
    auto* target = reinterpret_cast<const GameByteString*>(output);
    GameByteString current{};
    std::memcpy(&current, target, sizeof(current));
    const char* const inline_pointer = target->storage.inline_data;
    const bool is_inline = current.data == inline_pointer;
    if (is_inline) {
        if (current.size > 15) return false;
        bytes_out.assign(current.storage.inline_data, current.storage.inline_data + current.size);
        return true;
    }
    if (!current.data || current.size > current.storage.capacity ||
        current.storage.capacity > kMaxDynamicResourceBytes ||
        !memory_range_accessible(current.data, current.size, false)) {
        return false;
    }
    bytes_out.assign(current.data, current.data + current.size);
    return true;
}

static void note_site_resource_from_output(const std::wstring& relative, void** output) {
    if (relative.size() < 12) return;
    const std::wstring lower = lower_key(relative);
    if (!lower.starts_with(L"sites/") || !lower.ends_with(L".toml")) return;
    if (!output || !memory_range_accessible(output, sizeof(GameByteString), false)) return;
    auto* target = reinterpret_cast<const GameByteString*>(output);
    GameByteString current{};
    std::memcpy(&current, target, sizeof(current));
    const char* const inline_pointer = target->storage.inline_data;
    const bool is_inline = current.data == inline_pointer;
    if (is_inline) {
        if (current.size <= 15) {
            world_hud_note_site_resource(relative, current.storage.inline_data, current.size);
        }
        return;
    }
    if (!current.data || current.size > current.storage.capacity ||
        current.storage.capacity > kMaxDynamicResourceBytes) {
        return;
    }
    const size_t inspect_bytes = std::min<size_t>(current.size, 8192);
    if (inspect_bytes > 0 && memory_range_accessible(current.data, inspect_bytes, false)) {
        world_hud_note_site_resource(relative, current.data, inspect_bytes);
    }
}

static uintptr_t __fastcall resource_open_detour(const void* game_path, void** output) {
    uintptr_t result = g_original_resource_open(game_path, output);
    g_resource_open_calls.fetch_add(1, std::memory_order_release);
    if (!g_mod_data_valid) return result;

    std::string raw;
    std::wstring relative;
    if (!read_game_string_view(game_path, raw) || !resource_relative_path(raw, relative)) return result;
    const auto found = g_resource_index.find(lower_key(relative));
    const bool archive_success = (result & 0xFFu) != 0;

    if (found == g_resource_index.end()) {
        if (g_overlay_mode == "DYNAMIC" && archive_success && script_host_has_matching_hooks(relative)) {
            try {
                std::vector<char> bytes;
                if (read_game_bytes(output, bytes)) {
                    const ScriptTransformResult script_res = apply_resource_scripts(relative, bytes);
                    if (script_res.modified) {
                        std::string replace_failure;
                        if (replace_game_bytes(output, bytes, replace_failure)) {
                            std::string path_utf8;
                            std::string mod_id_utf8;
                            wide_to_utf8(relative, path_utf8);
                            wide_to_utf8(script_res.last_mod_id, mod_id_utf8);
                            emit_lua_log("INFO", mod_id_utf8,
                                         "Patched data.pack resource: " + path_utf8 + " (" +
                                         std::to_string(script_res.hooks_modified) + " hook(s), " +
                                         std::to_string(bytes.size()) + " bytes)");
                        } else {
                            std::string mod_id_utf8;
                            wide_to_utf8(script_res.last_mod_id, mod_id_utf8);
                            emit_lua_log("WARN", mod_id_utf8,
                                         "Lua patch rejected by allocator: " + replace_failure);
                        }
                    }
                }
            } catch (...) {
                std::string path_utf8;
                wide_to_utf8(relative, path_utf8);
                emit_lua_log("ERROR", "lua", "Exception applying Lua patch for " + path_utf8);
            }
        }
        if (archive_success) {
            note_site_resource_from_output(relative, output);
        }
        return result;
    }

    bool final_success = archive_success;
    const char* event_result = archive_success ? "READ_OK" : "READ_ERROR";
    const char* event_source = archive_success ? "PACK" : "NONE";
    size_t event_bytes = archive_success ? game_string_size(output) : 0;
    std::string event_detail;
    bool override_applied = false;

    if (g_overlay_mode == "DYNAMIC") {
        try {
            const ActiveResource& resource = g_resources[found->second];
            std::vector<char> replacement;
            std::string failure;
            if (read_dynamic_override(resource, replacement, failure)) {
                const ScriptTransformResult script_res = apply_resource_scripts(resource.path, replacement);
                std::string replace_failure;
                if (replace_game_bytes(output, replacement, replace_failure)) {
                    result = 1;
                    final_success = true;
                    event_result = "OVERRIDDEN";
                    event_source = "MOD";
                    event_bytes = replacement.size();
                    override_applied = true;
                    if (script_res.modified) {
                        event_detail = "patched by " + std::to_string(script_res.hooks_modified) + " Lua hook(s)";
                    } else if (!script_res.error.empty()) {
                        event_detail = "script error: " + script_res.error;
                    }
                } else {
                    event_detail = "override rejected: " + replace_failure;
                }
            } else {
                event_detail = std::move(failure);
            }
        } catch (...) {
            event_detail = "exception applying override";
        }
        if (!override_applied) {
            if (archive_success) {
                event_result = "FALLBACK";
                event_source = "PACK_FALLBACK";
            } else {
                final_success = false;
                event_result = "READ_ERROR";
                event_source = "NONE";
                event_bytes = 0;
            }
        }
    }
    if (final_success) {
        note_site_resource_from_output(relative, output);
    }
    record_resource_open(found->second, final_success, event_result, event_source,
                         event_bytes, event_detail);
    return result;
}

bool install_resource_api() {
    std::wstring executable(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (!length || length >= executable.size()) {
        g_resource_api_state = "HOOK_FAILED";
        log_line("ERROR", "failed to resolve executable path");
        return false;
    }
    executable.resize(length);
    if (!sha256_file(executable, g_game_executable_hash)) {
        g_resource_api_state = "UNSUPPORTED_BUILD";
        log_line("WARN", "failed to hash game executable");
        return false;
    }

    HMODULE module = GetModuleHandleW(nullptr);
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    if (!module || !base) {
        g_resource_api_state = "HOOK_FAILED";
        log_line("ERROR", "failed to resolve main module handle");
        return false;
    }

    // Resolve allocator from PE IAT first (build-independent), with verified-hash thunk fallback.
    g_resolved_game_malloc = reinterpret_cast<GameMalloc>(resolve_pe_iat_function(module, "malloc"));
    g_resolved_game_free = reinterpret_cast<GameFree>(resolve_pe_iat_function(module, "free"));
    if ((!g_resolved_game_malloc || !g_resolved_game_free) &&
        g_game_executable_hash == kSupportedGameSha256) {
        g_resolved_game_malloc = reinterpret_cast<GameMalloc>(base + kGameMallocRva);
        g_resolved_game_free = reinterpret_cast<GameFree>(base + kGameFreeRva);
    }
    if (!g_resolved_game_malloc || !g_resolved_game_free) {
        g_resource_api_state = "UNSUPPORTED_BUILD";
        log_line("WARN", "unsupported game build: could not resolve malloc/free from PE IAT (sha256=%s)",
                 g_game_executable_hash.c_str());
        return false;
    }

    uintptr_t resolved_rva = 0;
    if (g_game_executable_hash == kSupportedGameSha256) {
        resolved_rva = kResourceOpenRva;
        g_resource_resolve_method = "verified-hash";
    } else {
        size_t match_count = 0;
        const char* pattern = is_supported_full_game_hash(g_game_executable_hash)
            ? kFullGameResourceOpenAobPattern : kResourceOpenAobPattern;
        if (!scan_module_text_unique(module, pattern, resolved_rva, &match_count)) {
            g_resource_api_state = "UNSUPPORTED_BUILD";
            log_line("WARN", "unsupported game build (sha256=%s, aob_matches=%zu)",
                     g_game_executable_hash.c_str(), match_count);
            return false;
        }
        g_resource_resolve_method = "aob-scan";
    }

    void* target = reinterpret_cast<void*>(base + resolved_rva);
    MH_STATUS status = MH_Initialize();
    if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED) {
        g_resource_api_state = "HOOK_FAILED";
        log_line("ERROR", "MinHook init failed (%d)", static_cast<int>(status));
        return false;
    }
    status = MH_CreateHook(target, reinterpret_cast<void*>(&resource_open_detour),
        reinterpret_cast<void**>(&g_original_resource_open));
    if (status != MH_OK) {
        g_resource_api_state = "HOOK_FAILED";
        log_line("ERROR", "resource hook create failed (%d)", static_cast<int>(status));
        return false;
    }
    status = MH_EnableHook(target);
    if (status != MH_OK) {
        MH_RemoveHook(target);
        g_resource_api_state = "HOOK_FAILED";
        log_line("ERROR", "resource hook enable failed (%d)", static_cast<int>(status));
        return false;
    }
    g_resource_api_state = "ACTIVE";
    log_line("INFO", "resource hook active (RVA=0x%08llX, method=%s, allocator=IAT)",
             static_cast<unsigned long long>(resolved_rva), g_resource_resolve_method.c_str());
    return true;
}

std::wstring resource_api_status_path() {
    const std::wstring base = g_runtime_directory.empty() ? g_module_directory : g_runtime_directory;
    return base + L"\\resource-api." + std::to_wstring(GetCurrentProcessId()) + L".tsv";
}

bool write_resource_api_status() {
    const unsigned long long mod_calls = g_mod_resource_open_calls.load(std::memory_order_acquire);
    unsigned long long hook_calls = g_resource_open_calls.load(std::memory_order_acquire);
    if (hook_calls < mod_calls) hook_calls = mod_calls;
    std::string payload = std::string(g_native_menu_requested ? kMenuResourceApiMagic : kResourceApiMagic) +
        "\nSESSION\t" + g_session_id +
        "\nPID\t" + std::to_string(GetCurrentProcessId()) + "\nSTATE\t" + g_resource_api_state +
        "\nARCHIVE\t" + g_archive_hash + "\nGAME\t" + g_game_executable_hash +
        "\nHOOK_CALLS\t" + std::to_string(hook_calls) +
        "\nMOD_RESOURCE_CALLS\t" + std::to_string(mod_calls) +
        "\nPARSER_HOOK\t" + g_parser_hook_state + "\nMODE\t" + g_overlay_mode + "\n";
    if (g_native_menu_requested) {
        const auto presses = g_mod_list_presses.load();
        const char* state = "UNAVAILABLE";
        if (g_native_menu_active.load()) state = "ACTIVE";
        else if (g_resource_api_state == "UNSUPPORTED_BUILD") state = "UNSUPPORTED_BUILD";
        payload += std::string("NATIVE_MENU\t") + kModListAction + "\t" + state +
            "\t" + std::to_string(presses) + "\n";
    }

    std::vector<RuntimeCounts> mod_counts(g_mods.size());
    RuntimeCounts summary;
    {
        std::lock_guard<std::mutex> guard(g_state_mutex);
        payload += "EVENTS_DROPPED\t" + std::to_string(g_events_dropped) + "\n";
        for (const ActiveResource& resource : g_resources) {
            const auto mod = std::find_if(g_mods.begin(), g_mods.end(),
                [&resource](const ActiveMod& item) {
                    return item.name == resource.mod && item.id == resource.mod_id;
                });
            if (mod == g_mods.end()) continue;
            RuntimeCounts& counts = mod_counts[static_cast<size_t>(mod - g_mods.begin())];
            ++counts.total;
            if (resource.successes) ++counts.confirmed;
            if (resource.failures) ++counts.errors;
            if (!resource.attempts) ++counts.pending;
            if (resource.attempts) ++counts.observed;
            ++summary.total;
            if (resource.successes) ++summary.confirmed;
            if (resource.failures) ++summary.errors;
            if (!resource.attempts) ++summary.pending;
            if (resource.attempts) ++summary.observed;
        }
        payload += "SUMMARY\t" + std::to_string(summary.confirmed) + "\t" +
            std::to_string(summary.errors) + "\t" + std::to_string(summary.pending) + "\t" +
            std::to_string(summary.observed) + "\t" +
            std::to_string(summary.total) + "\t0\n";
        for (size_t index = 0; index < g_mods.size(); ++index) {
            const ActiveMod& mod = g_mods[index];
            const RuntimeCounts& counts = mod_counts[index];
            std::string id;
            std::string name;
            if (!wide_to_utf8(mod.id, id) || !wide_to_utf8(mod.name, name)) return false;
            payload += "MOD\t" + encode_hex(id) + "\t" + encode_hex(name) + "\t" +
                std::to_string(counts.confirmed) + "\t" + std::to_string(counts.errors) + "\t" +
                std::to_string(counts.pending) + "\t" + std::to_string(counts.observed) + "\t" +
                std::to_string(counts.total) + "\n";
        }
        for (const ActiveResource& resource : g_resources) {
            std::string path;
            std::string id;
            std::string name;
            if (!wide_to_utf8(resource.path, path) || !wide_to_utf8(resource.mod_id, id) ||
                !wide_to_utf8(resource.mod, name)) return false;
            payload += "FILE\t" + encode_hex(path) + "\t" + encode_hex(id) + "\t" +
                encode_hex(name) + "\t" + resource.sha256 + "\t" + resource.state + "\t" +
                std::to_string(resource.attempts) + "\t" + std::to_string(resource.successes) + "\t" +
                std::to_string(resource.failures) + "\n";
        }
        for (const ParserDiagnostic& diagnostic : g_parser_diagnostics) {
            std::string path;
            std::string id;
            std::string name;
            if (!wide_to_utf8(diagnostic.path, path) || !wide_to_utf8(diagnostic.mod_id, id) ||
                !wide_to_utf8(diagnostic.mod, name)) return false;
            payload += "PARSER_ERROR\t" + encode_hex(path) + "\t" + encode_hex(id) + "\t" +
                encode_hex(name) + "\t" + encode_hex(diagnostic.message) + "\t" +
                std::to_string(diagnostic.occurrences) + "\n";
        }
        for (const RuntimeEvent& event : g_api_events) {
            std::string path;
            std::string id;
            std::string name;
            if (!wide_to_utf8(event.path, path) || !wide_to_utf8(event.mod_id, id) ||
                !wide_to_utf8(event.mod, name)) return false;
            payload += "EVENT\t" + std::to_string(event.sequence) + "\t" +
                std::to_string(event.elapsed_ms) + "\t" + event.type + "\t" +
                encode_hex(path) + "\t" + encode_hex(id) + "\t" + encode_hex(name) + "\t" +
                event.result + "\t" + event.source + "\t" + std::to_string(event.bytes) + "\t" +
                encode_hex(event.detail) + "\n";
        }
    }

    const std::wstring destination = resource_api_status_path();
    const std::wstring temporary = destination + L".tmp";
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const BOOL ok = WriteFile(file, payload.data(), static_cast<DWORD>(payload.size()), &written, nullptr) &&
        written == payload.size() && FlushFileBuffers(file);
    CloseHandle(file);
    if (!ok || !MoveFileExW(temporary.c_str(), destination.c_str(),
                            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temporary.c_str());
        return false;
    }
    return true;
}

DWORD WINAPI resource_status_writer_thread(void*) {
    unsigned long long last_published_calls = static_cast<unsigned long long>(-1);
    while (true) {
        if (g_resource_status_event) WaitForSingleObject(g_resource_status_event, 500);
        else Sleep(500);
        const unsigned long long calls = g_resource_open_calls.load(std::memory_order_relaxed);
        const bool dirty = g_resource_status_dirty.exchange(false, std::memory_order_relaxed);
        if (dirty || calls != last_published_calls) {
            if (!write_resource_api_status()) {
                log_line("WARN", "failed to write status file");
            }
            last_published_calls = calls;
        }
    }
    return 0;
}

bool read_resource_api_status() {
    const std::wstring directory = g_runtime_directory.empty() ? module_directory() : g_runtime_directory;
    if (directory.empty()) return false;
    std::string contents;
    const std::wstring status_name = L"\\resource-api." +
        std::to_wstring(GetCurrentProcessId()) + L".tsv";
    if (!read_file(directory + status_name, contents)) return false;

    std::vector<std::string> lines;
    size_t start = 0;
    while (start < contents.size()) {
        size_t end = contents.find('\n', start);
        if (end == std::string::npos) end = contents.size();
        std::string line = contents.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(std::move(line));
        start = end + 1;
    }
    if (lines.empty() || lines.front() != (g_native_menu_requested ? kMenuResourceApiMagic : kResourceApiMagic)) return false;

    std::string state;
    std::string parser_hook_state;
    std::string mode;
    std::string session_id;
    std::string archive_hash;
    std::string game_hash;
    unsigned int status_pid = 0;
    unsigned long long events_dropped = 0;
    unsigned long long previous_event_sequence = 0;
    unsigned long long hook_calls = 0;
    unsigned long long mod_resource_calls = 0;
    unsigned int event_count = 0;
    RuntimeCounts summary;
    unsigned int session_errors = 0;
    bool have_session = false;
    bool have_pid = false;
    bool have_state = false;
    bool have_archive = false;
    bool have_game = false;
    bool have_calls = false;
    bool have_mod_resource_calls = false;
    bool have_summary = false;
    bool have_parser_hook = false;
    bool have_mode = false;
    bool have_events_dropped = false;
    bool have_native_menu = false;
    bool menu_active = false;
    std::vector<RuntimeCounts> parsed_mods(g_mods.size());
    std::vector<bool> seen_mods(g_mods.size(), false);
    std::vector<std::string> resource_states(g_resources.size());
    std::vector<unsigned int> attempts(g_resources.size(), 0);
    std::vector<unsigned int> successes(g_resources.size(), 0);
    std::vector<unsigned int> failures(g_resources.size(), 0);
    std::vector<bool> seen_resources(g_resources.size(), false);
    std::vector<unsigned int> parser_errors_by_resource(g_resources.size(), 0);
    std::vector<unsigned int> parser_errors_by_mod(g_mods.size(), 0);
    std::set<std::string> seen_parser_errors;

    for (size_t index = 1; index < lines.size(); ++index) {
        if (lines[index].empty()) continue;
        const std::vector<std::string> fields = split_fields(lines[index]);
        if (fields[0] == "SESSION") {
            if (fields.size() != 2 || have_session || !valid_hex(fields[1], 32)) return false;
            session_id = fields[1];
            have_session = true;
        } else if (fields[0] == "PID") {
            if (fields.size() != 2 || have_pid || !parse_u32(fields[1], status_pid) || status_pid == 0) return false;
            have_pid = true;
        } else if (fields[0] == "STATE") {
            if (fields.size() != 2 || have_state) return false;
            state = fields[1];
            if (state != "ACTIVE" && state != "UNSUPPORTED_BUILD" && state != "HOOK_FAILED") return false;
            have_state = true;
        } else if (fields[0] == "ARCHIVE") {
            if (fields.size() != 2 || have_archive || !valid_hex(fields[1], 64)) return false;
            archive_hash = fields[1];
            have_archive = true;
        } else if (fields[0] == "GAME") {
            if (fields.size() != 2 || have_game || (!fields[1].empty() && !valid_hex(fields[1], 64))) return false;
            game_hash = fields[1];
            have_game = true;
        } else if (fields[0] == "HOOK_CALLS") {
            if (fields.size() != 2 || have_calls || !parse_u64(fields[1], hook_calls)) return false;
            have_calls = true;
        } else if (fields[0] == "MOD_RESOURCE_CALLS") {
            if (fields.size() != 2 || have_mod_resource_calls || !parse_u64(fields[1], mod_resource_calls)) return false;
            have_mod_resource_calls = true;
        } else if (fields[0] == "PARSER_HOOK") {
            if (fields.size() != 2 || have_parser_hook) return false;
            parser_hook_state = fields[1];
            if (parser_hook_state != "ACTIVE" && parser_hook_state != "HOOK_FAILED" &&
                parser_hook_state != "UNSUPPORTED_BUILD" && parser_hook_state != "NOT_INSTALLED" &&
                parser_hook_state != "NOT_MONITORED") return false;
            have_parser_hook = true;
        } else if (fields[0] == "MODE") {
            if (fields.size() != 2 || have_mode ||
                (fields[1] != "ARCHIVE" && fields[1] != "DYNAMIC") || fields[1] != g_overlay_mode) return false;
            mode = fields[1];
            have_mode = true;
        } else if (fields[0] == "NATIVE_MENU") {
            unsigned long long presses = 0;
            if (!g_native_menu_requested || have_native_menu || fields.size() != 4 ||
                fields[1] != kModListAction ||
                (fields[2] != "ACTIVE" && fields[2] != "UNAVAILABLE" && fields[2] != "UNSUPPORTED_BUILD") ||
                !parse_u64(fields[3], presses) || (presses && fields[2] != "ACTIVE")) return false;
            have_native_menu = true;
            menu_active = fields[2] == "ACTIVE";
        } else if (fields[0] == "SUMMARY") {
            if (fields.size() != 7 || have_summary ||
                !parse_count(fields[1], summary.confirmed) ||
                !parse_count(fields[2], summary.errors) ||
                !parse_count(fields[3], summary.pending) ||
                !parse_count(fields[4], summary.observed) ||
                !parse_count(fields[5], summary.total) ||
                !parse_count(fields[6], session_errors)) return false;
            have_summary = true;
        } else if (fields[0] == "EVENTS_DROPPED") {
            if (fields.size() != 2 || have_events_dropped || !parse_u64(fields[1], events_dropped)) return false;
            have_events_dropped = true;
        } else if (fields[0] == "MOD") {
            if (fields.size() != 8) return false;
            std::string decoded_id;
            std::string decoded_name;
            std::wstring id;
            std::wstring name;
            if (!decode_hex(fields[1], decoded_id) || !utf8_to_wide(decoded_id, id) || id.empty() ||
                !decode_hex(fields[2], decoded_name) || !utf8_to_wide(decoded_name, name) || name.empty()) return false;
            const auto found = std::find_if(g_mods.begin(), g_mods.end(),
                [&name, &id](const ActiveMod& mod) { return mod.name == name && mod.id == id; });
            if (found == g_mods.end()) return false;
            const size_t mod_index = static_cast<size_t>(found - g_mods.begin());
            RuntimeCounts& row = parsed_mods[mod_index];
            if (seen_mods[mod_index] ||
                !parse_count(fields[3], row.confirmed) ||
                !parse_count(fields[4], row.errors) ||
                !parse_count(fields[5], row.pending) ||
                !parse_count(fields[6], row.observed) ||
                !parse_count(fields[7], row.total) || row.total != g_mods[mod_index].overrides) return false;
            seen_mods[mod_index] = true;
        } else if (fields[0] == "FILE") {
            if (fields.size() != 9 || !valid_hex(fields[4], 64)) return false;
            std::string decoded_path;
            std::string decoded_id;
            std::string decoded_name;
            std::wstring path;
            std::wstring id;
            std::wstring mod;
            if (!decode_hex(fields[1], decoded_path) || !utf8_to_wide(decoded_path, path) ||
                !decode_hex(fields[2], decoded_id) || !utf8_to_wide(decoded_id, id) ||
                !decode_hex(fields[3], decoded_name) || !utf8_to_wide(decoded_name, mod)) return false;
            const auto found = std::find_if(g_resources.begin(), g_resources.end(),
                [&path, &id, &mod, &fields](const ActiveResource& resource) {
                    return resource.path == path && resource.mod_id == id &&
                        resource.mod == mod && resource.sha256 == fields[4];
                });
            if (found == g_resources.end()) return false;
            const size_t resource_index = static_cast<size_t>(found - g_resources.begin());
            if (seen_resources[resource_index] ||
                (fields[5] != "NOT_ACCESSED" && fields[5] != "READ_OK" &&
                 fields[5] != "READ_ERROR" && fields[5] != "READ_OK_WITH_ERRORS") ||
                !parse_count(fields[6], attempts[resource_index]) ||
                !parse_count(fields[7], successes[resource_index]) ||
                !parse_count(fields[8], failures[resource_index]) ||
                attempts[resource_index] != successes[resource_index] + failures[resource_index]) return false;
            const std::string expected_state = attempts[resource_index] == 0 ? "NOT_ACCESSED" :
                successes[resource_index] && failures[resource_index] ? "READ_OK_WITH_ERRORS" :
                successes[resource_index] ? "READ_OK" : "READ_ERROR";
            if (fields[5] != expected_state) return false;
            seen_resources[resource_index] = true;
            resource_states[resource_index] = fields[5];
        } else if (fields[0] == "PARSER_ERROR") {
            if (fields.size() != 6) return false;
            std::string decoded_path;
            std::string decoded_id;
            std::string decoded_name;
            std::string decoded_message;
            std::wstring path;
            std::wstring id;
            std::wstring mod;
            unsigned int occurrences = 0;
            if (!decode_hex(fields[1], decoded_path) || !utf8_to_wide(decoded_path, path) ||
                !decode_hex(fields[2], decoded_id) || !utf8_to_wide(decoded_id, id) ||
                !decode_hex(fields[3], decoded_name) || !utf8_to_wide(decoded_name, mod) ||
                !decode_hex(fields[4], decoded_message) || decoded_message.empty() ||
                decoded_message.size() > 4096 || !parse_count(fields[5], occurrences) || occurrences == 0 ||
                !valid_relative_path(path)) return false;
            const std::string event_key = fields[1] + "\t" + fields[4];
            if (!seen_parser_errors.insert(event_key).second) return false;
            const auto found = std::find_if(g_resources.begin(), g_resources.end(),
                [&path, &id, &mod](const ActiveResource& resource) {
                    return resource.path == path && resource.mod_id == id && resource.mod == mod;
                });
            if (found == g_resources.end()) return false;
            const size_t resource_index = static_cast<size_t>(found - g_resources.begin());
            const auto owner = std::find_if(g_mods.begin(), g_mods.end(),
                [&id, &mod](const ActiveMod& item) { return item.id == id && item.name == mod; });
            if (owner == g_mods.end()) return false;
            const size_t mod_index = static_cast<size_t>(owner - g_mods.begin());
            if (parser_errors_by_resource[resource_index] > 1'000'000 - occurrences ||
                parser_errors_by_mod[mod_index] > 1'000'000 - occurrences) return false;
            parser_errors_by_resource[resource_index] += occurrences;
            parser_errors_by_mod[mod_index] += occurrences;
        } else if (fields[0] == "EVENT") {
            if (fields.size() != 11 || event_count >= kMaxApiEvents) return false;
            unsigned long long sequence = 0;
            unsigned long long elapsed_ms = 0;
            unsigned long long bytes = 0;
            std::string decoded_path;
            std::string decoded_id;
            std::string decoded_name;
            std::string decoded_detail;
            std::wstring path;
            std::wstring id;
            std::wstring name;
            if (!parse_u64(fields[1], sequence) || sequence == 0 || sequence <= previous_event_sequence ||
                !parse_u64(fields[2], elapsed_ms) || !parse_u64(fields[9], bytes) ||
                bytes > static_cast<unsigned long long>(std::numeric_limits<size_t>::max()) ||
                !decode_hex(fields[4], decoded_path) || !utf8_to_wide(decoded_path, path) ||
                !valid_relative_path(path) || !decode_hex(fields[5], decoded_id) ||
                !utf8_to_wide(decoded_id, id) || id.empty() || !decode_hex(fields[6], decoded_name) ||
                !utf8_to_wide(decoded_name, name) || name.empty() ||
                !decode_hex(fields[10], decoded_detail) || decoded_detail.size() > 4096) return false;
            const bool resource_open_event = fields[3] == "RESOURCE_OPEN" &&
                ((fields[7] == "OVERRIDDEN" && fields[8] == "MOD") ||
                 (fields[7] == "FALLBACK" && fields[8] == "PACK_FALLBACK") ||
                 (fields[7] == "READ_OK" && fields[8] == "PACK") ||
                 (fields[7] == "READ_ERROR" && fields[8] == "NONE"));
            const bool parser_error_event = fields[3] == "PARSER_ERROR" &&
                fields[7] == "ERROR" && fields[8] == "GAME" && bytes == 0 && !decoded_detail.empty();
            if (!resource_open_event && !parser_error_event) return false;
            const auto found = std::find_if(g_resources.begin(), g_resources.end(),
                [&path, &id, &name](const ActiveResource& resource) {
                    return resource.path == path && resource.mod_id == id && resource.mod == name;
                });
            if (found == g_resources.end()) return false;
            previous_event_sequence = sequence;
            ++event_count;
        } else {
            return false;
        }
    }

    if (!have_session || session_id != g_session_id || !have_pid ||
        status_pid != GetCurrentProcessId() || !have_state || !have_archive ||
        archive_hash != g_archive_hash || !have_game || !have_calls || !have_mod_resource_calls ||
        !have_summary || !have_parser_hook || !have_mode || mode != g_overlay_mode ||
        !have_events_dropped || have_native_menu != g_native_menu_requested ||
        (menu_active && state != "ACTIVE")) return false;
    if (std::any_of(parser_errors_by_resource.begin(), parser_errors_by_resource.end(),
            [](unsigned int count) { return count != 0; }) && parser_hook_state != "ACTIVE") return false;

    std::vector<RuntimeCounts> derived(g_mods.size());
    for (size_t index = 0; index < g_resources.size(); ++index) {
        if (!seen_resources[index]) return false;
        const auto found = std::find_if(g_mods.begin(), g_mods.end(),
            [&resource = g_resources[index]](const ActiveMod& mod) {
                return mod.name == resource.mod && mod.id == resource.mod_id;
            });
        if (found == g_mods.end()) return false;
        RuntimeCounts& counts = derived[static_cast<size_t>(found - g_mods.begin())];
        ++counts.total;
        if (successes[index]) ++counts.confirmed;
        if (failures[index]) ++counts.errors;
        if (!attempts[index]) ++counts.pending;
        if (attempts[index]) ++counts.observed;
    }

    unsigned int confirmed = 0, errors = 0, pending = 0, observed = 0, total = 0, parser_error_total = 0;
    for (size_t index = 0; index < g_mods.size(); ++index) {
        const RuntimeCounts& row = parsed_mods[index];
        const RuntimeCounts& actual = derived[index];
        if (!seen_mods[index] || row.confirmed != actual.confirmed || row.errors != actual.errors ||
            row.pending != actual.pending || row.observed != actual.observed || row.total != actual.total) return false;
        confirmed += actual.confirmed;
        errors += actual.errors;
        pending += actual.pending;
        observed += actual.observed;
        total += actual.total;
        parser_error_total += parser_errors_by_mod[index];
    }
    if (confirmed != summary.confirmed || errors != summary.errors || pending != summary.pending ||
        observed != summary.observed || total != summary.total || session_errors != 0) return false;

    std::lock_guard<std::mutex> guard(g_state_mutex);
    bool changed = !g_runtime_status_valid || g_runtime_state != state ||
        g_runtime_counts.confirmed != summary.confirmed || g_runtime_counts.errors != summary.errors ||
        g_runtime_counts.pending != summary.pending || g_runtime_counts.observed != summary.observed ||
        g_runtime_counts.total != summary.total || g_runtime_hook_calls != hook_calls ||
        g_runtime_mod_resource_calls != mod_resource_calls;
    for (size_t index = 0; index < g_mods.size(); ++index) {
        changed = changed || g_mods[index].confirmed != derived[index].confirmed ||
            g_mods[index].errors != derived[index].errors || g_mods[index].pending != derived[index].pending ||
            g_mods[index].observed != derived[index].observed ||
            g_mods[index].parser_errors != parser_errors_by_mod[index];
        g_mods[index].confirmed = derived[index].confirmed;
        g_mods[index].errors = derived[index].errors;
        g_mods[index].pending = derived[index].pending;
        g_mods[index].observed = derived[index].observed;
        g_mods[index].parser_errors = parser_errors_by_mod[index];
    }
    for (size_t index = 0; index < g_resources.size(); ++index) {
        changed = changed || g_resources[index].state != resource_states[index] ||
            g_resources[index].attempts != attempts[index] || g_resources[index].successes != successes[index] ||
            g_resources[index].failures != failures[index] ||
            g_resources[index].parser_errors != parser_errors_by_resource[index];
        g_resources[index].state = std::move(resource_states[index]);
        g_resources[index].attempts = attempts[index];
        g_resources[index].successes = successes[index];
        g_resources[index].failures = failures[index];
        g_resources[index].parser_errors = parser_errors_by_resource[index];
    }
    g_runtime_state = std::move(state);
    changed = changed || g_runtime_parser_hook_state != parser_hook_state ||
        g_runtime_parser_errors != parser_error_total;
    g_runtime_parser_hook_state = std::move(parser_hook_state);
    g_runtime_parser_errors = parser_error_total;
    g_runtime_counts = summary;
    g_runtime_hook_calls = hook_calls;
    g_runtime_mod_resource_calls = mod_resource_calls;
    g_runtime_status_valid = true;
    return changed;
}

} // namespace dt_hook
