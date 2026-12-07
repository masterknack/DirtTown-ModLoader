#include "state.hpp"

namespace dt_hook {

HMODULE g_module = nullptr;
std::wstring g_log_path;
std::wstring g_module_directory;
std::wstring g_runtime_directory;
std::wstring g_game_data_prefix;
std::wstring g_mods_root;
std::wstring g_mods_root_final;
std::wstring g_zip_mods_root;
std::wstring g_zip_mods_root_final;

bool resolve_dynamic_source_root(const std::wstring& source_relative,
                                 const std::wstring*& base_root_out,
                                 const std::wstring*& final_root_out,
                                 std::wstring& sub_relative_out) {
    if (source_relative.size() > 5 && source_relative.compare(0, 5, L"@zip/") == 0) {
        if (g_zip_mods_root.empty() || g_zip_mods_root_final.empty()) return false;
        base_root_out = &g_zip_mods_root;
        final_root_out = &g_zip_mods_root_final;
        sub_relative_out = source_relative.substr(5);
        return !sub_relative_out.empty();
    }
    if (g_mods_root.empty() || g_mods_root_final.empty()) return false;
    base_root_out = &g_mods_root;
    final_root_out = &g_mods_root_final;
    sub_relative_out = source_relative;
    return !sub_relative_out.empty();
}
std::string g_session_id;
std::string g_archive_hash;
std::string g_overlay_mode = "ARCHIVE";
std::string g_draft_overlay_mode = "ARCHIVE";
bool g_debug_mode = false;
bool g_draft_debug_mode = false;
bool g_saved_debug_mode = false;
bool g_telemetry_enabled = false;
bool g_telemetry_blocked = false;
std::string g_onboarding_mode;
std::string g_onboarding_version;
std::vector<std::string> g_onboarding_bullets;
std::vector<ActiveMod> g_mods;
std::vector<ActiveResource> g_resources;
std::vector<ActiveScript> g_scripts;
bool g_has_catalog = false;
std::wstring g_profile_name;
std::wstring g_draft_profile_name;
std::vector<AvailableProfile> g_available_profiles;
std::vector<CatalogMod> g_initial_catalog;
std::vector<CatalogMod> g_draft_catalog;
std::vector<CatalogMod> g_saved_catalog;
std::string g_saved_overlay_mode = "ARCHIVE";
std::wstring g_saved_profile_name;
std::set<std::wstring> g_expanded_mods;
std::vector<ParserDiagnostic> g_parser_diagnostics;
std::deque<RuntimeEvent> g_api_events;
unsigned long long g_next_event_sequence = 0;
unsigned long long g_events_dropped = 0;
ULONGLONG g_process_start_tick = 0;
std::unordered_map<std::wstring, size_t> g_resource_index;
std::mutex g_state_mutex;
bool g_mod_data_valid = false;
bool g_panel_open = false;
bool g_native_menu_requested = false;
std::atomic<bool> g_native_menu_active{false};
std::atomic<bool> g_frame_hook_active{false};
std::atomic<bool> g_in_game_ui_active{false};
std::atomic<bool> g_tick_hook_active{false};
std::atomic<bool> g_input_api_active{false};
std::atomic<bool> g_cursor_hook_active{false};
std::atomic<bool> g_world_api_active{false};
std::atomic<bool> g_camera_api_active{false};
std::atomic<bool> g_map_api_active{false};
std::atomic<bool> g_map_circle_textured_active{false};
std::atomic<bool> g_native_hud_api_active{false};
std::atomic<bool> g_vehicle_api_active{false};
std::atomic<bool> g_game_features_active{false};
std::atomic<bool> g_weather_control_active{false};
std::atomic<bool> g_env_control_active{false};
std::atomic<bool> g_ui_cursor_mode{false};
std::atomic<unsigned long long> g_mod_list_presses{0};
int g_panel_tab = 0;
int g_status_filter = 0;
bool g_saved_pending_restart = false;
bool g_request_native_quit = false;
std::string g_manage_notice;
uint32_t g_manage_notice_color = 0;
float g_cached_button_row_h = 0.0f;
bool g_runtime_status_valid = false;
std::string g_resource_api_state = "INITIALIZING";
std::string g_runtime_state = "INITIALIZING";
std::string g_runtime_parser_hook_state = "NOT_MONITORED";
unsigned int g_runtime_parser_errors = 0;
RuntimeCounts g_runtime_counts;
unsigned long long g_runtime_hook_calls = 0;
unsigned long long g_runtime_mod_resource_calls = 0;
std::string g_game_executable_hash;
std::string g_parser_hook_state = "NOT_INSTALLED";
std::atomic<unsigned long long> g_resource_open_calls{0};
std::atomic<unsigned long long> g_mod_resource_open_calls{0};
std::atomic<bool> g_resource_status_dirty{false};
HANDLE g_resource_status_event = nullptr;
ResourceOpenFunction g_original_resource_open = nullptr;
GameMalloc g_resolved_game_malloc = nullptr;
GameFree g_resolved_game_free = nullptr;
std::string g_resource_resolve_method = "none";
UcrtCommonVfprintfFunction g_original_common_vfprintf = nullptr;

void log_line(const char* level, const char* format, ...) {
    char message[512]{};
    va_list args;
    va_start(args, format);
    const int length = _vsnprintf_s(message, sizeof(message), _TRUNCATE, format, args);
    va_end(args);
    if (length < 0) return;

    SYSTEMTIME now{};
    GetLocalTime(&now);
    char line[700]{};
    const int line_length = _snprintf_s(line, sizeof(line), _TRUNCATE,
        "%02u:%02u:%02u [%s] dt_hook: %s\r\n",
        now.wHour, now.wMinute, now.wSecond, level, message);
    if (line_length < 0) return;
    OutputDebugStringA(line);

    bool wrote_stream = false;
    if (!g_runtime_directory.empty() && !g_session_id.empty()) {
        const char* stream_level = "DEBUG";
        if (level && std::strcmp(level, "ERROR") == 0) stream_level = "ERROR";
        else if (level && std::strcmp(level, "WARN") == 0) stream_level = "WARN";
        emit_lua_log(stream_level, "dt_hook", message);
        wrote_stream = true;
    }

    if (!wrote_stream && !g_log_path.empty()) {
        HANDLE file = CreateFileW(g_log_path.c_str(), FILE_APPEND_DATA,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(file, line, static_cast<DWORD>(line_length), &written, nullptr);
            CloseHandle(file);
        }
    }
}

namespace {

struct LuaLogBucket {
    double tokens = 32.0;
    ULONGLONG last_refill_ms = 0;
    ULONGLONG last_warn_ms = 0;
    unsigned int suppressed = 0;
};

constexpr double kLuaLogBurst = 32.0;
constexpr double kLuaLogRatePerSec = 10.0;
constexpr ULONGLONG kLuaLogWarnCooldownMs = 5000;
constexpr size_t kLuaLogMaxSessionBytes = 512 * 1024;
constexpr size_t kLuaLogMaxModIdChars = 64;
constexpr size_t kLuaLogMaxMessageChars = 1024;

std::mutex g_lua_log_mutex;
std::unordered_map<std::string, LuaLogBucket> g_lua_log_buckets;
size_t g_lua_log_bytes_written = 0;
bool g_lua_log_cap_warned = false;

std::string sanitize_lua_log_text(const std::string& input, size_t max_chars) {
    std::string out;
    out.reserve(std::min(input.size(), max_chars));
    for (unsigned char ch : input) {
        if (out.size() >= max_chars) break;
        if (ch == '\r' || ch == '\n' || ch == '\t') {
            out.push_back(' ');
        } else if (ch >= 0x20) {
            out.push_back(static_cast<char>(ch));
        }
    }
    return out;
}

bool append_lua_log_row_locked(const char* level, const std::string& mod_id, const std::string& message) {
    if (g_runtime_directory.empty() || g_session_id.empty()) return false;
    const std::string row = g_session_id + "\t" + level + "\t" +
        encode_hex(mod_id) + "\t" + encode_hex(message) + "\n";
    if (g_lua_log_bytes_written + row.size() > kLuaLogMaxSessionBytes) {
        if (!g_lua_log_cap_warned) {
            g_lua_log_cap_warned = true;
            const std::string cap_row = g_session_id + "\tWARN\t" +
                encode_hex("lua") + "\t" +
                encode_hex("Lua CLI log session size limit reached (512 KiB); further entries suppressed") + "\n";
            const std::wstring path = lua_log_path();
            HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file != INVALID_HANDLE_VALUE) {
                DWORD written = 0;
                WriteFile(file, cap_row.data(), static_cast<DWORD>(cap_row.size()), &written, nullptr);
                CloseHandle(file);
            }
        }
        return true;
    }

