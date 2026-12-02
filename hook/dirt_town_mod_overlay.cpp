#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>

#include "third_party/minhook/include/MinHook.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cwctype>
#include <cstdint>
#include <limits>
#include <deque>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#define ML_STRINGIFY_IMPL(x) #x
#define ML_STRINGIFY(x) ML_STRINGIFY_IMPL(x)
#ifdef MODLOADER_VERSION_RAW
#define MODLOADER_VERSION ML_STRINGIFY(MODLOADER_VERSION_RAW)
#elif !defined(MODLOADER_VERSION)
#define MODLOADER_VERSION "0.8.2"
#endif

namespace {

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

HMODULE g_module = nullptr;
std::wstring g_log_path;
std::wstring g_module_directory;
std::wstring g_game_data_prefix;
std::wstring g_mods_root;
std::wstring g_mods_root_final;
std::string g_session_id;
std::string g_archive_hash;
std::string g_overlay_mode = "ARCHIVE";
std::string g_draft_overlay_mode = "ARCHIVE";
std::vector<ActiveMod> g_mods;
std::vector<ActiveResource> g_resources;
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
constexpr char kModListAction[] = "modloader.mod_list";
constexpr char kPendingConfigMagic[] = "DIRTTOWN_PENDING_CONFIG_V1";
std::atomic<unsigned long long> g_mod_list_presses{0};
int g_panel_tab = 0;
int g_status_filter = 0;
bool g_saved_pending_restart = false;
bool g_request_native_quit = false;
std::string g_manage_notice;
uint32_t g_manage_notice_color = 0;
float g_cached_button_row_h = 0.0f;
bool g_prev_escape_down = false;
bool g_prev_hotkey_down = false;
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

constexpr uintptr_t kResourceOpenRva = 0x00D1B030;
constexpr uintptr_t kGameMallocRva = 0x00123F298;
constexpr uintptr_t kGameFreeRva = 0x00123F290;
constexpr size_t kMaxDynamicResourceBytes = 256 * 1024 * 1024;
constexpr size_t kMaxApiEvents = 128;
constexpr char kSupportedGameSha256[] =
    "d8fddd701778b9c4e19ffeedc68243d49bac983c87e6900cc6d14f6997c0e898";
constexpr char kResourceApiMagic[] = "DIRTTOWN_RESOURCE_API_V3";
constexpr char kMenuResourceApiMagic[] = "DIRTTOWN_RESOURCE_API_V4";

using ResourceOpenFunction = uintptr_t(__fastcall*)(const void*, void**);
ResourceOpenFunction g_original_resource_open = nullptr;
using UcrtCommonVfprintfFunction = int(__cdecl*)(unsigned long long, FILE*, const char*, void*, va_list);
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
        "%02u:%02u:%02u [%s] In-game hook: %s\r\n",
        now.wHour, now.wMinute, now.wSecond, level, message);
    if (line_length < 0) return;
    OutputDebugStringA(line);

    if (!g_log_path.empty()) {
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

bool read_dynamic_override(const ActiveResource& resource, std::vector<char>& bytes,
                           std::string& failure) {
    if (resource.source_relative.empty() || !valid_relative_path(resource.source_relative)) {
        failure = "invalid manifest source path";
        return false;
    }
    std::wstring source = g_mods_root + L"\\" + resource.source_relative;
    std::replace(source.begin(), source.end(), L'/', L'\\');
    HANDLE file = CreateFileW(source.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        failure = "source open failed (win32=" + std::to_string(GetLastError()) + ")";
        return false;
    }
    const std::wstring final_file = final_path_for_handle(file);
    if (final_file.empty() || final_file.size() <= g_mods_root_final.size() ||
        CompareStringOrdinal(final_file.data(), static_cast<int>(g_mods_root_final.size()),
            g_mods_root_final.data(), static_cast<int>(g_mods_root_final.size()), TRUE) != CSTR_EQUAL) {
        CloseHandle(file);
        failure = "source resolved outside mods directory";
        return false;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    LARGE_INTEGER size{};
    const bool valid_file = GetFileInformationByHandle(file, &info) &&
        !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
        GetFileSizeEx(file, &size) && size.QuadPart >= 0 &&
        static_cast<unsigned long long>(size.QuadPart) <= kMaxDynamicResourceBytes;
    if (!valid_file) {
        CloseHandle(file);
        failure = "source is not a regular file within the 256 MiB limit";
        return false;
    }
    bytes.assign(static_cast<size_t>(size.QuadPart), '\0');
    size_t offset = 0;
    while (offset < bytes.size()) {
        const DWORD amount = static_cast<DWORD>(std::min<size_t>(bytes.size() - offset, 1024 * 1024));
        DWORD read = 0;
        if (!ReadFile(file, bytes.data() + offset, amount, &read, nullptr) || read != amount) {
            CloseHandle(file);
            failure = "source read failed (win32=" + std::to_string(GetLastError()) + ")";
            return false;
        }
        offset += read;
    }
    CloseHandle(file);
    std::string actual_hash;
    if (!sha256_bytes(bytes, actual_hash)) {
        failure = "source hash calculation failed";
        return false;
    }
    if (actual_hash != resource.sha256) {
        failure = "source hash changed after activation";
        return false;
    }
    return true;
}

struct GameByteString {
    char* data = nullptr;
    size_t size = 0;
    union Storage {
        size_t capacity;
        char inline_data[16];
        Storage() : capacity(0) {}
    } storage;
};
static_assert(sizeof(GameByteString) == 32);

bool memory_range_accessible(const void* pointer, size_t size, bool write) {
    if (!pointer || !size) return false;
    uintptr_t current = reinterpret_cast<uintptr_t>(pointer);
    if (size > UINTPTR_MAX - current) return false;
    const uintptr_t end = current + size;
    while (current < end) {
        MEMORY_BASIC_INFORMATION region{};
        if (!VirtualQuery(reinterpret_cast<const void*>(current), &region, sizeof(region)) ||
            region.State != MEM_COMMIT || (region.Protect & PAGE_GUARD) ||
            (region.Protect & 0xFFu) == PAGE_NOACCESS) return false;
        const DWORD protection = region.Protect & 0xFFu;
        const bool writable = protection == PAGE_READWRITE || protection == PAGE_WRITECOPY ||
            protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY;
        if (write && !writable) return false;
        const uintptr_t region_end = reinterpret_cast<uintptr_t>(region.BaseAddress) + region.RegionSize;
        if (region_end <= current) return false;
        current = std::min(end, region_end);
    }
    return true;
}

using GameMalloc = void*(__cdecl*)(size_t);
using GameFree = void(__cdecl*)(void*);

bool replace_game_bytes_with_allocator(void** output, const std::vector<char>& bytes,
                                      std::string& failure, GameMalloc game_malloc,
                                      GameFree game_free) {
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
        failure = "game allocator is unavailable";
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
        failure = "game string allocation would exceed the 256 MiB limit";
        return false;
    }
    char* replacement = static_cast<char*>(game_malloc(bytes.size() + 1));
    if (!replacement) {
        failure = "game allocator could not reserve the override buffer";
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

bool replace_game_bytes(void** output, const std::vector<char>& bytes, std::string& failure) {
    HMODULE executable = GetModuleHandleW(nullptr);
    if (!executable) {
        failure = "game module base is unavailable";
        return false;
    }
    auto game_malloc = reinterpret_cast<GameMalloc>(reinterpret_cast<uintptr_t>(executable) + kGameMallocRva);
    auto game_free = reinterpret_cast<GameFree>(reinterpret_cast<uintptr_t>(executable) + kGameFreeRva);
    return replace_game_bytes_with_allocator(output, bytes, failure, game_malloc, game_free);
}

size_t game_string_size(const void* output) {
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

bool read_game_string_view(const void* address, std::string& output) {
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

bool resource_relative_path(const std::string& raw, std::wstring& relative) {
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

bool write_hook_ready(const std::wstring& directory) {
    const DWORD pid = GetCurrentProcessId();
    const std::wstring destination = directory + L"\\hook-status." + std::to_wstring(pid) + L".tsv";
    const std::wstring temporary = destination + L"." + std::wstring(g_session_id.begin(), g_session_id.end()) + L".tmp";
    const std::string payload = "DIRTTOWN_HOOK_V1\nSESSION\t" + g_session_id +
        "\nPID\t" + std::to_string(pid) + "\nSTATE\tREADY\nVERSION\t" MODLOADER_VERSION "\nRESOURCE_API\t" +
        g_resource_api_state + "\n";
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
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
    std::string contents;
    if (!read_file(directory + L"\\active-mods.tsv", contents)) return false;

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
    bool have_session = false;
    bool have_archive = false;
    bool have_mode = false;
    bool native_menu = false;
    bool have_profile = false;
    bool have_log = false;
    std::set<std::wstring> seen_mods;
    std::set<std::wstring> seen_ids;
    std::set<std::wstring> seen_paths;
    std::unordered_map<std::wstring, size_t> catalog_index_by_name;
    std::set<std::wstring> seen_catalog_ids;
    std::vector<std::set<std::wstring>> seen_catalog_files;
    std::set<std::wstring> seen_catalog_meta;
    std::set<std::wstring> seen_catalog_error;
    std::unordered_map<std::wstring, size_t> profile_index_by_name;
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
            std::string mod_text;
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
                const size_t separator = source_path.find(L'/');
                if (source_path.empty() || separator == std::wstring::npos ||
                    CompareStringOrdinal(source_path.data(), static_cast<int>(separator),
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
            parsed_catalog.push_back({
                std::move(id), std::move(name),
                fields[3] == "1", fields[4] == "1",
                order_index, priority, total_files, overrides, {}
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
    const std::wstring log_prefix = directory + L"\\logs\\";
    if (parsed_log_path.size() <= log_prefix.size() ||
        CompareStringOrdinal(parsed_log_path.data(), static_cast<int>(log_prefix.size()),
            log_prefix.data(), static_cast<int>(log_prefix.size()), TRUE) != CSTR_EQUAL) {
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
    std::wstring game_root = directory;
    const size_t separator = game_root.find_last_of(L"\\/");
    if (separator == std::wstring::npos) return false;
    game_root.resize(separator);
    g_game_data_prefix = game_root + L"\\data\\";
    g_mods_root = game_root + L"\\mods";
    g_mods_root_final.clear();
    if (parsed_overlay_mode == "DYNAMIC" && !initialize_mods_root(g_mods_root, g_mods_root_final)) {
        return false;
    }
    g_session_id = std::move(parsed_session_id);
    g_archive_hash = std::move(parsed_archive_hash);
    g_overlay_mode = std::move(parsed_overlay_mode);
    g_native_menu_requested = native_menu;
    g_process_start_tick = GetTickCount64();
    for (ActiveMod& mod : parsed_mods) {
        mod.pending = mod.overrides;
    }
    g_mods = std::move(parsed_mods);
    g_resources = std::move(parsed_resources);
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
    log_line("INFO", "session metadata loaded (session=%s, %u active mods, mode=%s, archive sha256=%s)",
             g_session_id.c_str(), static_cast<unsigned int>(g_mods.size()),
             g_overlay_mode.c_str(), g_archive_hash.c_str());
    return true;
}

std::wstring resource_api_status_path() {
    return g_module_directory + L"\\resource-api." +
        std::to_wstring(GetCurrentProcessId()) + L".tsv";
}

bool write_resource_api_status() {
    // Load mod_calls before hook_calls with acquire semantics to match the
    // release stores in resource_open_detour/record_resource_open so
    // mod_calls can never be observed greater than hook_calls.
    const unsigned long long mod_calls = g_mod_resource_open_calls.load(std::memory_order_acquire);
    unsigned long long hook_calls = g_resource_open_calls.load(std::memory_order_acquire);
    if (hook_calls < mod_calls) hook_calls = mod_calls;
    std::string payload = std::string(g_native_menu_requested ? kMenuResourceApiMagic : kResourceApiMagic) + "\nSESSION\t" + g_session_id +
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

std::string resource_state(const ActiveResource& resource) {
    if (resource.successes && resource.failures) return "READ_OK_WITH_ERRORS";
    if (resource.successes) return "READ_OK";
    if (resource.failures) return "READ_ERROR";
    return "NOT_ACCESSED";
}

void refresh_mod_counts_locked() {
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

void record_resource_open(size_t resource_index, bool success, const char* result,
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

uintptr_t __fastcall resource_open_detour(const void* game_path, void** output) {
    uintptr_t result = g_original_resource_open(game_path, output);
    g_resource_open_calls.fetch_add(1, std::memory_order_release);
    if (!g_mod_data_valid) return result;

    std::string raw;
    std::wstring relative;
    if (!read_game_string_view(game_path, raw) || !resource_relative_path(raw, relative)) return result;
    const auto found = g_resource_index.find(lower_key(relative));
    if (found == g_resource_index.end()) return result;

    const bool archive_success = (result & 0xFFu) != 0;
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
                std::string replace_failure;
                if (replace_game_bytes(output, replacement, replace_failure)) {
                    result = 1;
                    final_success = true;
                    event_result = "OVERRIDDEN";
                    event_source = "MOD";
                    event_bytes = replacement.size();
                    override_applied = true;
                } else {
                    event_detail = "override rejected: " + replace_failure;
                }
            } else {
                event_detail = std::move(failure);
            }
        } catch (...) {
            event_detail = "unexpected exception while applying dynamic override";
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
    record_resource_open(found->second, final_success, event_result, event_source,
                         event_bytes, event_detail);
    return result;
}

std::string normalize_resource_text(std::string value) {
    for (char& character : value) {
        if (character == '\\') character = '/';
        else character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    }
    return value;
}

void record_parser_diagnostic(const char* message) {
    if (!message || !g_mod_data_valid) return;
    std::string text(message);
    if (text.empty() || text.size() > 4096) text.resize(std::min<size_t>(text.size(), 4096));
    std::string normalized_message = normalize_resource_text(text);
    if (normalized_message.find("fatal:") == std::string::npos) return;
    for (char& character : text) {
        const unsigned char byte = static_cast<unsigned char>(character);
        if (byte < 32) character = ' ';
    }
    std::wstring decoded;
    if (!utf8_to_wide(text, decoded)) {
        std::string printable;
        printable.reserve(text.size());
        for (unsigned char byte : text) printable.push_back(byte >= 32 && byte < 127 ? static_cast<char>(byte) : '?');
        text = std::move(printable);
        if (!utf8_to_wide(text, decoded)) return;
    }

    std::lock_guard<std::mutex> guard(g_state_mutex);
    size_t matched = g_resources.size();
    size_t match_count = 0;
    for (size_t index = 0; index < g_resources.size(); ++index) {
        std::string path;
        if (!wide_to_utf8(g_resources[index].path, path)) continue;
        path = normalize_resource_text(std::move(path));
        if (!path.empty() && normalized_message.find(path) != std::string::npos) {
            matched = index;
            ++match_count;
        }
    }
    if (match_count != 1) return;

    ActiveResource& resource = g_resources[matched];
    auto existing = std::find_if(g_parser_diagnostics.begin(), g_parser_diagnostics.end(),
        [&resource, &text](const ParserDiagnostic& item) {
            return item.path == resource.path && item.message == text;
        });
    if (existing != g_parser_diagnostics.end()) {
        if (existing->occurrences < 1'000'000) ++existing->occurrences;
    } else {
        if (g_parser_diagnostics.size() >= 256) return;
        g_parser_diagnostics.push_back({resource.path, resource.mod_id, resource.mod, text, 1});
    }
    ++resource.parser_errors;
    const auto mod = std::find_if(g_mods.begin(), g_mods.end(), [&resource](const ActiveMod& item) {
        return item.name == resource.mod && item.id == resource.mod_id;
    });
    if (mod != g_mods.end()) ++mod->parser_errors;
    append_event_locked(resource, "PARSER_ERROR", "ERROR", "GAME", 0, text);
    g_resource_status_dirty.store(true, std::memory_order_relaxed);
    if (g_resource_status_event) SetEvent(g_resource_status_event);
}

int __cdecl common_vfprintf_detour(unsigned long long options, FILE* stream,
                                   const char* format, void* locale, va_list arguments) {
    if (format && std::strstr(format, "fatal:") != nullptr) {
        char message[4096]{};
        va_list copy;
        va_copy(copy, arguments);
        const int length = std::vsnprintf(message, sizeof(message), format, copy);
        va_end(copy);
        if (length >= 0) record_parser_diagnostic(message);
    }
    return g_original_common_vfprintf
        ? g_original_common_vfprintf(options, stream, format, locale, arguments)
        : -1;
}

bool install_parser_diagnostic_hook() {
    HMODULE ucrt = GetModuleHandleW(L"ucrtbase.dll");
    if (!ucrt) ucrt = LoadLibraryW(L"ucrtbase.dll");
    if (!ucrt) {
        g_parser_hook_state = "HOOK_FAILED";
        log_line("WARN", "could not load the Universal CRT for parser diagnostics (%lu)", GetLastError());
        return false;
    }
    void* target = reinterpret_cast<void*>(GetProcAddress(ucrt, "__stdio_common_vfprintf"));
    if (!target) {
        g_parser_hook_state = "HOOK_FAILED";
        log_line("WARN", "Universal CRT formatted-output entry point was not found (%lu)", GetLastError());
        return false;
    }
    const MH_STATUS created = MH_CreateHook(target, reinterpret_cast<void*>(&common_vfprintf_detour),
        reinterpret_cast<void**>(&g_original_common_vfprintf));
    if (created != MH_OK) {
        g_parser_hook_state = "HOOK_FAILED";
        log_line("WARN", "parser diagnostic hook creation failed (%d)", static_cast<int>(created));
        return false;
    }
    const MH_STATUS enabled = MH_EnableHook(target);
    if (enabled != MH_OK) {
        MH_RemoveHook(target);
        g_original_common_vfprintf = nullptr;
        g_parser_hook_state = "HOOK_FAILED";
        log_line("WARN", "parser diagnostic hook activation failed (%d)", static_cast<int>(enabled));
        return false;
    }
    g_parser_hook_state = "ACTIVE";
    log_line("INFO", "parser diagnostic hook active (matched fatal messages are linked by resource path)");
    return true;
}

bool install_resource_api() {
    std::wstring executable(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (!length || length >= executable.size()) {
        g_resource_api_state = "HOOK_FAILED";
        log_line("ERROR", "could not resolve the game executable path for resource API");
        return false;
    }
    executable.resize(length);
    if (!sha256_file(executable, g_game_executable_hash)) {
        g_resource_api_state = "UNSUPPORTED_BUILD";
        log_line("WARN", "could not verify the game executable; resource API was not installed");
        return false;
    }
    if (g_game_executable_hash != kSupportedGameSha256) {
        g_resource_api_state = "UNSUPPORTED_BUILD";
        log_line("WARN", "unsupported game executable SHA-256=%s; resource API was not installed",
                 g_game_executable_hash.c_str());
        return false;
    }

    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    void* target = reinterpret_cast<void*>(base + kResourceOpenRva);
    MH_STATUS status = MH_Initialize();
    if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED) {
        g_resource_api_state = "HOOK_FAILED";
        log_line("ERROR", "MinHook initialization failed (%d)", static_cast<int>(status));
        return false;
    }
    status = MH_CreateHook(target, reinterpret_cast<void*>(&resource_open_detour),
        reinterpret_cast<void**>(&g_original_resource_open));
    if (status != MH_OK) {
        g_resource_api_state = "HOOK_FAILED";
        log_line("ERROR", "resource API hook creation failed (%d)", static_cast<int>(status));
        return false;
    }
    status = MH_EnableHook(target);
    if (status != MH_OK) {
        MH_RemoveHook(target);
        g_resource_api_state = "HOOK_FAILED";
        log_line("ERROR", "resource API hook activation failed (%d)", static_cast<int>(status));
        return false;
    }
    g_resource_api_state = "ACTIVE";
    log_line("INFO", "resource API active (function RVA=0x%08llX, game SHA-256=%s)",
             static_cast<unsigned long long>(kResourceOpenRva), g_game_executable_hash.c_str());
    return true;
}

struct ImVec2 {
    float x = 0.0f;
    float y = 0.0f;
};
static_assert(sizeof(ImVec2) == 8);

uint64_t pack_vec2(ImVec2 value) {
    uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

ImVec2 unpack_vec2(uint64_t bits) {
    ImVec2 value{};
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

constexpr uint32_t colorref_to_imcol32(COLORREF color, uint8_t alpha = 255) {
    return (static_cast<uint32_t>(color) & 0x00FFFFFFu) | (static_cast<uint32_t>(alpha) << 24);
}

constexpr uint32_t im_col32(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8) |
           (static_cast<uint32_t>(b) << 16) |
           (static_cast<uint32_t>(a) << 24);
}

// On the verified build the main menu submits Settings and Quit to the same widget.
// Only the Quit call in that menu gets a sibling MODS button, and when opened,
// the Mod List panel is rendered natively inside the game's Dear ImGui UI.
using MenuButton = bool(*)(const char*, int, bool, float, const char*);
using MenuSameLine = void(*)(float, float);
using SettingsWindowSetup = uint32_t(*)();
using ImGuiBeginFn = bool(*)(const char*, bool*, int);
using ImGuiEndFn = void(*)();
using ImGuiBeginChildFn = bool(*)(const char*, const ImVec2*, int, int);
using ImGuiEndChildFn = void(*)();
using PanelFrameBeginFn = void(*)(void*, int, float, bool, bool);
using PanelFrameEndFn = void(*)(void*);
using PanelThemeKindFn = int(*)();
using PanelHeaderFn = void(*)(const char*, float, const char*, int, float, int);
using CloseButtonFn = bool(*)(const char*);
using MeasureStyledTextFn = uint64_t(*)(int, const char*, float);
using DrawStyledTextFn = void(*)(int, uint64_t, const char*, float, uint32_t);
using PanelFooterFn = void(*)(const char*);
using GetWindowDrawListFn = void*(*)();
using GetFontSizeFn = float(*)();
using GetCursorScreenPosFn = uint64_t(*)();
using SetCursorScreenPosFn = void(*)(const ImVec2*);
using GetContentRegionAvailFn = uint64_t(*)();
using ImGuiDummyFn = void(*)(const ImVec2*);
using AddRectFilledFn = void(*)(void*, const ImVec2*, const ImVec2*, uint32_t, float, int);

struct NativeUiApi {
    SettingsWindowSetup settings_setup = nullptr;
    ImGuiBeginFn imgui_begin = nullptr;
    ImGuiEndFn imgui_end = nullptr;
    ImGuiBeginChildFn begin_child = nullptr;
    ImGuiEndChildFn end_child = nullptr;
    PanelFrameBeginFn panel_frame_begin = nullptr;
    PanelFrameEndFn panel_frame_end = nullptr;
    PanelThemeKindFn panel_theme_kind = nullptr;
    PanelHeaderFn panel_header = nullptr;
    CloseButtonFn close_button = nullptr;
    MeasureStyledTextFn measure_text = nullptr;
    DrawStyledTextFn draw_text = nullptr;
    PanelFooterFn panel_footer = nullptr;
    GetWindowDrawListFn get_window_draw_list = nullptr;
    GetFontSizeFn get_font_size = nullptr;
    GetCursorScreenPosFn get_cursor_screen_pos = nullptr;
    SetCursorScreenPosFn set_cursor_screen_pos = nullptr;
    GetContentRegionAvailFn get_content_region_avail = nullptr;
    ImGuiDummyFn dummy = nullptr;
    AddRectFilledFn add_rect_filled = nullptr;
};

MenuButton g_game_menu_button = nullptr;
MenuSameLine g_menu_same_line = nullptr;
const void* g_main_menu_quit_return = nullptr;
NativeUiApi g_ui{};

void render_native_mods_panel();
bool has_unsaved_manage_changes();

bool is_game_foreground() {
    HWND foreground = GetForegroundWindow();
    if (!foreground) return false;
    DWORD foreground_pid = 0;
    GetWindowThreadProcessId(foreground, &foreground_pid);
    return foreground_pid == GetCurrentProcessId();
}

bool draw_menu_button(const char* label, int style, bool flag, float scale, const char* extra) {
    const bool quit_slot = __builtin_return_address(0) == g_main_menu_quit_return;
    const bool pressed = g_game_menu_button(label, style, flag, scale, extra);
    if (pressed && g_panel_open && label && std::strcmp(label, "settings") == 0) {
        g_panel_open = false;
    }
    bool trigger_quit = pressed;
    if (quit_slot && !pressed && g_native_menu_active.load(std::memory_order_acquire)) {
        g_menu_same_line(0.0f, -1.0f);
        const char* mods_button_label = has_unsaved_manage_changes()
            ? "mods*##modloader.mod_list"
            : "mods##modloader.mod_list";
        if (g_game_menu_button(mods_button_label, style, g_panel_open, scale, nullptr)) {
            g_panel_open = !g_panel_open;
            const auto presses = g_mod_list_presses.fetch_add(1, std::memory_order_release) + 1;
            log_line("INFO", "UI_BUTTON_PRESSED action=%s session=%s pid=%lu seq=%llu open=%d",
                     kModListAction, g_session_id.c_str(), GetCurrentProcessId(), presses,
                     g_panel_open ? 1 : 0);
            g_resource_status_dirty.store(true, std::memory_order_release);
            if (g_resource_status_event) SetEvent(g_resource_status_event);
        }

        const bool game_fg = is_game_foreground();
        const bool hotkey_down = game_fg &&
            (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 &&
            (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
        if (hotkey_down && !g_prev_hotkey_down) {
            g_panel_open = !g_panel_open;
        }
        g_prev_hotkey_down = hotkey_down;

        const bool esc_down = game_fg && (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        if (esc_down && !g_prev_escape_down && g_panel_open) {
            g_panel_open = false;
        }
        g_prev_escape_down = esc_down;

        if (g_panel_open) {
            render_native_mods_panel();
        }
        if (g_request_native_quit) {
            g_request_native_quit = false;
            g_panel_open = false;
            trigger_quit = true;
        }
    }
    return trigger_quit;
}

template <size_t N>
bool verify_signature(const unsigned char* base, uintptr_t rva, const unsigned char (&expected)[N]) {
    return std::memcmp(base + rva, expected, N) == 0;
}

bool install_native_menu() {
    if (g_game_executable_hash != kSupportedGameSha256) return false;
    auto* base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    if (!base) return false;

    constexpr unsigned char sig_menu_button[] = {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54};
    constexpr unsigned char sig_same_line[] = {0x48,0x8B,0x15,0xE1,0x9E,0xCB,0x00,0x48};
    constexpr unsigned char sig_quit_branch[] = {0xE8,0xCA,0xDF,0x04,0x00,0x84,0xC0,0x74,0x0E};
    constexpr unsigned char sig_settings_setup[] = {0x56,0x53,0x48,0x83,0xEC,0x48,0xC5,0xF8};
    constexpr unsigned char sig_imgui_begin[] = {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54};
    constexpr unsigned char sig_imgui_end[] = {0x57,0x56,0x53,0x48,0x83,0xEC,0x30,0x48};
    constexpr unsigned char sig_begin_child[] = {0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83};
    constexpr unsigned char sig_end_child[] = {0x57,0x56,0x53,0x48,0x81,0xEC,0xA0,0x00};
    constexpr unsigned char sig_panel_frame_begin[] = {0x53,0x48,0x83,0xEC,0x20,0x83,0x05,0x18};
    constexpr unsigned char sig_panel_frame_end[] = {0x48,0x83,0xEC,0x28,0x80,0x39,0x00,0xC6};
    constexpr unsigned char sig_panel_theme_kind[] = {0x8B,0x05,0x2E,0xF8,0xF0,0x00,0x85,0xC0};
    constexpr unsigned char sig_panel_header[] = {0x41,0x56,0x41,0x55,0x41,0x54,0x55,0x57};
    constexpr unsigned char sig_close_button[] = {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54};
    constexpr unsigned char sig_measure_text[] = {0x53,0x48,0x83,0xEC,0x50,0x48,0x89,0xD3};
    constexpr unsigned char sig_draw_text[] = {0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83};
    constexpr unsigned char sig_panel_footer[] = {0x56,0x53,0x48,0x81,0xEC,0xE8,0x00,0x00};
    constexpr unsigned char sig_get_draw_list[] = {0x48,0x8B,0x05,0x51,0xF2,0xCB,0x00,0x48};
    constexpr unsigned char sig_get_font_size[] = {0x48,0x8B,0x05,0xF1,0xF1,0xCB,0x00,0xF3};
    constexpr unsigned char sig_get_cursor[] = {0x48,0x8B,0x05,0x11,0x9E,0xCB,0x00,0x48};
    constexpr unsigned char sig_set_cursor[] = {0x48,0x8B,0x05,0xF1,0x9D,0xCB,0x00,0x48};
    constexpr unsigned char sig_get_avail[] = {0x48,0x8B,0x15,0xB1,0x92,0xCB,0x00,0x48};
    constexpr unsigned char sig_dummy[] = {0x48,0x83,0xEC,0x38,0x48,0x8B,0x05,0x35};
    constexpr unsigned char sig_add_rect_filled[] = {0x53,0x48,0x83,0xEC,0x30,0x48,0x89,0xCB};

    const bool signatures_ok =
        verify_signature(base, 0x00CDAD80, sig_menu_button) &&
        verify_signature(base, 0x0114E600, sig_same_line) &&
        verify_signature(base, 0x00C8CDB1, sig_quit_branch) &&
        verify_signature(base, 0x00CB7A00, sig_settings_setup) &&
        verify_signature(base, 0x01170050, sig_imgui_begin) &&
        verify_signature(base, 0x0117C970, sig_imgui_end) &&
        verify_signature(base, 0x0117FB90, sig_begin_child) &&
        verify_signature(base, 0x0117CE00, sig_end_child) &&
        verify_signature(base, 0x00CD8CD0, sig_panel_frame_begin) &&
        verify_signature(base, 0x00CDA600, sig_panel_frame_end) &&
        verify_signature(base, 0x00CD86C0, sig_panel_theme_kind) &&
        verify_signature(base, 0x00CB97D0, sig_panel_header) &&
        verify_signature(base, 0x00CDBB40, sig_close_button) &&
        verify_signature(base, 0x00CB9640, sig_measure_text) &&
        verify_signature(base, 0x00CB9730, sig_draw_text) &&
        verify_signature(base, 0x00CBA150, sig_panel_footer) &&
        verify_signature(base, 0x01149290, sig_get_draw_list) &&
        verify_signature(base, 0x011492F0, sig_get_font_size) &&
        verify_signature(base, 0x0114E6D0, sig_get_cursor) &&
        verify_signature(base, 0x0114E6F0, sig_set_cursor) &&
        verify_signature(base, 0x0114F230, sig_get_avail) &&
        verify_signature(base, 0x011DE9D0, sig_dummy) &&
        verify_signature(base, 0x011A8720, sig_add_rect_filled);
    if (!signatures_ok) {
        log_line("WARN", "native MODS menu unavailable: game UI signature mismatch");
        return false;
    }

    g_menu_same_line = reinterpret_cast<MenuSameLine>(base + 0x0114E600);
    g_main_menu_quit_return = base + 0x00C8CDB1 + 5;
    g_ui.settings_setup = reinterpret_cast<SettingsWindowSetup>(base + 0x00CB7A00);
    g_ui.imgui_begin = reinterpret_cast<ImGuiBeginFn>(base + 0x01170050);
    g_ui.imgui_end = reinterpret_cast<ImGuiEndFn>(base + 0x0117C970);
    g_ui.begin_child = reinterpret_cast<ImGuiBeginChildFn>(base + 0x0117FB90);
    g_ui.end_child = reinterpret_cast<ImGuiEndChildFn>(base + 0x0117CE00);
    g_ui.panel_frame_begin = reinterpret_cast<PanelFrameBeginFn>(base + 0x00CD8CD0);
    g_ui.panel_frame_end = reinterpret_cast<PanelFrameEndFn>(base + 0x00CDA600);
    g_ui.panel_theme_kind = reinterpret_cast<PanelThemeKindFn>(base + 0x00CD86C0);
    g_ui.panel_header = reinterpret_cast<PanelHeaderFn>(base + 0x00CB97D0);
    g_ui.close_button = reinterpret_cast<CloseButtonFn>(base + 0x00CDBB40);
    g_ui.measure_text = reinterpret_cast<MeasureStyledTextFn>(base + 0x00CB9640);
    g_ui.draw_text = reinterpret_cast<DrawStyledTextFn>(base + 0x00CB9730);
    g_ui.panel_footer = reinterpret_cast<PanelFooterFn>(base + 0x00CBA150);
    g_ui.get_window_draw_list = reinterpret_cast<GetWindowDrawListFn>(base + 0x01149290);
    g_ui.get_font_size = reinterpret_cast<GetFontSizeFn>(base + 0x011492F0);
    g_ui.get_cursor_screen_pos = reinterpret_cast<GetCursorScreenPosFn>(base + 0x0114E6D0);
    g_ui.set_cursor_screen_pos = reinterpret_cast<SetCursorScreenPosFn>(base + 0x0114E6F0);
    g_ui.get_content_region_avail = reinterpret_cast<GetContentRegionAvailFn>(base + 0x0114F230);
    g_ui.dummy = reinterpret_cast<ImGuiDummyFn>(base + 0x011DE9D0);
    g_ui.add_rect_filled = reinterpret_cast<AddRectFilledFn>(base + 0x011A8720);

    void* const button = base + 0x00CDAD80;
    MH_STATUS status = MH_CreateHook(button, reinterpret_cast<void*>(&draw_menu_button),
                                     reinterpret_cast<void**>(&g_game_menu_button));
    if (status == MH_OK) {
        status = MH_EnableHook(button);
        if (status != MH_OK) MH_RemoveHook(button);
    }
    if (status != MH_OK) {
        log_line("WARN", "native MODS menu unavailable (status=%d)", static_cast<int>(status));
        return false;
    }
    log_line("INFO", "native MODS menu active (action=%s)", kModListAction);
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
                log_line("WARN", "could not publish resource API status file");
            }
            last_published_calls = calls;
        }
    }
    return 0;
}

bool read_resource_api_status() {
    const std::wstring directory = module_directory();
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
            if (fields.size() != 2 || have_events_dropped ||
                !parse_u64(fields[1], events_dropped)) return false;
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
                fields[7] == "ERROR" && fields[8] == "GAME" && bytes == 0 &&
                !decoded_detail.empty();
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

    unsigned int confirmed = 0;
    unsigned int errors = 0;
    unsigned int pending = 0;
    unsigned int observed = 0;
    unsigned int total = 0;
    unsigned int parser_error_total = 0;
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

std::string to_utf8_lossy(const std::wstring& value) {
    std::string output;
    if (wide_to_utf8(value, output)) return output;
    output.reserve(value.size());
    for (wchar_t character : value) {
        output.push_back(character >= 32 && character < 127 ? static_cast<char>(character) : '?');
    }
    return output;
}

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

const RuntimeEvent* latest_resource_event_locked(const ActiveResource& resource) {
    for (auto event = g_api_events.rbegin(); event != g_api_events.rend(); ++event) {
        if (event->path == resource.path && event->mod_id == resource.mod_id &&
            event->mod == resource.mod) return &*event;
    }
    return nullptr;
}

std::wstring runtime_event_text(const RuntimeEvent* event) {
    if (!event) return L"No runtime event recorded for this resource yet";

    const auto widen = [](const std::string& value) {
        std::wstring converted;
        if (!utf8_to_wide(value, converted)) converted = L"?";
        return converted;
    };
    std::wstring text = L"#" + std::to_wstring(event->sequence) + L" " + widen(event->type) +
        L" | " + widen(event->result) + L" / " + widen(event->source) + L" | " +
        std::to_wstring(event->bytes) + L" B | t+" +
        std::to_wstring(event->elapsed_ms / 1000) + L"s";
    if (!event->detail.empty()) {
        std::wstring detail = widen(event->detail);
        for (wchar_t& character : detail) {
            if (character < 32) character = L' ';
        }
        text += L" | " + detail;
    }
    return text;
}

COLORREF runtime_event_color(const RuntimeEvent* event) {
    if (!event) return RGB(128, 151, 176);
    if (event->result == "OVERRIDDEN" || event->result == "READ_OK")
        return RGB(119, 220, 165);
    if (event->result == "FALLBACK") return RGB(235, 190, 111);
    if (event->result == "READ_ERROR" || event->result == "ERROR")
        return RGB(255, 126, 126);
    return RGB(161, 178, 199);
}

LiveUiSnapshot capture_live_ui_snapshot() {
    LiveUiSnapshot snapshot;
    snapshot.mod_resource_calls = g_mod_resource_open_calls.load(std::memory_order_acquire);
    std::lock_guard<std::mutex> guard(g_state_mutex);
    snapshot.mod_data_valid = g_mod_data_valid;
    snapshot.api_state = g_resource_api_state;
    snapshot.parser_hook_state = g_parser_hook_state;
    snapshot.overlay_mode = g_overlay_mode;
    snapshot.mods = g_mods;
    for (ActiveMod& mod : snapshot.mods) {
        mod.confirmed = 0;
        mod.errors = 0;
        mod.pending = 0;
        mod.observed = 0;
        mod.parser_errors = 0;
    }
    snapshot.resources.reserve(g_resources.size());
    for (const ActiveResource& resource : g_resources) {
        LiveResourceSnapshot entry;
        entry.resource = resource;
        if (const RuntimeEvent* latest = latest_resource_event_locked(resource)) {
            entry.has_event = true;
            entry.latest_event = *latest;
        }
        snapshot.resources.push_back(std::move(entry));

        ++snapshot.counts.total;
        if (resource.successes) ++snapshot.counts.confirmed;
        if (resource.failures) ++snapshot.counts.errors;
        if (!resource.attempts) ++snapshot.counts.pending;
        else ++snapshot.counts.observed;
        snapshot.parser_errors_total += resource.parser_errors;

        const auto mod = std::find_if(snapshot.mods.begin(), snapshot.mods.end(),
            [&resource](const ActiveMod& item) {
                return item.name == resource.mod && item.id == resource.mod_id;
            });
        if (mod != snapshot.mods.end()) {
            if (resource.successes) ++mod->confirmed;
            if (resource.failures) ++mod->errors;
            if (!resource.attempts) ++mod->pending;
            else ++mod->observed;
            mod->parser_errors += resource.parser_errors;
        }
    }
    return snapshot;
}

bool snapshot_resource_matches_filter(const LiveUiSnapshot& snapshot, const ActiveResource& resource, int filter) {
    if (filter != 0 && snapshot.api_state != "ACTIVE") return false;
    switch (filter) {
    case 1: return resource.state == "READ_ERROR" || resource.state == "READ_OK_WITH_ERRORS" ||
        resource.parser_errors > 0;
    case 2: return resource.state == "NOT_ACCESSED";
    case 3: return resource.state == "READ_OK" || resource.state == "READ_OK_WITH_ERRORS";
    default: return true;
    }
}

bool snapshot_mod_matches_filter(const LiveUiSnapshot& snapshot, const ActiveMod& mod, int filter) {
    if (filter != 0 && snapshot.api_state != "ACTIVE") return false;
    switch (filter) {
    case 1: return mod.errors > 0 || mod.parser_errors > 0;
    case 2: return mod.pending > 0;
    case 3: return mod.confirmed > 0;
    default: return true;
    }
}

std::vector<int> filtered_snapshot_rows(const LiveUiSnapshot& snapshot, int filter) {
    std::vector<int> rows;
    for (size_t mod_index = 0; mod_index < snapshot.mods.size(); ++mod_index) {
        const ActiveMod& mod = snapshot.mods[mod_index];
        if (snapshot_mod_matches_filter(snapshot, mod, filter)) {
            rows.push_back(static_cast<int>(mod_index));
        }
        for (size_t resource_index = 0; resource_index < snapshot.resources.size(); ++resource_index) {
            const ActiveResource& resource = snapshot.resources[resource_index].resource;
            if (resource.mod_id == mod.id && resource.mod == mod.name &&
                snapshot_resource_matches_filter(snapshot, resource, filter)) {
                rows.push_back(static_cast<int>(snapshot.mods.size() + resource_index));
            }
        }
    }
    return rows;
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

bool catalog_differs(const std::vector<CatalogMod>& left, const std::vector<CatalogMod>& right) {
    if (left.size() != right.size()) return true;
    for (size_t index = 0; index < right.size(); ++index) {
        if (left[index].name != right[index].name || left[index].enabled != right[index].enabled) {
            return true;
        }
    }
    return false;
}

bool draft_has_changes(const std::vector<CatalogMod>& initial, const std::vector<CatalogMod>& draft) {
    if (g_draft_overlay_mode != g_overlay_mode || g_draft_profile_name != g_profile_name) return true;
    return catalog_differs(initial, draft);
}

bool has_unsaved_manage_changes() {
    if (!g_has_catalog) return false;
    if (g_draft_overlay_mode != g_saved_overlay_mode || g_draft_profile_name != g_saved_profile_name) return true;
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
                              const std::string& overlay_mode = "", bool include_profile = false,
                              const std::wstring& profile_name = L"") {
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

void draw_wrapped_line(int font_style, const std::string& text, float wrap_width,
                       uint32_t color, float bottom_gap) {
    const ImVec2 cursor = unpack_vec2(g_ui.get_cursor_screen_pos());
    const ImVec2 measured = unpack_vec2(g_ui.measure_text(font_style, text.c_str(), wrap_width));
    g_ui.draw_text(font_style, pack_vec2(cursor), text.c_str(), wrap_width, color);
    const ImVec2 advance{std::max(1.0f, wrap_width), std::max(12.0f, measured.y) + bottom_gap};
    g_ui.dummy(&advance);
}

void render_manage_tab(const LiveUiSnapshot& snapshot, float avail_w, float font_sz, int theme_kind) {
    const DraftPreview preview = recompute_draft_preview(g_draft_catalog);
    const bool dirty = draft_has_changes(g_initial_catalog, g_draft_catalog);
    const bool profile_changed = g_draft_profile_name != g_profile_name;

    std::string subtitle;
    uint32_t subtitle_color = im_col32(161, 178, 199);
    if (!g_manage_notice.empty()) {
        subtitle = g_manage_notice;
        subtitle_color = g_manage_notice_color ? g_manage_notice_color : im_col32(119, 220, 165);
    } else if (dirty) {
        subtitle = "Unsaved changes | Higher in list wins conflicts | Click Save or Apply & Restart.";
        subtitle_color = im_col32(235, 190, 111);
    } else if (g_saved_pending_restart) {
        subtitle = "Load-order changes saved — restart the game (or click Apply & Restart) to activate them.";
        subtitle_color = im_col32(119, 220, 165);
    } else {
        subtitle = "Higher in list = higher priority (wins conflicts) | " +
            std::to_string(preview.enabled_count) + "/" + std::to_string(g_draft_catalog.size()) +
            " enabled | " + std::to_string(preview.effective_total) + " effective overrides";
        if (!preview.conflicts.empty()) {
            subtitle += " | " + std::to_string(preview.conflicts.size()) + " conflict(s)";
        }
    }
    draw_wrapped_line(4, subtitle, avail_w, subtitle_color, font_sz * 0.36f);

    // Primary action bar: Apply & Restart | Save | Reset | Mode toggle
    if (g_game_menu_button("apply & restart##modloader.apply_restart", theme_kind,
                           dirty || g_saved_pending_restart, 0.88f, nullptr)) {
        if (write_pending_mod_config(g_module_directory, g_session_id, GetCurrentProcessId(),
                                     g_draft_catalog, "APPLY_AND_RESTART", g_draft_overlay_mode,
                                     profile_changed, g_draft_profile_name)) {
            g_saved_pending_restart = true;
            g_saved_catalog = g_draft_catalog;
            g_saved_overlay_mode = g_draft_overlay_mode;
            g_saved_profile_name = g_draft_profile_name;
            g_manage_notice = "Applying updated load order and restarting Dirt Town...";
            g_manage_notice_color = im_col32(119, 220, 165);
            log_line("INFO", "UI_APPLY_AND_RESTART session=%s pid=%lu mods=%u mode=%s",
                     g_session_id.c_str(), GetCurrentProcessId(),
                     static_cast<unsigned int>(g_draft_catalog.size()), g_draft_overlay_mode.c_str());
            g_request_native_quit = true;
            g_panel_open = false;
            return;
        }
        g_manage_notice = "Could not save pending load order. Check modloader/ permissions.";
        g_manage_notice_color = im_col32(255, 126, 126);
        log_line("ERROR", "failed to write pending-config for APPLY_AND_RESTART");
    }
    g_menu_same_line(0.0f, font_sz * 0.30f);
    if (g_game_menu_button("save##modloader.save_order", theme_kind, dirty, 0.88f, nullptr)) {
        if (write_pending_mod_config(g_module_directory, g_session_id, GetCurrentProcessId(),
                                     g_draft_catalog, "SAVE", g_draft_overlay_mode,
                                     profile_changed, g_draft_profile_name)) {
            g_saved_pending_restart = true;
            g_saved_catalog = g_draft_catalog;
            g_saved_overlay_mode = g_draft_overlay_mode;
            g_saved_profile_name = g_draft_profile_name;
            g_manage_notice = "Saved load order. Restart the game (or click Apply & Restart) to apply.";
            g_manage_notice_color = im_col32(119, 220, 165);
            log_line("INFO", "UI_CONFIG_SAVED session=%s pid=%lu mods=%u mode=%s",
                     g_session_id.c_str(), GetCurrentProcessId(),
                     static_cast<unsigned int>(g_draft_catalog.size()), g_draft_overlay_mode.c_str());
        } else {
            g_manage_notice = "Could not save pending load order. Check modloader/ permissions.";
            g_manage_notice_color = im_col32(255, 126, 126);
            log_line("ERROR", "failed to write pending-config for SAVE");
        }
    }
    g_menu_same_line(0.0f, font_sz * 0.30f);
    if (g_game_menu_button("reset##modloader.reset_order", theme_kind, false, 0.88f, nullptr)) {
        g_draft_catalog = g_initial_catalog;
        g_draft_overlay_mode = g_overlay_mode;
        g_draft_profile_name = g_profile_name;
        g_manage_notice = "Reverted to this session's initial load order.";
        g_manage_notice_color = im_col32(161, 178, 199);
    }
    g_menu_same_line(0.0f, font_sz * 0.30f);
    const char* mode_btn = g_draft_overlay_mode == "DYNAMIC"
        ? "mode: dynamic##modloader.mode_toggle"
        : "mode: archive##modloader.mode_toggle";
    if (g_game_menu_button(mode_btn, theme_kind, g_draft_overlay_mode == "DYNAMIC", 0.88f, nullptr)) {
        g_draft_overlay_mode = (g_draft_overlay_mode == "DYNAMIC") ? "ARCHIVE" : "DYNAMIC";
        g_manage_notice = g_draft_overlay_mode == "DYNAMIC"
            ? "Switched to DYNAMIC overlay (fast restarts, no data.pack repack) — click Apply & Restart."
            : "Switched to ARCHIVE mode (builds modded data.pack) — click Apply & Restart.";
        g_manage_notice_color = im_col32(235, 190, 111);
    }

    // Secondary bar: Enable All | Disable All | Optional profile switcher
    const ImVec2 subbar_gap{avail_w, font_sz * 0.22f};
    g_ui.dummy(&subbar_gap);
    if (g_game_menu_button("enable all##modloader.enable_all", theme_kind, false, 0.78f, nullptr)) {
        const unsigned int skipped = set_all_draft_mods_enabled(g_draft_catalog, true);
        if (skipped > 0) {
            g_manage_notice = "Enabled valid mods (" + std::to_string(skipped) + " invalid mod(s) kept disabled).";
            g_manage_notice_color = im_col32(235, 190, 111);
        } else {
            g_manage_notice.clear();
        }
    }
    g_menu_same_line(0.0f, font_sz * 0.28f);
    if (g_game_menu_button("disable all##modloader.disable_all", theme_kind, false, 0.78f, nullptr)) {
        set_all_draft_mods_enabled(g_draft_catalog, false);
        g_manage_notice.clear();
    }
    if (!g_available_profiles.empty()) {
        g_menu_same_line(0.0f, font_sz * 0.35f);
        const std::string prof_label = g_draft_profile_name.empty()
            ? "profile: all##modloader.prof_cycle"
            : ("profile: " + to_utf8_lossy(g_draft_profile_name) + "##modloader.prof_cycle");
        if (g_game_menu_button(prof_label.c_str(), theme_kind, !g_draft_profile_name.empty(), 0.78f, nullptr)) {
            cycle_draft_profile(g_draft_catalog, g_available_profiles, g_draft_profile_name);
            g_manage_notice = g_draft_profile_name.empty()
                ? "Profile set to all mods — click Save or Apply & Restart."
                : ("Profile set to " + to_utf8_lossy(g_draft_profile_name) + " — click Save or Apply & Restart.");
            g_manage_notice_color = im_col32(235, 190, 111);
        }
    }

    const ImVec2 bar_gap{avail_w, font_sz * 0.36f};
    g_ui.dummy(&bar_gap);

    const float list_height = std::clamp(font_sz * 15.0f, 200.0f, 395.0f);
    const ImVec2 child_size{avail_w, list_height};
    size_t pending_toggle = std::numeric_limits<size_t>::max();
    size_t pending_move_index = std::numeric_limits<size_t>::max();
    int pending_move_delta = 0;

    if (g_ui.begin_child("##modloader.manage_scroll", &child_size, 0, 0)) {
        const ImVec2 inner_avail = unpack_vec2(g_ui.get_content_region_avail());
        const float card_w = std::max(220.0f, inner_avail.x - 4.0f);
        const float pad_x = font_sz * 0.55f;
        const float pad_y = font_sz * 0.34f;
        const float text_w = std::max(140.0f, card_w - pad_x * 2.0f);
        const float line_gap = font_sz * 0.15f;
        const float btn_row_est = g_cached_button_row_h > 4.0f ? g_cached_button_row_h : font_sz * 1.85f;
        void* const draw_list = g_ui.get_window_draw_list();

        if (!snapshot.mod_data_valid) {
            draw_wrapped_line(2, "No active mod session loaded.", text_w, im_col32(224, 231, 241), font_sz * 0.3f);
        } else if (g_draft_catalog.empty()) {
            draw_wrapped_line(2, "No mod folders found in mods/.", text_w, im_col32(224, 231, 241), font_sz * 0.3f);
        } else {
            for (size_t index = 0; index < g_draft_catalog.size(); ++index) {
                const CatalogMod& mod = g_draft_catalog[index];
                const bool changed = draft_mod_changed(g_initial_catalog, g_draft_catalog, index);
                const bool has_error = !mod.validation_error.empty();
                const bool expanded = g_expanded_mods.count(mod.id) > 0;
                const std::string id_utf8 = to_utf8_lossy(mod.id);
                const std::string name_utf8 = to_utf8_lossy(mod.display_name.empty() ? mod.name : mod.display_name);
                std::string title = "#" + std::to_string(index + 1) + "  " + name_utf8;
                if (!mod.version.empty()) title += " v" + to_utf8_lossy(mod.version);
                title += " [" + id_utf8 + "]";
                if (!mod.in_profile) title += "  (not in profile)";

                std::string meta_line;
                if (!mod.author.empty()) meta_line += "by " + to_utf8_lossy(mod.author);
                if (!mod.description.empty()) {
                    if (!meta_line.empty()) meta_line += " — ";
                    meta_line += to_utf8_lossy(mod.description);
                }

                std::string details;
                uint32_t detail_color = im_col32(161, 178, 199);
                if (has_error) {
                    details = "INVALID: " + to_utf8_lossy(mod.validation_error);
                    detail_color = im_col32(255, 126, 126);
                } else if (!mod.enabled) {
                    details = "DISABLED | " + std::to_string(mod.total_files) + " file(s) (will not load)";
                    detail_color = im_col32(142, 152, 168);
                } else if (!mod.in_profile) {
                    details = "ENABLED (excluded by profile) | " + std::to_string(mod.total_files) + " file(s)";
                    detail_color = im_col32(235, 190, 111);
                } else {
                    const unsigned int wins = preview.winning_counts[index];
                    const unsigned int lost = preview.lost_counts[index];
                    const unsigned int conflicts_won = preview.conflicts_won[index];
                    details = "ENABLED | " + std::to_string(mod.total_files) + " file(s) (" +
                        std::to_string(wins) + " active";
                    if (lost > 0) details += ", " + std::to_string(lost) + " overridden";
                    details += ")";
                    if (conflicts_won > 0) {
                        details += " | wins " + std::to_string(conflicts_won) + " conflict(s)";
                    }
                    if (wins == 0 || lost > 0) detail_color = im_col32(235, 190, 111);
                    else detail_color = im_col32(119, 220, 165);
                }
                if (changed && !has_error) details += " | pending restart";

                // Pre-compute expanded file lines if toggled open.
                std::vector<std::pair<std::string, uint32_t>> file_lines;
                float files_h = 0.0f;
                if (expanded && !mod.files.empty()) {
                    file_lines.reserve(mod.files.size());
                    for (const std::wstring& rel_path : mod.files) {
                        std::string line = "  • " + to_utf8_lossy(rel_path);
                        uint32_t color = im_col32(142, 152, 168);
                        if (mod.enabled && mod.in_profile && !has_error) {
                            const auto win_it = preview.winner_by_path.find(lower_key(rel_path));
                            if (win_it != preview.winner_by_path.end() && win_it->second == index) {
                                line += "  [ACTIVE]";
                                color = im_col32(119, 220, 165);
                            } else if (win_it != preview.winner_by_path.end()) {
                                line += "  [OVERRIDDEN by " + to_utf8_lossy(g_draft_catalog[win_it->second].name) + "]";
                                color = im_col32(235, 190, 111);
                            }
                        } else {
                            line += "  [INACTIVE]";
                        }
                        const float fh = std::max(12.0f, unpack_vec2(g_ui.measure_text(4, line.c_str(), text_w)).y);
                        files_h += fh + line_gap;
                        file_lines.push_back({std::move(line), color});
                    }
                    files_h += font_sz * 0.15f;
                }

                const ImVec2 card_pos = unpack_vec2(g_ui.get_cursor_screen_pos());
                const float h1 = std::max(14.0f, unpack_vec2(g_ui.measure_text(2, title.c_str(), text_w)).y);
                const float h_meta = meta_line.empty()
                    ? 0.0f
                    : std::max(12.0f, unpack_vec2(g_ui.measure_text(4, meta_line.c_str(), text_w)).y) + line_gap;
                const float h2 = std::max(12.0f, unpack_vec2(g_ui.measure_text(4, details.c_str(), text_w)).y);
                const float btn_y = card_pos.y + pad_y + h1 + line_gap + h_meta + h2 + font_sz * 0.25f;
                const float card_h = (btn_y - card_pos.y) + btn_row_est + files_h + pad_y;

                const ImVec2 rect_min{card_pos.x, card_pos.y};
                const ImVec2 rect_max{card_pos.x + card_w, card_pos.y + card_h};
                const uint32_t bg_color = has_error
                    ? im_col32(58, 28, 34, 190)
                    : ((mod.enabled && mod.in_profile) ? im_col32(39, 53, 76, 200) : im_col32(28, 34, 46, 165));
                g_ui.add_rect_filled(draw_list, &rect_min, &rect_max, bg_color, 6.0f, 0);
                if (has_error || changed) {
                    const ImVec2 bar_min{card_pos.x, card_pos.y + 3.0f};
                    const ImVec2 bar_max{card_pos.x + 4.0f, card_pos.y + card_h - 3.0f};
                    const uint32_t bar_color = has_error
                        ? im_col32(255, 110, 110, 240)
                        : im_col32(235, 190, 111, 235);
                    g_ui.add_rect_filled(draw_list, &bar_min, &bar_max, bar_color, 2.0f, 0);
                }

                const uint32_t title_color = has_error
                    ? im_col32(255, 190, 190)
                    : (mod.enabled ? im_col32(243, 247, 252) : im_col32(164, 174, 189));
                float text_y = card_pos.y + pad_y;
                g_ui.draw_text(2, pack_vec2({card_pos.x + pad_x, text_y}), title.c_str(), text_w, title_color);
                text_y += h1 + line_gap;
                if (!meta_line.empty()) {
                    g_ui.draw_text(4, pack_vec2({card_pos.x + pad_x, text_y}),
                                   meta_line.c_str(), text_w, im_col32(174, 192, 214));
                    text_y += h_meta;
                }
                g_ui.draw_text(4, pack_vec2({card_pos.x + pad_x, text_y}), details.c_str(), text_w, detail_color);

                const ImVec2 btn_pos{card_pos.x + pad_x, btn_y};
                g_ui.set_cursor_screen_pos(&btn_pos);
                const std::string id_suffix = encode_hex(id_utf8);
                const std::string toggle_label = (has_error ? "invalid##ml.tog."
                    : (mod.enabled ? "enabled##ml.tog." : "disabled##ml.tog.")) + id_suffix;
                if (g_game_menu_button(toggle_label.c_str(), theme_kind, mod.enabled && !has_error, 0.80f, nullptr)) {
                    if (has_error && !mod.enabled) {
                        g_manage_notice = "Cannot enable " + to_utf8_lossy(mod.name) +
                            ": " + to_utf8_lossy(mod.validation_error);
                        g_manage_notice_color = im_col32(255, 126, 126);
                    } else {
                        pending_toggle = index;
                    }
                }
                if (index > 0) {
                    g_menu_same_line(0.0f, font_sz * 0.28f);
                    const std::string up_label = "up##ml.up." + id_suffix;
                    if (g_game_menu_button(up_label.c_str(), theme_kind, false, 0.80f, nullptr)) {
                        pending_move_index = index;
                        pending_move_delta = -1;
                    }
                }
                if (index + 1 < g_draft_catalog.size()) {
                    g_menu_same_line(0.0f, font_sz * 0.28f);
                    const std::string down_label = "down##ml.dn." + id_suffix;
                    if (g_game_menu_button(down_label.c_str(), theme_kind, false, 0.80f, nullptr)) {
                        pending_move_index = index;
                        pending_move_delta = 1;
                    }
                }
                if (mod.total_files > 0) {
                    g_menu_same_line(0.0f, font_sz * 0.28f);
                    const std::string files_label = (expanded ? "hide files##ml.fl." : ("files (" + std::to_string(mod.total_files) + ")##ml.fl.")) + id_suffix;
                    if (g_game_menu_button(files_label.c_str(), theme_kind, expanded, 0.80f, nullptr)) {
                        if (expanded) g_expanded_mods.erase(mod.id);
                        else g_expanded_mods.insert(mod.id);
                    }
                }

                const ImVec2 after_buttons = unpack_vec2(g_ui.get_cursor_screen_pos());
                const float measured_btn_h = after_buttons.y - btn_y;
                if (measured_btn_h > 6.0f && measured_btn_h < font_sz * 4.0f) {
                    g_cached_button_row_h = measured_btn_h;
                }

                float content_bottom = after_buttons.y;
                if (!file_lines.empty()) {
                    float fy = after_buttons.y + font_sz * 0.15f;
                    for (const auto& [fline, fcolor] : file_lines) {
                        const float fh = std::max(12.0f, unpack_vec2(g_ui.measure_text(4, fline.c_str(), text_w)).y);
                        g_ui.draw_text(4, pack_vec2({card_pos.x + pad_x, fy}), fline.c_str(), text_w, fcolor);
                        fy += fh + line_gap;
                    }
                    content_bottom = fy;
                }

                const float final_bottom = std::max(card_pos.y + card_h, content_bottom + pad_y);
                const ImVec2 next_pos{card_pos.x, final_bottom};
                g_ui.set_cursor_screen_pos(&next_pos);
                const ImVec2 card_gap{card_w, font_sz * 0.25f};
                g_ui.dummy(&card_gap);
            }

            if (!preview.conflicts.empty()) {
                const ImVec2 card_pos = unpack_vec2(g_ui.get_cursor_screen_pos());
                const std::string conflict_header = "Conflict preview (" +
                    std::to_string(preview.conflicts.size()) + " shared file(s))";
                std::vector<std::string> lines;
                lines.reserve(preview.conflicts.size());
                float body_h = 0.0f;
                for (const DraftConflict& conflict : preview.conflicts) {
                    std::string line = to_utf8_lossy(conflict.path) + " -> " + to_utf8_lossy(conflict.winner) + " (overrides ";
                    for (size_t i = 0; i < conflict.losers.size(); ++i) {
                        if (i > 0) line += ", ";
                        line += to_utf8_lossy(conflict.losers[i]);
                    }
                    line += ")";
                    body_h += std::max(12.0f, unpack_vec2(g_ui.measure_text(4, line.c_str(), text_w)).y) + line_gap;
                    lines.push_back(std::move(line));
                }
                const float h1 = std::max(14.0f, unpack_vec2(g_ui.measure_text(2, conflict_header.c_str(), text_w)).y);
                const float card_h = pad_y * 2.0f + h1 + line_gap + body_h;
                const ImVec2 rect_min{card_pos.x, card_pos.y};
                const ImVec2 rect_max{card_pos.x + card_w, card_pos.y + card_h};
                g_ui.add_rect_filled(draw_list, &rect_min, &rect_max, im_col32(46, 39, 32, 185), 6.0f, 0);
                g_ui.draw_text(2, pack_vec2({card_pos.x + pad_x, card_pos.y + pad_y}),
                               conflict_header.c_str(), text_w, im_col32(235, 190, 111));
                float y = card_pos.y + pad_y + h1 + line_gap;
                for (const std::string& line : lines) {
                    const float lh = std::max(12.0f, unpack_vec2(g_ui.measure_text(4, line.c_str(), text_w)).y);
                    g_ui.draw_text(4, pack_vec2({card_pos.x + pad_x, y}), line.c_str(), text_w, im_col32(226, 232, 240));
                    y += lh + line_gap;
                }
                const ImVec2 step{card_w, card_h + font_sz * 0.25f};
                g_ui.dummy(&step);
            }
        }
    }
    g_ui.end_child();

    if (pending_toggle < g_draft_catalog.size()) {
        toggle_draft_mod(g_draft_catalog, pending_toggle);
        g_manage_notice.clear();
    } else if (pending_move_index < g_draft_catalog.size() && pending_move_delta != 0) {
        move_draft_mod(g_draft_catalog, pending_move_index, pending_move_delta);
        g_manage_notice.clear();
    }
}

void render_diagnostics_tab(const LiveUiSnapshot& snapshot, float avail_w, float font_sz, int theme_kind) {
    std::string subtitle;
    uint32_t subtitle_color = im_col32(161, 178, 199);
    if (!snapshot.mod_data_valid) {
        subtitle = "Mod session information is unavailable.";
    } else if (snapshot.api_state == "UNSUPPORTED_BUILD") {
        subtitle = "Resource API does not support this game executable.";
        subtitle_color = im_col32(235, 190, 111);
    } else if (snapshot.api_state != "ACTIVE") {
        subtitle = "Resource API unavailable (" + snapshot.api_state + ").";
        subtitle_color = im_col32(235, 190, 111);
    } else {
        subtitle = "API active | read OK " + std::to_string(snapshot.counts.confirmed) +
            " | errors " + std::to_string(snapshot.counts.errors) +
            " | pending " + std::to_string(snapshot.counts.pending) + "/" +
            std::to_string(snapshot.counts.total) + " | mod calls " +
            std::to_string(snapshot.mod_resource_calls) + " | parser errors " +
            std::to_string(snapshot.parser_errors_total);
        if (snapshot.counts.errors > 0 || snapshot.parser_errors_total > 0)
            subtitle_color = im_col32(255, 126, 126);
        else if (snapshot.counts.pending > 0)
            subtitle_color = im_col32(235, 190, 111);
        else
            subtitle_color = im_col32(119, 220, 165);
    }
    draw_wrapped_line(4, subtitle, avail_w, subtitle_color, font_sz * 0.42f);

    static constexpr const char* kFilterLabels[4] = {
        "all##modloader.filter_all",
        "errors##modloader.filter_errors",
        "not used##modloader.filter_pending",
        "read ok##modloader.filter_ok",
    };
    for (int index = 0; index < 4; ++index) {
        if (index > 0) g_menu_same_line(0.0f, font_sz * 0.35f);
        if (g_game_menu_button(kFilterLabels[index], theme_kind, g_status_filter == index, 0.90f, nullptr)) {
            g_status_filter = index;
        }
    }

    const ImVec2 filter_gap{avail_w, font_sz * 0.42f};
    g_ui.dummy(&filter_gap);

    const float list_height = std::clamp(font_sz * 16.5f, 210.0f, 420.0f);
    const ImVec2 child_size{avail_w, list_height};
    if (g_ui.begin_child("##modloader.mods_scroll", &child_size, 0, 0)) {
        const ImVec2 inner_avail = unpack_vec2(g_ui.get_content_region_avail());
        const float card_w = std::max(220.0f, inner_avail.x - 4.0f);
        const float pad_x = font_sz * 0.55f;
        const float pad_y = font_sz * 0.35f;
        const float text_w = std::max(140.0f, card_w - pad_x * 2.0f);
        const float line_gap = font_sz * 0.16f;
        void* const draw_list = g_ui.get_window_draw_list();

        const std::vector<int> rows = filtered_snapshot_rows(snapshot, g_status_filter);
        if (!snapshot.mod_data_valid) {
            draw_wrapped_line(2, "No active mod session loaded.", text_w, im_col32(224, 231, 241), font_sz * 0.3f);
        } else if (rows.empty()) {
            const char* empty_msg = (snapshot.mods.empty() && snapshot.resources.empty())
                ? "No active mods for this session."
                : "No resources match this status filter.";
            draw_wrapped_line(2, empty_msg, text_w, im_col32(224, 231, 241), font_sz * 0.3f);
        } else {
            const std::string source_label = snapshot.overlay_mode == "DYNAMIC" ? "mods/" : "data.pack";
            for (const int row_index : rows) {
                const ImVec2 card_pos = unpack_vec2(g_ui.get_cursor_screen_pos());
                if (row_index < static_cast<int>(snapshot.mods.size())) {
                    const ActiveMod& mod = snapshot.mods[static_cast<size_t>(row_index)];
                    const std::string title = to_utf8_lossy(mod.name) + " [" + to_utf8_lossy(mod.id) + "]";
                    std::string details;
                    uint32_t detail_color = im_col32(161, 178, 199);
                    if (snapshot.api_state != "ACTIVE") {
                        details = source_label + " | resource API unavailable";
                    } else if (mod.overrides == 0) {
                        details = "No winning resource overrides";
                    } else {
                        details = source_label + " | overrides " + std::to_string(mod.overrides) +
                            " | read OK " + std::to_string(mod.confirmed) +
                            " | read errors " + std::to_string(mod.errors) +
                            " | not requested " + std::to_string(mod.pending) +
                            " | parser errors " + std::to_string(mod.parser_errors);
                        if (mod.errors > 0 || mod.parser_errors > 0) detail_color = im_col32(255, 126, 126);
                        else if (mod.pending > 0) detail_color = im_col32(235, 190, 111);
                        else detail_color = im_col32(119, 220, 165);
                    }
                    const float h1 = std::max(14.0f, unpack_vec2(g_ui.measure_text(2, title.c_str(), text_w)).y);
                    const float h2 = std::max(12.0f, unpack_vec2(g_ui.measure_text(4, details.c_str(), text_w)).y);
                    const float card_h = pad_y * 2.0f + h1 + line_gap + h2;
                    const ImVec2 rect_min{card_pos.x, card_pos.y};
                    const ImVec2 rect_max{card_pos.x + card_w, card_pos.y + card_h};
                    g_ui.add_rect_filled(draw_list, &rect_min, &rect_max, im_col32(39, 53, 76, 195), 6.0f, 0);
                    g_ui.draw_text(2, pack_vec2({card_pos.x + pad_x, card_pos.y + pad_y}),
                                   title.c_str(), text_w, im_col32(243, 247, 252));
                    g_ui.draw_text(4, pack_vec2({card_pos.x + pad_x, card_pos.y + pad_y + h1 + line_gap}),
                                   details.c_str(), text_w, detail_color);
                    const ImVec2 step{card_w, card_h + font_sz * 0.25f};
                    g_ui.dummy(&step);
                } else {
                    const LiveResourceSnapshot& entry = snapshot.resources[
                        static_cast<size_t>(row_index) - snapshot.mods.size()];
                    const ActiveResource& resource = entry.resource;
                    const std::string path_text = to_utf8_lossy(resource.path);
                    std::string details;
                    uint32_t detail_color = im_col32(161, 178, 199);
                    if (snapshot.api_state != "ACTIVE") {
                        details = "Resource API unavailable for this build or session";
                    } else if (resource.state == "READ_OK") {
                        details = "READ_OK";
                        detail_color = im_col32(119, 220, 165);
                    } else if (resource.state == "READ_ERROR") {
                        details = "READ_ERROR";
                        detail_color = im_col32(255, 126, 126);
                    } else if (resource.state == "READ_OK_WITH_ERRORS") {
                        details = "READ_OK_WITH_ERRORS";
                        detail_color = im_col32(235, 190, 111);
                    } else {
                        details = "NOT_ACCESSED";
                        detail_color = im_col32(235, 190, 111);
                    }
                    details += " | attempts " + std::to_string(resource.attempts) +
                        " (ok " + std::to_string(resource.successes) +
                        ", errors " + std::to_string(resource.failures) + ") | parser " +
                        std::to_string(resource.parser_errors);
                    if (resource.parser_errors > 0) detail_color = im_col32(255, 126, 126);

                    const RuntimeEvent* latest = entry.has_event ? &entry.latest_event : nullptr;
                    const std::string event_line = to_utf8_lossy(runtime_event_text(latest));
                    const uint32_t event_color = colorref_to_imcol32(runtime_event_color(latest));

                    const float indent = font_sz * 0.45f;
                    const float res_card_w = std::max(180.0f, card_w - indent);
                    const float res_text_w = std::max(120.0f, res_card_w - pad_x * 2.0f);
                    const float h1 = std::max(13.0f, unpack_vec2(g_ui.measure_text(2, path_text.c_str(), res_text_w)).y);
                    const float h2 = std::max(12.0f, unpack_vec2(g_ui.measure_text(4, details.c_str(), res_text_w)).y);
                    const float h3 = std::max(12.0f, unpack_vec2(g_ui.measure_text(4, event_line.c_str(), res_text_w)).y);
                    const float card_h = pad_y * 2.0f + h1 + line_gap + h2 + line_gap + h3;

                    const ImVec2 rect_min{card_pos.x + indent, card_pos.y};
                    const ImVec2 rect_max{card_pos.x + indent + res_card_w, card_pos.y + card_h};
                    g_ui.add_rect_filled(draw_list, &rect_min, &rect_max, im_col32(30, 42, 62, 175), 5.0f, 0);
                    g_ui.draw_text(2, pack_vec2({rect_min.x + pad_x, rect_min.y + pad_y}),
                                   path_text.c_str(), res_text_w, im_col32(236, 242, 250));
                    g_ui.draw_text(4, pack_vec2({rect_min.x + pad_x, rect_min.y + pad_y + h1 + line_gap}),
                                   details.c_str(), res_text_w, detail_color);
                    g_ui.draw_text(4, pack_vec2({rect_min.x + pad_x, rect_min.y + pad_y + h1 + line_gap + h2 + line_gap}),
                                   event_line.c_str(), res_text_w, event_color);
                    const ImVec2 step{card_w, card_h + font_sz * 0.22f};
                    g_ui.dummy(&step);
                }
            }
        }
    }
    g_ui.end_child();
}

void render_native_mods_panel() {
    try {
        const uint32_t flags = g_ui.settings_setup();
        const bool visible = g_ui.imgui_begin("mods##modloader.mods_panel", nullptr, static_cast<int>(flags));
        if (visible) {
            alignas(16) unsigned char frame_state[128]{};
            g_ui.panel_frame_begin(frame_state, 0, 0.6f, true, false);

            const LiveUiSnapshot snapshot = capture_live_ui_snapshot();
            const ImVec2 avail = unpack_vec2(g_ui.get_content_region_avail());
            const float avail_w = std::max(260.0f, avail.x);
            const float font_sz = std::max(12.0f, g_ui.get_font_size());
            const ImVec2 header_pos = unpack_vec2(g_ui.get_cursor_screen_pos());

            const std::string mode_label = snapshot.overlay_mode == "DYNAMIC" ? "DYNAMIC OVERLAY" : "ARCHIVE MODE";
            std::string header_sub;
            if (!snapshot.mod_data_valid) {
                header_sub = "SESSION UNAVAILABLE";
            } else if (g_has_catalog) {
                const unsigned int enabled_now = static_cast<unsigned int>(std::count_if(
                    g_draft_catalog.begin(), g_draft_catalog.end(),
                    [](const CatalogMod& item) { return item.enabled; }));
                header_sub = mode_label + " | " + std::to_string(enabled_now) + "/" +
                    std::to_string(g_draft_catalog.size()) + " ENABLED";
                if (!g_draft_profile_name.empty()) {
                    header_sub += " | PROFILE: " + to_utf8_lossy(g_draft_profile_name);
                }
            } else {
                header_sub = mode_label + " | " + std::to_string(snapshot.mods.size()) + " MODS";
            }
            g_ui.panel_header("MODS", avail_w, header_sub.c_str(), 0, font_sz * 1.4f, 4);
            const ImVec2 after_header = unpack_vec2(g_ui.get_cursor_screen_pos());

            const ImVec2 close_pos{header_pos.x + avail_w - font_sz * 1.35f, header_pos.y};
            g_ui.set_cursor_screen_pos(&close_pos);
            if (g_ui.close_button("close##modloader.mods_close")) {
                g_panel_open = false;
            }
            g_ui.set_cursor_screen_pos(&after_header);

            const int theme_kind = g_ui.panel_theme_kind();
            if (g_has_catalog) {
                if (g_game_menu_button("load order##modloader.tab_manage", theme_kind, g_panel_tab == 0, 0.94f, nullptr)) {
                    g_panel_tab = 0;
                }
                g_menu_same_line(0.0f, font_sz * 0.35f);
                if (g_game_menu_button("diagnostics##modloader.tab_diag", theme_kind, g_panel_tab == 1, 0.94f, nullptr)) {
                    g_panel_tab = 1;
                }
                const ImVec2 tab_gap{avail_w, font_sz * 0.35f};
                g_ui.dummy(&tab_gap);
            } else {
                g_panel_tab = 1;
            }

            if (g_panel_tab == 0 && g_has_catalog) {
                render_manage_tab(snapshot, avail_w, font_sz, theme_kind);
            } else {
                render_diagnostics_tab(snapshot, avail_w, font_sz, theme_kind);
            }

            const ImVec2 footer_gap{avail_w, font_sz * 0.30f};
            g_ui.dummy(&footer_gap);
            const char* footer = (g_panel_tab == 0 && g_has_catalog)
                ? "DirtTown ModLoader v" MODLOADER_VERSION " | Saved to modloader/load-order.toml (overrides mod.toml defaults)."
                : (snapshot.parser_hook_state == "ACTIVE"
                    ? "DirtTown ModLoader v" MODLOADER_VERSION " | Matching fatal diagnostics link to modded files; no report is not parser proof."
                    : "DirtTown ModLoader v" MODLOADER_VERSION " | Parser diagnostics are unavailable for this build or hook session.");
            g_ui.panel_footer(footer);

            g_ui.panel_frame_end(frame_state);
        }
        g_ui.imgui_end();
    } catch (...) {
        g_panel_open = false;
    }
}

DWORD WINAPI hook_thread(void*) {
    if (!read_session_metadata()) {
        log_line("ERROR", "active-mods.tsv is missing or invalid; hook will not be installed");
        return 1;
    }
    g_resource_status_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!g_resource_status_event) {
        g_resource_api_state = "HOOK_FAILED";
        log_line("ERROR", "could not create resource API status event (%lu)", GetLastError());
    } else {
        install_resource_api();
    }
    if (g_resource_api_state == "ACTIVE") {
        install_parser_diagnostic_hook();
        if (g_native_menu_requested && install_native_menu()) {
            g_native_menu_active.store(true, std::memory_order_release);
        }
    } else {
        g_parser_hook_state = g_resource_api_state == "UNSUPPORTED_BUILD" ? "UNSUPPORTED_BUILD" : "HOOK_FAILED";
    }
    g_resource_status_dirty.store(true, std::memory_order_release);
    HANDLE status_thread = CreateThread(nullptr, 0, resource_status_writer_thread, nullptr, 0, nullptr);
    if (!status_thread) {
        g_resource_api_state = "HOOK_FAILED";
        log_line("ERROR", "could not start resource API status writer (%lu)", GetLastError());
    } else {
        CloseHandle(status_thread);
        if (g_resource_status_event) SetEvent(g_resource_status_event);
    }
    if (write_hook_ready(g_module_directory)) {
        log_line("INFO", "hook handshake ready (session=%s, pid=%lu, resource API=%s, native menu=%s)",
                 g_session_id.c_str(), GetCurrentProcessId(), g_resource_api_state.c_str(),
                 g_native_menu_active.load(std::memory_order_acquire) ? "ACTIVE" : "INACTIVE");
    } else {
        log_line("WARN", "hook handshake file could not be written (session=%s)", g_session_id.c_str());
    }
    return 0;
}

} // namespace

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = instance;
        DisableThreadLibraryCalls(instance);
        HANDLE thread = CreateThread(nullptr, 0, hook_thread, nullptr, 0, nullptr);
        if (thread) CloseHandle(thread);
    }
    return TRUE;
}