    const std::wstring path = lua_log_path();
    HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const BOOL ok = WriteFile(file, row.data(), static_cast<DWORD>(row.size()), &written, nullptr);
    CloseHandle(file);
    if (!ok || written != row.size()) return false;
    g_lua_log_bytes_written += written;
    return true;
}

} // namespace

std::wstring lua_log_path() {
    if (g_runtime_directory.empty()) return {};
    return g_runtime_directory + L"\\lua-log." + std::to_wstring(GetCurrentProcessId()) + L".tsv";
}

void reset_lua_log_state() {
    std::lock_guard<std::mutex> guard(g_lua_log_mutex);
    g_lua_log_buckets.clear();
    g_lua_log_bytes_written = 0;
    g_lua_log_cap_warned = false;
}

void emit_lua_log(const char* level, const std::string& mod_id, const std::string& message) {
    const char* safe_level = "INFO";
    if (level && std::strcmp(level, "DEBUG") == 0) safe_level = "DEBUG";
    else if (level && std::strcmp(level, "WARN") == 0) safe_level = "WARN";
    else if (level && std::strcmp(level, "ERROR") == 0) safe_level = "ERROR";

    std::string clean_mod = sanitize_lua_log_text(mod_id, kLuaLogMaxModIdChars);
    if (clean_mod.empty()) clean_mod = "lua";
    const std::string clean_msg = sanitize_lua_log_text(message, kLuaLogMaxMessageChars);

    const bool bypass_throttle = (clean_mod == "dt_hook");
    bool emit_now = true;
    bool emit_throttle_warning = false;
    bool wrote_stream = false;
    {
        std::lock_guard<std::mutex> guard(g_lua_log_mutex);
        if (!bypass_throttle) {
            const ULONGLONG now_ms = GetTickCount64();
            LuaLogBucket& bucket = g_lua_log_buckets[clean_mod];
            if (bucket.last_refill_ms == 0) {
                bucket.last_refill_ms = now_ms;
                bucket.tokens = kLuaLogBurst;
            } else if (now_ms > bucket.last_refill_ms) {
                const double elapsed_sec = static_cast<double>(now_ms - bucket.last_refill_ms) / 1000.0;
                bucket.tokens = std::min(kLuaLogBurst, bucket.tokens + elapsed_sec * kLuaLogRatePerSec);
                bucket.last_refill_ms = now_ms;
            }

            if (bucket.tokens >= 1.0) {
                bucket.tokens -= 1.0;
            } else {
                emit_now = false;
                ++bucket.suppressed;
                if (bucket.last_warn_ms == 0 || (now_ms - bucket.last_warn_ms) >= kLuaLogWarnCooldownMs) {
                    bucket.last_warn_ms = now_ms;
                    emit_throttle_warning = true;
                }
            }
        }

        if (emit_now) {
            wrote_stream = append_lua_log_row_locked(safe_level, clean_mod, clean_msg);
        } else if (emit_throttle_warning) {
            wrote_stream = append_lua_log_row_locked(
                "WARN", clean_mod,
                "Log rate-limited for this mod (further rapid messages suppressed)");
        }
    }

    if (emit_now) {
        if (!bypass_throttle) {
            char dbg[700]{};
            if (_snprintf_s(dbg, sizeof(dbg), _TRUNCATE, "[%s] [%s] %s\r\n",
                            safe_level, clean_mod.c_str(), clean_msg.c_str()) > 0) {
                OutputDebugStringA(dbg);
            }
        }
        if (!wrote_stream && !g_log_path.empty()) {
            SYSTEMTIME now{};
            GetLocalTime(&now);
            char fallback[700]{};
            const int n = _snprintf_s(fallback, sizeof(fallback), _TRUNCATE,
                "%02u:%02u:%02u [%s] [%s] %s\r\n",
                now.wHour, now.wMinute, now.wSecond, safe_level, clean_mod.c_str(), clean_msg.c_str());
            if (n > 0) {
                HANDLE file = CreateFileW(g_log_path.c_str(), FILE_APPEND_DATA,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL, nullptr);
                if (file != INVALID_HANDLE_VALUE) {
                    DWORD written = 0;
                    WriteFile(file, fallback, static_cast<DWORD>(n), &written, nullptr);
                    CloseHandle(file);
                }
            }
        }
    } else if (emit_throttle_warning) {
        char dbg[256]{};
        if (_snprintf_s(dbg, sizeof(dbg), _TRUNCATE,
                        "[WARN] [lua:%s] Log rate-limited for this mod\r\n",
                        clean_mod.c_str()) > 0) {
            OutputDebugStringA(dbg);
        }
        if (!wrote_stream && !g_log_path.empty()) {
            SYSTEMTIME now{};
            GetLocalTime(&now);
            char fallback[300]{};
            const int n = _snprintf_s(fallback, sizeof(fallback), _TRUNCATE,
                "%02u:%02u:%02u [WARN] [lua:%s] Log rate-limited for this mod (further rapid messages suppressed)\r\n",
                now.wHour, now.wMinute, now.wSecond, clean_mod.c_str());
            if (n > 0) {
                HANDLE file = CreateFileW(g_log_path.c_str(), FILE_APPEND_DATA,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL, nullptr);
                if (file != INVALID_HANDLE_VALUE) {
                    DWORD written = 0;
                    WriteFile(file, fallback, static_cast<DWORD>(n), &written, nullptr);
                    CloseHandle(file);
                }
            }
        }
    }
}

std::wstring module_directory() {
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(g_module, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) return {};
    path.resize(length);
    const size_t separator = path.find_last_of(L"\\/");
    if (separator == std::wstring::npos) return {};
    path.resize(separator);
    return path;
}

bool read_file(const std::wstring& path, std::string& output) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || size.QuadPart > 8 * 1024 * 1024) {
        CloseHandle(file);
        return false;
    }
    output.assign(static_cast<size_t>(size.QuadPart), '\0');
    DWORD read = 0;
    const BOOL ok = output.empty() || ReadFile(file, output.data(), static_cast<DWORD>(output.size()), &read, nullptr);
    CloseHandle(file);
    return ok && read == output.size();
}

bool decode_hex(const std::string& encoded, std::string& decoded) {
    if (encoded.size() % 2 != 0) return false;
    decoded.clear();
    decoded.reserve(encoded.size() / 2);
    auto digit = [](char value) -> int {
        if (value >= '0' && value <= '9') return value - '0';
        if (value >= 'A' && value <= 'F') return value - 'A' + 10;
        if (value >= 'a' && value <= 'f') return value - 'a' + 10;
        return -1;
    };
    for (size_t index = 0; index < encoded.size(); index += 2) {
        const int high = digit(encoded[index]);
        const int low = digit(encoded[index + 1]);
        if (high < 0 || low < 0) return false;
        decoded.push_back(static_cast<char>((high << 4) | low));
    }
    return true;
}

std::string encode_hex(const std::string& value) {
    static constexpr char digits[] = "0123456789ABCDEF";
    std::string encoded;
    encoded.reserve(value.size() * 2);
    for (const unsigned char byte : value) {
        encoded.push_back(digits[byte >> 4]);
        encoded.push_back(digits[byte & 0x0F]);
    }
    return encoded;
}

bool utf8_to_wide(const std::string& text, std::wstring& output) {
    if (text.empty()) {
        output.clear();
        return true;
    }
    const int required = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
        text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (!required) return false;
    output.assign(static_cast<size_t>(required), L'\0');
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
        static_cast<int>(text.size()), output.data(), required) == required;
}

bool wide_to_utf8(const std::wstring& text, std::string& output) {
    if (text.empty()) {
        output.clear();
        return true;
    }
    const int required = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
        text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (!required) return false;
    output.assign(static_cast<size_t>(required), '\0');
    return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
        static_cast<int>(text.size()), output.data(), required, nullptr, nullptr) == required;
}

std::string to_utf8_lossy(const std::wstring& value) {
    std::string output;
    if (wide_to_utf8(value, output)) return output;
    output.reserve(value.size());
    for (wchar_t character : value) {
        output.push_back(character >= 32 && character < 127 ? static_cast<char>(character) : '?');
    }
    return output;
}

std::vector<std::string> split_fields(const std::string& line) {
    std::vector<std::string> fields;
    size_t start = 0;
    while (true) {
        const size_t end = line.find('\t', start);
        fields.push_back(line.substr(start, end == std::string::npos ? end : end - start));
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return fields;
}

bool valid_relative_path(const std::wstring& path) {
    if (path.empty() || path.front() == L'/' || path.back() == L'/' ||
        path.find(L'\\') != std::wstring::npos || path.find(L':') != std::wstring::npos) {
        return false;
    }
    size_t start = 0;
    while (start < path.size()) {
        const size_t end = path.find(L'/', start);
        const std::wstring part = path.substr(start, end == std::wstring::npos ? end : end - start);
        if (part.empty() || part == L"." || part == L"..") return false;
        for (const wchar_t character : part) {
            if (character < 0x20) return false;
        }
        if (end == std::wstring::npos) break;
        start = end + 1;
    }
    return true;
}

bool valid_mod_folder_name(const std::wstring& name) {
    if (name.empty() || name == L"." || name == L".." ||
        name.find(L'/') != std::wstring::npos || name.find(L'\\') != std::wstring::npos ||
        name.find(L':') != std::wstring::npos) {
        return false;
    }
    for (const wchar_t character : name) {
        if (character < 0x20) return false;
    }
    return true;
}

bool valid_hex(const std::string& text, size_t expected_size) {
    if (text.size() != expected_size) return false;
    return std::all_of(text.begin(), text.end(), [](unsigned char value) {
        return (value >= '0' && value <= '9') || (value >= 'a' && value <= 'f');
    });
}

bool parse_count(const std::string& text, unsigned int& value) {
    if (text.empty()) return false;
    for (const char digit : text) {
        if (digit < '0' || digit > '9') return false;
    }
    char* end = nullptr;
    const unsigned long parsed = std::strtoul(text.c_str(), &end, 10);
    if (!end || *end != '\0' || parsed > 1000000) return false;
    value = static_cast<unsigned int>(parsed);
    return true;
}

bool parse_u64(const std::string& text, unsigned long long& value) {
    if (text.empty() || !std::all_of(text.begin(), text.end(),
        [](unsigned char character) { return character >= '0' && character <= '9'; })) return false;
    char* end = nullptr;
    errno = 0;
    const unsigned long long parsed = std::strtoull(text.c_str(), &end, 10);
    if (errno == ERANGE || !end || *end != '\0') return false;
    value = parsed;
    return true;
}

bool parse_u32(const std::string& text, unsigned int& value) {
    unsigned long long parsed = 0;
    if (!parse_u64(text, parsed) || parsed > 0xFFFFFFFFull) return false;
    value = static_cast<unsigned int>(parsed);
    return true;
}

bool parse_i32(const std::string& text, int& value) {
    if (text.empty()) return false;
    size_t start = 0;
    if (text[0] == '-') {
        if (text.size() == 1) return false;
        start = 1;
    }
    for (size_t index = start; index < text.size(); ++index) {
        if (text[index] < '0' || text[index] > '9') return false;
    }
    char* end = nullptr;
    errno = 0;
    const long long parsed = std::strtoll(text.c_str(), &end, 10);
    if (errno == ERANGE || !end || *end != '\0' || parsed < -1000000000LL || parsed > 1000000000LL) {
        return false;
    }
    value = static_cast<int>(parsed);
    return true;
}

std::wstring lower_key(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(),
        [](wchar_t character) { return static_cast<wchar_t>(towlower(character)); });
    return value;
}

bool sha256_file(const std::wstring& path, std::string& digest) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;

    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::vector<UCHAR> hash_object;
    std::vector<UCHAR> bytes(64 * 1024);
    DWORD object_length = 0;
    DWORD result_length = 0;
    bool ok = BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(
        &algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0)) &&
        BCRYPT_SUCCESS(BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH,
            reinterpret_cast<PUCHAR>(&object_length), sizeof(object_length), &result_length, 0));
    if (ok) {
        hash_object.resize(object_length);
        ok = BCRYPT_SUCCESS(BCryptCreateHash(algorithm, &hash, hash_object.data(),
            object_length, nullptr, 0, 0));
    }
    while (ok) {
        DWORD read = 0;
        if (!ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr)) {
            ok = false;
            break;
        }
        if (!read) break;
        ok = BCRYPT_SUCCESS(BCryptHashData(hash, bytes.data(), read, 0));
    }
    UCHAR output[32]{};
    if (ok) ok = BCRYPT_SUCCESS(BCryptFinishHash(hash, output, sizeof(output), 0));
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    CloseHandle(file);
    if (!ok) return false;

    static constexpr char digits[] = "0123456789abcdef";
    digest.clear();
    digest.reserve(sizeof(output) * 2);
    for (const UCHAR byte : output) {
        digest.push_back(digits[byte >> 4]);
        digest.push_back(digits[byte & 0x0F]);
    }
    return true;
}

bool sha256_bytes(const std::vector<char>& bytes, std::string& digest) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::vector<UCHAR> hash_object;
    DWORD object_length = 0;
    DWORD result_length = 0;
    bool ok = BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(
        &algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0)) &&
        BCRYPT_SUCCESS(BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH,
            reinterpret_cast<PUCHAR>(&object_length), sizeof(object_length), &result_length, 0));
    if (ok) {
        hash_object.resize(object_length);
        ok = BCRYPT_SUCCESS(BCryptCreateHash(algorithm, &hash, hash_object.data(),
            object_length, nullptr, 0, 0));
    }
    if (ok && !bytes.empty()) {
        ok = BCRYPT_SUCCESS(BCryptHashData(hash,
            reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),
            static_cast<ULONG>(bytes.size()), 0));
    }
    UCHAR output[32]{};
    if (ok) ok = BCRYPT_SUCCESS(BCryptFinishHash(hash, output, sizeof(output), 0));
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!ok) return false;

    static constexpr char digits[] = "0123456789abcdef";
    digest.clear();
    digest.reserve(sizeof(output) * 2);
    for (const UCHAR byte : output) {
        digest.push_back(digits[byte >> 4]);
        digest.push_back(digits[byte & 0x0F]);
    }
    return true;
}

std::wstring final_path_for_handle(HANDLE handle) {
    const DWORD required = GetFinalPathNameByHandleW(handle, nullptr, 0, FILE_NAME_NORMALIZED);
    if (!required || required > 32768) return {};
    std::wstring path(required, L'\0');
    const DWORD length = GetFinalPathNameByHandleW(handle, path.data(), required, FILE_NAME_NORMALIZED);
    if (!length || length >= required) return {};
    path.resize(length);
    return path;
}

bool initialize_mods_root(const std::wstring& root, std::wstring& final_root) {
    const DWORD attributes = GetFileAttributesW(root.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    HANDLE directory = CreateFileW(root.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (directory == INVALID_HANDLE_VALUE) return false;
    final_root = final_path_for_handle(directory);
    CloseHandle(directory);
    if (final_root.empty()) return false;
    if (final_root.back() != L'\\' && final_root.back() != L'/') final_root.push_back(L'\\');
    return true;
}

void append_event_locked(const ActiveResource& resource, const char* type,
                         const char* result, const char* source, size_t bytes,
                         const std::string& detail) {
    if (g_next_event_sequence != std::numeric_limits<unsigned long long>::max()) ++g_next_event_sequence;
    if (!g_next_event_sequence) g_next_event_sequence = 1;
    if (g_api_events.size() >= kMaxApiEvents) {
        g_api_events.pop_front();
        if (g_events_dropped != std::numeric_limits<unsigned long long>::max()) ++g_events_dropped;
    }
    g_api_events.push_back({g_next_event_sequence, GetTickCount64() - g_process_start_tick,
        type, resource.path, resource.mod_id, resource.mod, result, source, bytes, detail});
}

bool write_hook_ready(const std::wstring& directory) {
    const DWORD pid = GetCurrentProcessId();
    const std::wstring destination = directory + L"\\hook-status." + std::to_wstring(pid) + L".tsv";
    const std::wstring temporary = destination + L"." + std::wstring(g_session_id.begin(), g_session_id.end()) + L".tmp";
    const std::string payload = "DIRTTOWN_HOOK_V1\nSESSION\t" + g_session_id +
        "\nPID\t" + std::to_string(pid) + "\nSTATE\tREADY\nVERSION\t" MODLOADER_VERSION "\nRESOURCE_API\t" +
        g_resource_api_state + "\n";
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

bool read_session_metadata() {
    const std::wstring directory = module_directory();
    if (directory.empty()) return false;
    std::wstring runtime_dir = directory + L"\\.runtime";
    std::string contents;
    if (!read_file(runtime_dir + L"\\active-mods.tsv", contents)) {
        runtime_dir = directory;
        if (!read_file(directory + L"\\active-mods.tsv", contents)) return false;
    }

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
    if (lines.empty()) return false;
    const bool manifest_v6 = lines.front() == "DIRTTOWN_MODS_V6";
    const bool manifest_v5_plus = manifest_v6 || lines.front() == "DIRTTOWN_MODS_V5";
    const bool has_mode_and_sources = manifest_v5_plus || lines.front() == "DIRTTOWN_MODS_V4";
    if (!has_mode_and_sources && lines.front() != "DIRTTOWN_MODS_V3") return false;

    std::vector<ActiveMod> parsed_mods;
    std::vector<ActiveResource> parsed_resources;
    std::vector<CatalogMod> parsed_catalog;
    std::vector<AvailableProfile> parsed_available_profiles;
    std::wstring parsed_profile;
    std::wstring parsed_log_path;
    std::string parsed_session_id;
    std::string parsed_archive_hash;
    std::string parsed_overlay_mode = "ARCHIVE";
    bool parsed_debug = false;
    bool parsed_telemetry = false;
    bool parsed_telemetry_blocked = false;
    bool have_session = false;
    bool have_archive = false;
    bool have_mode = false;
    bool have_debug = false;
    bool have_telemetry = false;
    bool have_onboarding = false;
    std::string parsed_onboarding_mode;
    std::string parsed_onboarding_version;
    std::vector<std::string> parsed_onboarding_bullets;
    bool native_menu = false;
    bool have_profile = false;
    bool have_log = false;
    std::set<std::wstring> seen_mods;
    std::set<std::wstring> seen_ids;
    std::set<std::wstring> seen_paths;
    std::unordered_map<std::wstring, size_t> catalog_index_by_name;
    std::set<std::wstring> seen_catalog_ids;
    std::vector<std::set<std::wstring>> seen_catalog_files;
    std::vector<std::set<std::wstring>> seen_catalog_scripts;
    std::set<std::wstring> seen_catalog_meta;
    std::set<std::wstring> seen_catalog_error;
    std::unordered_map<std::wstring, size_t> profile_index_by_name;
    std::vector<ActiveScript> parsed_scripts;
    std::set<std::wstring> seen_script_sources;

    for (size_t index = 1; index < lines.size(); ++index) {
        if (lines[index].empty()) continue;
        const std::vector<std::string> fields = split_fields(lines[index]);
        std::string decoded;
        if (fields[0] == "LOG") {
            if (fields.size() != 2 || have_log || !decode_hex(fields[1], decoded)) return false;
            if (!utf8_to_wide(decoded, parsed_log_path)) return false;
            have_log = true;
            continue;
        }
        if (fields[0] == "SESSION") {
            if (fields.size() != 2 || have_session || !valid_hex(fields[1], 32)) return false;
            parsed_session_id = fields[1];
            have_session = true;
            continue;
        }
        if (fields[0] == "ARCHIVE") {
            if (fields.size() != 2 || have_archive || !valid_hex(fields[1], 64)) return false;
            parsed_archive_hash = fields[1];
            have_archive = true;
            continue;
        }
        if (fields[0] == "MODE") {
            if (fields.size() != 2 || !has_mode_and_sources || have_mode ||
                (fields[1] != "ARCHIVE" && fields[1] != "DYNAMIC")) return false;
            parsed_overlay_mode = fields[1];
            have_mode = true;
            continue;
        }
        if (fields[0] == "DEBUG") {
            if (!manifest_v6 || have_debug || fields.size() != 2 ||
                (fields[1] != "0" && fields[1] != "1")) return false;
            parsed_debug = fields[1] == "1";
            have_debug = true;
            continue;
        }
        if (fields[0] == "TELEMETRY") {
            if (!manifest_v6 || have_telemetry || fields.size() != 2 ||
                (fields[1] != "0" && fields[1] != "1" && fields[1] != "BLOCKED")) return false;
            parsed_telemetry = fields[1] == "1";
            parsed_telemetry_blocked = fields[1] == "BLOCKED";
            have_telemetry = true;
            continue;
        }
        if (fields[0] == "ONBOARDING") {
            if (!manifest_v6 || have_onboarding || fields.size() != 3 ||
                (fields[1] != "FIRST_RUN" && fields[1] != "WHATS_NEW") ||
                !decode_hex(fields[2], decoded) || decoded.empty() || decoded.size() > 48) return false;
            parsed_onboarding_mode = fields[1];
            parsed_onboarding_version = std::move(decoded);
            have_onboarding = true;
            continue;
        }
        if (fields[0] == "ONBOARDING_LINE") {
            if (!manifest_v6 || !have_onboarding || fields.size() != 2 ||
                parsed_onboarding_bullets.size() >= 10 ||
                !decode_hex(fields[1], decoded) || decoded.empty() || decoded.size() > 300) return false;
            parsed_onboarding_bullets.push_back(std::move(decoded));
            continue;
        }
        if (fields[0] == "NATIVE_MENU") {
            if (!manifest_v5_plus || native_menu || fields.size() != 2 || fields[1] != "MOD_LIST") return false;
            native_menu = true;
            continue;
        }
        if (fields[0] == "PROFILE") {
            if (!manifest_v6 || have_profile || fields.size() != 2 || !decode_hex(fields[1], decoded) ||
                !utf8_to_wide(decoded, parsed_profile) || parsed_profile.empty()) return false;
            have_profile = true;
            continue;
        }
        if (fields[0] == "MOD") {
            std::wstring id;
            std::wstring name;
            unsigned int count = 0;
            std::string id_text;
            std::string name_text;
            if (fields.size() != 4 || !decode_hex(fields[1], id_text) ||
                !decode_hex(fields[2], name_text) || !utf8_to_wide(id_text, id) || id.empty() ||
                !utf8_to_wide(name_text, name) || name.empty() || !seen_mods.insert(name).second ||
                !seen_ids.insert(id).second || !parse_count(fields[3], count)) return false;
            parsed_mods.push_back({std::move(id), std::move(name), count});
        } else if (fields[0] == "FILE") {
            std::string id_text;
            std::string name_text;
            std::wstring path;
            std::wstring id;
            std::wstring mod;
            std::string source_text;
            std::wstring source_path;
            if (fields.size() != (has_mode_and_sources ? 6u : 5u) || !decode_hex(fields[1], decoded) ||
                !utf8_to_wide(decoded, path) || !valid_relative_path(path) ||
                !seen_paths.insert(lower_key(path)).second || !decode_hex(fields[2], id_text) ||
                !utf8_to_wide(id_text, id) || id.empty() || !decode_hex(fields[3], name_text) ||
                !utf8_to_wide(name_text, mod) || mod.empty() || !valid_hex(fields[4], 64) ||
                (has_mode_and_sources && (!decode_hex(fields[5], source_text) ||
                    !utf8_to_wide(source_text, source_path) ||
                    (!source_path.empty() && !valid_relative_path(source_path))))) return false;
            if (parsed_overlay_mode == "DYNAMIC") {
                const size_t prefix = (source_path.size() > 5 && source_path.compare(0, 5, L"@zip/") == 0) ? 5 : 0;
                const size_t separator = source_path.find(L'/', prefix);
                if (source_path.empty() || separator == std::wstring::npos ||
                    CompareStringOrdinal(source_path.data() + prefix, static_cast<int>(separator - prefix),
                        mod.data(), static_cast<int>(mod.size()), TRUE) != CSTR_EQUAL) return false;
            }
            parsed_resources.push_back({std::move(path), std::move(id), std::move(mod),
                                        fields[4], "NOT_ACCESSED", 0, 0, 0, 0,
                                        std::move(source_path)});
        } else if (fields[0] == "CATALOG") {
            std::string id_text;
            std::string name_text;
            std::wstring id;
            std::wstring name;
            unsigned int order_index = 0;
            int priority = 0;
            unsigned int total_files = 0;
            unsigned int overrides = 0;
            if (!manifest_v6 || fields.size() != 9 ||
                !decode_hex(fields[1], id_text) || !utf8_to_wide(id_text, id) || id.empty() ||
                !decode_hex(fields[2], name_text) || !utf8_to_wide(name_text, name) || !valid_mod_folder_name(name) ||
                (fields[3] != "0" && fields[3] != "1") || (fields[4] != "0" && fields[4] != "1") ||
                !parse_count(fields[5], order_index) || order_index != parsed_catalog.size() ||
                !parse_i32(fields[6], priority) || !parse_count(fields[7], total_files) ||
                !parse_count(fields[8], overrides)) return false;
            const std::wstring name_key = lower_key(name);
            const std::wstring id_key = lower_key(id);
            if (catalog_index_by_name.count(name_key) || !seen_catalog_ids.insert(id_key).second) return false;
            catalog_index_by_name.emplace(name_key, parsed_catalog.size());
            seen_catalog_files.emplace_back();
            seen_catalog_scripts.emplace_back();
            parsed_catalog.push_back({
                std::move(id), std::move(name),
                fields[3] == "1", fields[4] == "1",
                order_index, priority, total_files, overrides,
                {}, {}, {}, {}, {}, {}, {}
            });
        } else if (fields[0] == "CATALOG_FILE") {
            std::string mod_text;
            std::string path_text;
            std::wstring mod_name;
            std::wstring rel_path;
            if (!manifest_v6 || fields.size() != 3 ||
                !decode_hex(fields[1], mod_text) || !utf8_to_wide(mod_text, mod_name) ||
                !decode_hex(fields[2], path_text) || !utf8_to_wide(path_text, rel_path) ||
                !valid_relative_path(rel_path)) return false;
            const auto found = catalog_index_by_name.find(lower_key(mod_name));
            if (found == catalog_index_by_name.end() ||
                parsed_catalog[found->second].name != mod_name ||
                !seen_catalog_files[found->second].insert(lower_key(rel_path)).second) return false;
            parsed_catalog[found->second].files.push_back(std::move(rel_path));
        } else if (fields[0] == "CATALOG_SCRIPT") {
            std::string mod_text;
            std::string path_text;
            std::wstring mod_name;
            std::wstring rel_path;
            if (!manifest_v6 || fields.size() != 3 ||
                !decode_hex(fields[1], mod_text) || !utf8_to_wide(mod_text, mod_name) ||
                !decode_hex(fields[2], path_text) || !utf8_to_wide(path_text, rel_path) ||
                !valid_relative_path(rel_path) || !lower_key(rel_path).ends_with(L".lua")) return false;
            const auto found = catalog_index_by_name.find(lower_key(mod_name));
            if (found == catalog_index_by_name.end() ||
                parsed_catalog[found->second].name != mod_name ||
                !seen_catalog_scripts[found->second].insert(lower_key(rel_path)).second) return false;
            parsed_catalog[found->second].scripts.push_back(std::move(rel_path));
        } else if (fields[0] == "CATALOG_META") {
            std::string mod_text;
            std::wstring mod_name;
            if (!manifest_v6 || fields.size() != 6 ||
                !decode_hex(fields[1], mod_text) || !utf8_to_wide(mod_text, mod_name)) return false;
            const std::wstring name_key = lower_key(mod_name);
            const auto found = catalog_index_by_name.find(name_key);
            if (found == catalog_index_by_name.end() ||
                parsed_catalog[found->second].name != mod_name ||
                !seen_catalog_meta.insert(name_key).second) return false;
            auto decode_opt = [](const std::string& hex_field, std::wstring& out) {
                if (hex_field.empty()) {
                    out.clear();
                    return true;
                }
                std::string raw;
                if (!decode_hex(hex_field, raw) || raw.size() > 512) return false;
                return utf8_to_wide(raw, out);
            };
            CatalogMod& target = parsed_catalog[found->second];
            if (!decode_opt(fields[2], target.display_name) ||
                !decode_opt(fields[3], target.version) ||
                !decode_opt(fields[4], target.author) ||
                !decode_opt(fields[5], target.description)) return false;
        } else if (fields[0] == "CATALOG_ERROR") {
            std::string mod_text;
            std::string err_text;
            std::wstring mod_name;
            std::wstring err_wide;
            if (!manifest_v6 || fields.size() != 3 ||
                !decode_hex(fields[1], mod_text) || !utf8_to_wide(mod_text, mod_name) ||
                !decode_hex(fields[2], err_text) || err_text.empty() || err_text.size() > 512 ||
                !utf8_to_wide(err_text, err_wide)) return false;
            const std::wstring name_key = lower_key(mod_name);
            const auto found = catalog_index_by_name.find(name_key);
            if (found == catalog_index_by_name.end() ||
                parsed_catalog[found->second].name != mod_name ||
                !seen_catalog_error.insert(name_key).second) return false;
            parsed_catalog[found->second].validation_error = std::move(err_wide);
        } else if (fields[0] == "SCRIPT") {
            std::string id_text;
            std::string name_text;
            std::string src_text;
            std::wstring id;
            std::wstring name;
            std::wstring src_rel;
            unsigned int rank = 0;
            if (!has_mode_and_sources || fields.size() != 6 ||
                !decode_hex(fields[1], id_text) || !utf8_to_wide(id_text, id) || id.empty() ||
                !decode_hex(fields[2], name_text) || !utf8_to_wide(name_text, name) || !valid_mod_folder_name(name) ||
                !decode_hex(fields[3], src_text) || !utf8_to_wide(src_text, src_rel) ||
                !valid_relative_path(src_rel) || !valid_hex(fields[4], 64) ||
                !parse_count(fields[5], rank)) return false;
            const size_t prefix = (src_rel.size() > 5 && src_rel.compare(0, 5, L"@zip/") == 0) ? 5 : 0;
            const size_t slash = src_rel.find(L'/', prefix);
            if (slash == std::wstring::npos || lower_key(src_rel.substr(prefix, slash - prefix)) != lower_key(name)) {
                return false;
            }
            const std::wstring lower_src = lower_key(src_rel);
            if (!lower_src.ends_with(L".lua") || !seen_script_sources.insert(lower_src).second) return false;
            parsed_scripts.push_back({std::move(id), std::move(name), std::move(src_rel), fields[4], rank});
        } else if (fields[0] == "AVAILABLE_PROFILE") {
            std::string prof_text;
            std::wstring prof_name;
            if (!manifest_v6 || fields.size() != 2 ||
                !decode_hex(fields[1], prof_text) || !utf8_to_wide(prof_text, prof_name) ||
                prof_name.empty()) return false;
            const std::wstring prof_key = lower_key(prof_name);
            if (profile_index_by_name.count(prof_key)) return false;
            profile_index_by_name.emplace(prof_key, parsed_available_profiles.size());
            parsed_available_profiles.push_back({std::move(prof_name), {}});
        } else if (fields[0] == "AVAILABLE_PROFILE_MOD") {
            std::string prof_text;
            std::string mod_text;
            std::wstring prof_name;
            std::wstring mod_name;
            if (!manifest_v6 || fields.size() != 3 ||
                !decode_hex(fields[1], prof_text) || !utf8_to_wide(prof_text, prof_name) ||
                !decode_hex(fields[2], mod_text) || !utf8_to_wide(mod_text, mod_name) ||
                !valid_mod_folder_name(mod_name)) return false;
            const auto found = profile_index_by_name.find(lower_key(prof_name));
            if (found == profile_index_by_name.end() ||
                parsed_available_profiles[found->second].name != prof_name) return false;
            parsed_available_profiles[found->second].mods.push_back(std::move(mod_name));
        } else {
            return false;
        }
    }
    if (!have_session || !have_archive || !have_log || (has_mode_and_sources && !have_mode) ||
        (manifest_v5_plus && !native_menu)) return false;
    if (manifest_v6) {
        for (const CatalogMod& entry : parsed_catalog) {
            if (entry.files.size() != entry.total_files) return false;
        }
        for (const ActiveMod& mod : parsed_mods) {
            const auto found = catalog_index_by_name.find(lower_key(mod.name));
            if (found == catalog_index_by_name.end() ||
                parsed_catalog[found->second].name != mod.name ||
                parsed_catalog[found->second].id != mod.id ||
                parsed_catalog[found->second].session_overrides != mod.overrides) return false;
        }
    }
    if (parsed_overlay_mode == "DYNAMIC" &&
        std::any_of(parsed_resources.begin(), parsed_resources.end(),
            [](const ActiveResource& resource) { return resource.source_relative.empty(); })) return false;

    const std::wstring allowed_log_prefix = directory + L"\\";
    if (parsed_log_path.size() <= allowed_log_prefix.size() ||
        CompareStringOrdinal(parsed_log_path.data(), static_cast<int>(allowed_log_prefix.size()),
            allowed_log_prefix.data(), static_cast<int>(allowed_log_prefix.size()), TRUE) != CSTR_EQUAL ||
        parsed_log_path.find(L"..") != std::wstring::npos) {
        return false;
    }

    for (const ActiveMod& mod : parsed_mods) {
        const auto count = std::count_if(parsed_resources.begin(), parsed_resources.end(),
            [&mod](const ActiveResource& resource) {
                return resource.mod == mod.name && resource.mod_id == mod.id;
            });
        if (count != mod.overrides) return false;
    }
    for (const ActiveResource& resource : parsed_resources) {
        const auto found = std::find_if(parsed_mods.begin(), parsed_mods.end(),
            [&resource](const ActiveMod& mod) {
                return mod.name == resource.mod && mod.id == resource.mod_id;
            });
        if (found == parsed_mods.end()) return false;
    }
    std::sort(parsed_resources.begin(), parsed_resources.end(),
        [](const ActiveResource& left, const ActiveResource& right) {
            if (left.mod != right.mod) return left.mod < right.mod;
            return left.path < right.path;
        });

    g_log_path = std::move(parsed_log_path);
    g_module_directory = directory;
    g_runtime_directory = std::move(runtime_dir);
    std::wstring game_root = directory;
    const size_t separator = game_root.find_last_of(L"\\/");
    if (separator == std::wstring::npos) return false;
    game_root.resize(separator);
    g_game_data_prefix = game_root + L"\\data\\";
    g_mods_root = game_root + L"\\mods";
    g_mods_root_final.clear();
    g_zip_mods_root = g_runtime_directory + L"\\zip-mods";
    g_zip_mods_root_final.clear();
    if (parsed_overlay_mode == "DYNAMIC") {
        if (!initialize_mods_root(g_mods_root, g_mods_root_final)) {
            return false;
        }
        const bool needs_zip_root =
            std::any_of(parsed_resources.begin(), parsed_resources.end(),
                        [](const ActiveResource& r) { return r.source_relative.compare(0, 5, L"@zip/") == 0; }) ||
            std::any_of(parsed_scripts.begin(), parsed_scripts.end(),
                        [](const ActiveScript& s) { return s.source_path.compare(0, 5, L"@zip/") == 0; });
        if (needs_zip_root && !initialize_mods_root(g_zip_mods_root, g_zip_mods_root_final)) {
            return false;
        }
    }
    g_session_id = std::move(parsed_session_id);
    g_archive_hash = std::move(parsed_archive_hash);
    g_overlay_mode = std::move(parsed_overlay_mode);
    g_debug_mode = parsed_debug;
    g_draft_debug_mode = parsed_debug;
    g_saved_debug_mode = parsed_debug;
    g_telemetry_enabled = parsed_telemetry;
    g_telemetry_blocked = parsed_telemetry_blocked;
    g_onboarding_mode = std::move(parsed_onboarding_mode);
    g_onboarding_version = std::move(parsed_onboarding_version);
    g_onboarding_bullets = std::move(parsed_onboarding_bullets);
    g_native_menu_requested = native_menu;
    g_process_start_tick = GetTickCount64();
    for (ActiveMod& mod : parsed_mods) {
        mod.pending = mod.overrides;
    }
    g_mods = std::move(parsed_mods);
    g_resources = std::move(parsed_resources);
    g_scripts = std::move(parsed_scripts);
    g_has_catalog = manifest_v6;
    g_draft_overlay_mode = g_overlay_mode;
    g_profile_name = std::move(parsed_profile);
    g_draft_profile_name = g_profile_name;
    g_available_profiles = std::move(parsed_available_profiles);
    g_initial_catalog = parsed_catalog;
    g_saved_catalog = parsed_catalog;
    g_saved_overlay_mode = g_overlay_mode;
    g_saved_profile_name = g_profile_name;
    g_draft_catalog = std::move(parsed_catalog);
    g_expanded_mods.clear();
    g_panel_tab = manifest_v6 ? 0 : 1;
    g_saved_pending_restart = false;
    g_request_native_quit = false;
    g_manage_notice.clear();
    g_resource_index.clear();
    for (size_t index = 0; index < g_resources.size(); ++index) {
        g_resource_index.emplace(lower_key(g_resources[index].path), index);
    }
    g_mod_data_valid = true;
    log_line("INFO", "session loaded (session=%s, mods=%u, mode=%s, debug=%d)",
             g_session_id.c_str(), static_cast<unsigned int>(g_mods.size()),
             g_overlay_mode.c_str(), g_debug_mode ? 1 : 0);
    return true;
}

DraftPreview recompute_draft_preview(const std::vector<CatalogMod>& draft) {
    DraftPreview preview;
    preview.winning_counts.assign(draft.size(), 0);
    preview.lost_counts.assign(draft.size(), 0);
    preview.conflicts_won.assign(draft.size(), 0);

    std::unordered_map<std::wstring, size_t> conflict_index_by_path;
    for (size_t index = 0; index < draft.size(); ++index) {
        const CatalogMod& mod = draft[index];
        if (mod.enabled) ++preview.enabled_count;
        if (!mod.enabled || !mod.in_profile || !mod.validation_error.empty()) continue;
        for (const std::wstring& rel_path : mod.files) {
            const std::wstring key = lower_key(rel_path);
            const auto existing = preview.winner_by_path.find(key);
            if (existing == preview.winner_by_path.end()) {
                preview.winner_by_path.emplace(key, index);
                ++preview.winning_counts[index];
                ++preview.effective_total;
            } else {
                ++preview.lost_counts[index];
                auto conflict_it = conflict_index_by_path.find(key);
                if (conflict_it == conflict_index_by_path.end()) {
                    const size_t conflict_idx = preview.conflicts.size();
                    conflict_index_by_path.emplace(key, conflict_idx);
                    preview.conflicts.push_back({rel_path, draft[existing->second].name, {mod.name}});
                    ++preview.conflicts_won[existing->second];
                } else {
                    preview.conflicts[conflict_it->second].losers.push_back(mod.name);
                }
            }
        }
    }
    return preview;
}

void apply_draft_profile(std::vector<CatalogMod>& draft,
                         const std::vector<AvailableProfile>& profiles,
                         const std::wstring& profile_name) {
    if (profile_name.empty()) {
        for (CatalogMod& mod : draft) mod.in_profile = true;
        return;
    }
    const std::wstring target_key = lower_key(profile_name);
    std::set<std::wstring> allowed;
    for (const AvailableProfile& prof : profiles) {
        if (lower_key(prof.name) == target_key) {
            for (const std::wstring& mod_name : prof.mods) {
                allowed.insert(lower_key(mod_name));
            }
            break;
        }
    }
    for (CatalogMod& mod : draft) {
        mod.in_profile = allowed.count(lower_key(mod.name)) > 0;
    }
}

bool cycle_draft_profile(std::vector<CatalogMod>& draft,
                         const std::vector<AvailableProfile>& profiles,
                         std::wstring& active_profile) {
    if (profiles.empty()) {
        active_profile.clear();
        apply_draft_profile(draft, profiles, active_profile);
        return false;
    }
    if (active_profile.empty()) {
        active_profile = profiles[0].name;
    } else {
        const std::wstring current_key = lower_key(active_profile);
        size_t found = profiles.size();
        for (size_t index = 0; index < profiles.size(); ++index) {
            if (lower_key(profiles[index].name) == current_key) {
                found = index;
                break;
            }
        }
        if (found + 1 < profiles.size()) {
            active_profile = profiles[found + 1].name;
        } else {
            active_profile.clear();
        }
    }
    apply_draft_profile(draft, profiles, active_profile);
    return true;
}

static bool catalog_differs(const std::vector<CatalogMod>& left, const std::vector<CatalogMod>& right) {
    if (left.size() != right.size()) return true;
    for (size_t index = 0; index < right.size(); ++index) {
        if (left[index].name != right[index].name || left[index].enabled != right[index].enabled) {
            return true;
        }
    }
    return false;
}

bool draft_has_changes(const std::vector<CatalogMod>& initial, const std::vector<CatalogMod>& draft) {
    if (g_draft_overlay_mode != g_overlay_mode || g_draft_profile_name != g_profile_name ||
        g_draft_debug_mode != g_debug_mode) return true;
    return catalog_differs(initial, draft);
}

bool has_unsaved_manage_changes() {
    if (!g_has_catalog) return false;
    if (g_draft_overlay_mode != g_saved_overlay_mode || g_draft_profile_name != g_saved_profile_name ||
        g_draft_debug_mode != g_saved_debug_mode) return true;
    return catalog_differs(g_saved_catalog, g_draft_catalog);
}

bool draft_mod_changed(const std::vector<CatalogMod>& initial, const std::vector<CatalogMod>& draft, size_t index) {
    if (index >= draft.size() || index >= initial.size()) return true;
    return initial[index].name != draft[index].name ||
        initial[index].enabled != draft[index].enabled ||
        initial[index].in_profile != draft[index].in_profile;
}

bool toggle_draft_mod(std::vector<CatalogMod>& draft, size_t index) {
    if (index >= draft.size()) return false;
    if (!draft[index].enabled && !draft[index].validation_error.empty()) {
        return false;
    }
    draft[index].enabled = !draft[index].enabled;
    return true;
}

unsigned int set_all_draft_mods_enabled(std::vector<CatalogMod>& draft, bool enabled) {
    unsigned int skipped_invalid = 0;
    for (CatalogMod& mod : draft) {
        if (enabled && !mod.validation_error.empty()) {
            ++skipped_invalid;
            continue;
        }
        mod.enabled = enabled;
    }
    return skipped_invalid;
}

bool move_draft_mod(std::vector<CatalogMod>& draft, size_t index, int delta) {
    if (index >= draft.size() || delta == 0) return false;
    const long long target = static_cast<long long>(index) + static_cast<long long>(delta);
    if (target < 0 || target >= static_cast<long long>(draft.size())) return false;
    std::swap(draft[index], draft[static_cast<size_t>(target)]);
    return true;
}

bool write_pending_mod_config(const std::wstring& directory, const std::string& session_id,
                              DWORD pid, const std::vector<CatalogMod>& draft, const char* action,
                              const std::string& overlay_mode, bool include_profile,
                              const std::wstring& profile_name, bool include_debug,
                              bool debug_mode) {
    if (directory.empty() || session_id.size() != 32 || pid == 0 || !action) return false;
    if (std::strcmp(action, "SAVE") != 0 && std::strcmp(action, "APPLY_AND_RESTART") != 0) return false;
    if (!overlay_mode.empty() && overlay_mode != "ARCHIVE" && overlay_mode != "DYNAMIC") return false;

    std::string payload = std::string(kPendingConfigMagic) +
        "\nSESSION\t" + session_id +
        "\nPID\t" + std::to_string(pid) +
        "\nACTION\t" + action + "\n";
    if (!overlay_mode.empty()) {
        payload += "MODE\t" + overlay_mode + "\n";
    }
    if (include_profile) {
        std::string prof_utf8;
        if (!wide_to_utf8(profile_name, prof_utf8)) return false;
        payload += "PROFILE\t" + (prof_utf8.empty() ? std::string() : encode_hex(prof_utf8)) + "\n";
    }
    if (include_debug) {
        payload += std::string("DEBUG\t") + (debug_mode ? "1" : "0") + "\n";
    }
    for (const CatalogMod& mod : draft) {
        std::string name_utf8;
        if (!valid_mod_folder_name(mod.name) || !wide_to_utf8(mod.name, name_utf8) || name_utf8.empty()) {
            return false;
        }
        payload += "MOD\t" + encode_hex(name_utf8) + "\t" + (mod.enabled ? "1" : "0") + "\n";
    }

    const std::wstring destination = directory + L"\\pending-config." + std::to_wstring(pid) + L".tsv";
    static std::atomic<unsigned long long> write_seq{0};
    const unsigned long long seq = write_seq.fetch_add(1, std::memory_order_relaxed) + 1;
    const std::wstring temporary = destination + L"." + std::to_wstring(GetTickCount64()) +
        L"." + std::to_wstring(seq) + L".tmp";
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

bool write_onboarding_choice_file(bool telemetry_enabled, bool acknowledge_only) {
    if (g_runtime_directory.empty() || g_session_id.size() != 32) return false;
    const DWORD pid = GetCurrentProcessId();
    if (pid == 0) return false;
    const std::string ver = !g_onboarding_version.empty()
        ? g_onboarding_version
        : std::string(MODLOADER_VERSION);
    const std::string payload = std::string(kOnboardingChoiceMagic) +
        "\nSESSION\t" + g_session_id +
        "\nPID\t" + std::to_string(pid) +
        "\nVERSION\t" + encode_hex(ver) +
        "\nTELEMETRY\t" + (acknowledge_only ? "KEEP" : telemetry_enabled ? "1" : "0") + "\n";

    const std::wstring destination = g_runtime_directory + L"\\onboarding-choice." + std::to_wstring(pid) + L".tsv";
    static std::atomic<unsigned long long> write_seq{0};
    const unsigned long long seq = write_seq.fetch_add(1, std::memory_order_relaxed) + 1;
    const std::wstring temporary = destination + L"." + std::to_wstring(GetTickCount64()) +
        L"." + std::to_wstring(seq) + L".tmp";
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

bool read_auto_update_settings(bool& automatic_out, std::string& channel_out) {
    automatic_out = false;
    channel_out = "stable";
    if (g_module_directory.empty()) return false;
    const std::wstring path = g_module_directory + L"\\.updates\\settings.json";
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return true; // default settings
    std::string raw(1024, '\0');
    DWORD got = 0;
    const BOOL ok = ReadFile(file, raw.data(), static_cast<DWORD>(raw.size()), &got, nullptr);
    CloseHandle(file);
    if (!ok || got == 0) return false;
    raw.resize(got);
    if (raw.find("\"automatic\": true") != std::string::npos ||
        raw.find("\"automatic\":true") != std::string::npos) {
        automatic_out = true;
    }
    if (raw.find("\"channel\": \"dev\"") != std::string::npos ||
        raw.find("\"channel\":\"dev\"") != std::string::npos) {
        channel_out = "dev";
    }
    return true;
}

bool write_auto_update_settings(bool automatic, const std::string& channel) {
    if (g_module_directory.empty()) return false;
    const std::string ch = (channel == "dev") ? "dev" : "stable";
    const std::wstring dir = g_module_directory + L"\\.updates";
    CreateDirectoryW(dir.c_str(), nullptr);
    const std::wstring destination = dir + L"\\settings.json";
    const std::wstring temporary = destination + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    const std::string payload = std::string("{\"automatic\": ") + (automatic ? "true" : "false") +
        ", \"channel\": \"" + ch + "\"}";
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

} // namespace dt_hook
