#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <bcrypt.h>

#include "third_party/minhook/include/MinHook.h"

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <cstdint>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

constexpr int kBadgeWidth = 246;
constexpr int kBadgeHeight = 48;
constexpr int kPanelWidth = 560;
constexpr int kPanelGap = 12;
constexpr int kResourceRowHeight = 48;

struct ActiveMod {
    std::wstring id;
    std::wstring name;
    unsigned int overrides = 0;
    unsigned int confirmed = 0;
    unsigned int errors = 0;
    unsigned int pending = 0;
    unsigned int observed = 0;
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
};

struct RuntimeCounts {
    unsigned int confirmed = 0;
    unsigned int errors = 0;
    unsigned int pending = 0;
    unsigned int observed = 0;
    unsigned int total = 0;
};

HMODULE g_module = nullptr;
std::wstring g_log_path;
std::wstring g_module_directory;
std::wstring g_game_data_prefix;
std::string g_session_id;
std::string g_archive_hash;
std::vector<ActiveMod> g_mods;
std::vector<ActiveResource> g_resources;
std::unordered_map<std::wstring, size_t> g_resource_index;
std::mutex g_state_mutex;
bool g_mod_data_valid = false;
bool g_panel_open = false;
int g_scroll_offset = 0;
bool g_runtime_status_valid = false;
std::string g_runtime_state = "INITIALIZING";
RuntimeCounts g_runtime_counts;
unsigned long long g_runtime_hook_calls = 0;
unsigned long long g_runtime_mod_resource_calls = 0;
std::string g_game_executable_hash;
std::atomic<unsigned long long> g_resource_open_calls{0};
std::atomic<unsigned long long> g_mod_resource_open_calls{0};
std::atomic<bool> g_resource_status_dirty{false};
HANDLE g_resource_status_event = nullptr;

constexpr uintptr_t kResourceOpenRva = 0x00D1B030;
constexpr char kSupportedGameSha256[] =
    "d8fddd701778b9c4e19ffeedc68243d49bac983c87e6900cc6d14f6997c0e898";
constexpr char kResourceApiMagic[] = "DIRTTOWN_RESOURCE_API_V1";

using ResourceOpenFunction = uintptr_t(__fastcall*)(const void*, void**);
ResourceOpenFunction g_original_resource_open = nullptr;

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
    const unsigned long long parsed = std::strtoull(text.c_str(), &end, 10);
    if (!end || *end != '\0') return false;
    value = parsed;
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
        "\nPID\t" + std::to_string(pid) + "\nSTATE\tREADY\nVERSION\t0.8.0\nRESOURCE_API\t" +
        g_runtime_state + "\n";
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
    if (lines.empty() || lines.front() != "DIRTTOWN_MODS_V3") return false;

    std::vector<ActiveMod> parsed_mods;
    std::vector<ActiveResource> parsed_resources;
    std::wstring parsed_log_path;
    std::string parsed_session_id;
    std::string parsed_archive_hash;
    bool have_session = false;
    bool have_archive = false;
    bool have_log = false;
    std::set<std::wstring> seen_mods;
    std::set<std::wstring> seen_ids;
    std::set<std::wstring> seen_paths;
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
            if (fields.size() != 5 || !decode_hex(fields[1], decoded) ||
                !utf8_to_wide(decoded, path) || !valid_relative_path(path) ||
                !seen_paths.insert(lower_key(path)).second || !decode_hex(fields[2], id_text) ||
                !utf8_to_wide(id_text, id) || id.empty() || !decode_hex(fields[3], name_text) ||
                !utf8_to_wide(name_text, mod) || mod.empty() || !valid_hex(fields[4], 64)) return false;
            parsed_resources.push_back({std::move(path), std::move(id), std::move(mod), fields[4], "NOT_ACCESSED"});
        } else {
            return false;
        }
    }
    if (!have_session || !have_archive || !have_log) return false;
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
    g_session_id = std::move(parsed_session_id);
    g_archive_hash = std::move(parsed_archive_hash);
    g_mods = std::move(parsed_mods);
    g_resources = std::move(parsed_resources);
    g_resource_index.clear();
    for (size_t index = 0; index < g_resources.size(); ++index) {
        g_resource_index.emplace(lower_key(g_resources[index].path), index);
    }
    g_mod_data_valid = true;
    log_line("INFO", "session metadata loaded (session=%s, %u active mods, archive sha256=%s)",
             g_session_id.c_str(), static_cast<unsigned int>(g_mods.size()), g_archive_hash.c_str());
    return true;
}

std::wstring resource_api_status_path() {
    return g_module_directory + L"\\resource-api." +
        std::to_wstring(GetCurrentProcessId()) + L".tsv";
}

bool write_resource_api_status() {
    std::string payload = std::string(kResourceApiMagic) + "\nSESSION\t" + g_session_id +
        "\nPID\t" + std::to_string(GetCurrentProcessId()) + "\nSTATE\t" + g_runtime_state +
        "\nARCHIVE\t" + g_archive_hash + "\nGAME\t" + g_game_executable_hash +
        "\nHOOK_CALLS\t" + std::to_string(g_resource_open_calls.load()) +
        "\nMOD_RESOURCE_CALLS\t" + std::to_string(g_mod_resource_open_calls.load()) + "\n";

    std::vector<RuntimeCounts> mod_counts(g_mods.size());
    RuntimeCounts summary;
    {
        std::lock_guard<std::mutex> guard(g_state_mutex);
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

void record_resource_open(const void* game_path, bool success) {
    g_resource_open_calls.fetch_add(1, std::memory_order_relaxed);
    std::string raw;
    std::wstring relative;
    if (!read_game_string_view(game_path, raw) || !resource_relative_path(raw, relative)) return;
    const auto found = g_resource_index.find(lower_key(relative));
    if (found == g_resource_index.end()) return;
    g_mod_resource_open_calls.fetch_add(1, std::memory_order_relaxed);

    {
        std::lock_guard<std::mutex> guard(g_state_mutex);
        ActiveResource& resource = g_resources[found->second];
        ++resource.attempts;
        if (success) ++resource.successes;
        else ++resource.failures;
        resource.state = resource_state(resource);
    }
    g_resource_status_dirty.store(true, std::memory_order_relaxed);
    if (g_resource_status_event) SetEvent(g_resource_status_event);
}

uintptr_t __fastcall resource_open_detour(const void* game_path, void** output) {
    const uintptr_t result = g_original_resource_open(game_path, output);
    record_resource_open(game_path, (result & 0xFFu) != 0);
    return result;
}

bool install_resource_api() {
    std::wstring executable(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (!length || length >= executable.size()) {
        g_runtime_state = "HOOK_FAILED";
        log_line("ERROR", "could not resolve the game executable path for resource API");
        return false;
    }
    executable.resize(length);
    if (!sha256_file(executable, g_game_executable_hash)) {
        g_runtime_state = "UNSUPPORTED_BUILD";
        log_line("WARN", "could not verify the game executable; resource API was not installed");
        return false;
    }
    if (g_game_executable_hash != kSupportedGameSha256) {
        g_runtime_state = "UNSUPPORTED_BUILD";
        log_line("WARN", "unsupported game executable SHA-256=%s; resource API was not installed",
                 g_game_executable_hash.c_str());
        return false;
    }

    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    void* target = reinterpret_cast<void*>(base + kResourceOpenRva);
    MH_STATUS status = MH_Initialize();
    if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED) {
        g_runtime_state = "HOOK_FAILED";
        log_line("ERROR", "MinHook initialization failed (%d)", static_cast<int>(status));
        return false;
    }
    status = MH_CreateHook(target, reinterpret_cast<void*>(&resource_open_detour),
        reinterpret_cast<void**>(&g_original_resource_open));
    if (status != MH_OK) {
        g_runtime_state = "HOOK_FAILED";
        log_line("ERROR", "resource API hook creation failed (%d)", static_cast<int>(status));
        return false;
    }
    status = MH_EnableHook(target);
    if (status != MH_OK) {
        MH_RemoveHook(target);
        g_runtime_state = "HOOK_FAILED";
        log_line("ERROR", "resource API hook activation failed (%d)", static_cast<int>(status));
        return false;
    }
    g_runtime_state = "ACTIVE";
    log_line("INFO", "resource API active (function RVA=0x%08llX, game SHA-256=%s)",
             static_cast<unsigned long long>(kResourceOpenRva), g_game_executable_hash.c_str());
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
    if (lines.empty() || lines.front() != kResourceApiMagic) return false;

    std::string state;
    std::string session_id;
    std::string archive_hash;
    std::string game_hash;
    unsigned int status_pid = 0;
    unsigned long long hook_calls = 0;
    unsigned long long mod_resource_calls = 0;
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
    std::vector<RuntimeCounts> parsed_mods(g_mods.size());
    std::vector<bool> seen_mods(g_mods.size(), false);
    std::vector<std::string> resource_states(g_resources.size());
    std::vector<unsigned int> attempts(g_resources.size(), 0);
    std::vector<unsigned int> successes(g_resources.size(), 0);
    std::vector<unsigned int> failures(g_resources.size(), 0);
    std::vector<bool> seen_resources(g_resources.size(), false);
    for (size_t index = 1; index < lines.size(); ++index) {
        if (lines[index].empty()) continue;
        const std::vector<std::string> fields = split_fields(lines[index]);
        if (fields[0] == "SESSION") {
            if (fields.size() != 2 || have_session || !valid_hex(fields[1], 32)) return false;
            session_id = fields[1];
            have_session = true;
        } else if (fields[0] == "PID") {
            if (fields.size() != 2 || have_pid || !parse_count(fields[1], status_pid)) return false;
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
        } else if (fields[0] == "SUMMARY") {
            if (fields.size() != 7 || have_summary ||
                !parse_count(fields[1], summary.confirmed) ||
                !parse_count(fields[2], summary.errors) ||
                !parse_count(fields[3], summary.pending) ||
                !parse_count(fields[4], summary.observed) ||
                !parse_count(fields[5], summary.total) ||
                !parse_count(fields[6], session_errors)) return false;
            have_summary = true;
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
        } else {
            return false;
        }
    }

    if (!have_session || session_id != g_session_id || !have_pid ||
        status_pid != GetCurrentProcessId() || !have_state || !have_archive ||
        archive_hash != g_archive_hash || !have_game || !have_calls || !have_mod_resource_calls || !have_summary) return false;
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
            g_mods[index].observed != derived[index].observed;
        g_mods[index].confirmed = derived[index].confirmed;
        g_mods[index].errors = derived[index].errors;
        g_mods[index].pending = derived[index].pending;
        g_mods[index].observed = derived[index].observed;
    }
    for (size_t index = 0; index < g_resources.size(); ++index) {
        changed = changed || g_resources[index].state != resource_states[index] ||
            g_resources[index].attempts != attempts[index] || g_resources[index].successes != successes[index] ||
            g_resources[index].failures != failures[index];
        g_resources[index].state = std::move(resource_states[index]);
        g_resources[index].attempts = attempts[index];
        g_resources[index].successes = successes[index];
        g_resources[index].failures = failures[index];
    }
    g_runtime_state = std::move(state);
    g_runtime_counts = summary;
    g_runtime_hook_calls = hook_calls;
    g_runtime_mod_resource_calls = mod_resource_calls;
    g_runtime_status_valid = true;
    return changed;
}

void draw_fill(HDC dc, const RECT& rect, COLORREF color, int radius = 8) {
    HBRUSH brush = CreateSolidBrush(color);
    HPEN pen = CreatePen(PS_SOLID, 1, color);
    HGDIOBJ old_brush = SelectObject(dc, brush);
    HGDIOBJ old_pen = SelectObject(dc, pen);
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, radius, radius);
    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);
    DeleteObject(brush);
    DeleteObject(pen);
}

void draw_text(HDC dc, const std::wstring& text, RECT rect, COLORREF color,
               int font_height, int weight, UINT flags = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS) {
    HFONT font = CreateFontW(-font_height, 0, 0, 0, weight, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    HGDIOBJ old_font = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &rect, flags);
    SelectObject(dc, old_font);
    DeleteObject(font);
}

RECT badge_rect(int width) {
    const int badge_width = std::min(kBadgeWidth, width);
    return {width - badge_width, 0, width, kBadgeHeight};
}

RECT panel_rect(int width, int height) {
    return {0, kBadgeHeight + kPanelGap, width, height};
}

int tracked_row_count() {
    return static_cast<int>(g_mods.size() + g_resources.size());
}

int visible_status_rows(const RECT& panel) {
    const int row_top = panel.top + 82;
    const int footer_top = panel.bottom - 54;
    return std::max(0, (footer_top - row_top) / kResourceRowHeight);
}

void draw_overlay(HDC dc, int width, int height) {
    std::lock_guard<std::mutex> guard(g_state_mutex);
    RECT all{0, 0, width, height};
    HBRUSH background = CreateSolidBrush(RGB(18, 27, 43));
    FillRect(dc, &all, background);
    DeleteObject(background);

    const RECT badge = badge_rect(width);
    draw_fill(dc, badge, RGB(24, 34, 53), 9);
    RECT badge_label{badge.left + 14, badge.top + 2, badge.right - 84, badge.bottom - 2};
    draw_text(dc, L"MOD LIST", badge_label, RGB(223, 232, 245), 17, FW_SEMIBOLD);
    RECT count_rect{badge.right - 78, badge.top + 2, badge.right - 12, badge.bottom - 2};
    const std::wstring count = g_mod_data_valid ? std::to_wstring(g_mods.size()) : L"?";
    draw_text(dc, L"MODS " + count, count_rect, RGB(99, 218, 204), 14, FW_BOLD,
              DT_SINGLELINE | DT_VCENTER | DT_RIGHT);

    if (!g_panel_open) return;
    const RECT panel = panel_rect(width, height);
    draw_fill(dc, panel, RGB(24, 34, 53), 11);
    RECT title{panel.left + 18, panel.top + 10, panel.right - 58, panel.top + 42};
    draw_text(dc, L"MOD TRACKING", title, RGB(243, 247, 252), 21, FW_BOLD);
    RECT close{panel.right - 44, panel.top + 8, panel.right - 10, panel.top + 42};
    draw_fill(dc, close, RGB(42, 56, 79), 7);
    draw_text(dc, L"X", close, RGB(220, 228, 239), 15, FW_BOLD);

    std::wstring subtitle;
    COLORREF subtitle_color = RGB(161, 178, 199);
    if (!g_mod_data_valid) {
        subtitle = L"Mod session information is unavailable";
    } else if (!g_runtime_status_valid) {
        subtitle = L"Waiting for the game's resource API...";
        subtitle_color = RGB(235, 190, 111);
    } else if (g_runtime_state == "UNSUPPORTED_BUILD") {
        subtitle = L"Resource API does not support this game executable";
        subtitle_color = RGB(235, 190, 111);
    } else if (g_runtime_state == "HOOK_FAILED") {
        subtitle = L"Resource API hook failed; archive contents remain verified";
        subtitle_color = RGB(235, 190, 111);
    } else {
        subtitle = L"Resource API active | read ok " + std::to_wstring(g_runtime_counts.confirmed) +
            L" | read errors " + std::to_wstring(g_runtime_counts.errors) +
            L" | not requested " + std::to_wstring(g_runtime_counts.pending) + L" / " +
            std::to_wstring(g_runtime_counts.total) + L" | mod resource calls " +
            std::to_wstring(g_runtime_mod_resource_calls);
        if (g_runtime_counts.errors > 0) subtitle_color = RGB(255, 126, 126);
        else if (g_runtime_counts.pending > 0) subtitle_color = RGB(235, 190, 111);
        else subtitle_color = RGB(119, 220, 165);
    }
    RECT subtitle_rect{panel.left + 18, panel.top + 46, panel.right - 14, panel.top + 72};
    draw_text(dc, subtitle, subtitle_rect, subtitle_color, 13, FW_NORMAL);

    const int row_top = panel.top + 82;
    const int footer_top = panel.bottom - 54;
    const int row_count = tracked_row_count();
    const int rows_visible = visible_status_rows(panel);
    if (g_mod_data_valid && row_count == 0) {
        RECT empty_rect{panel.left + 18, row_top, panel.right - 16, footer_top};
        draw_text(dc, L"No active mods for this session.", empty_rect,
            RGB(224, 231, 241), 15, FW_NORMAL, DT_LEFT | DT_TOP | DT_WORDBREAK);
    } else if (g_mod_data_valid) {
        const int maximum = std::max(0, row_count - rows_visible);
        g_scroll_offset = std::clamp(g_scroll_offset, 0, maximum);
        const int end = std::min(row_count, g_scroll_offset + rows_visible);
        int y = row_top;
        for (int index = g_scroll_offset; index < end; ++index, y += kResourceRowHeight) {
            RECT row{panel.left + 10, y, panel.right - 10, y + 44};
            if (index < static_cast<int>(g_mods.size())) {
                const ActiveMod& mod = g_mods[static_cast<size_t>(index)];
                draw_fill(dc, row, RGB(39, 53, 76), 7);
                RECT name_rect{row.left + 12, row.top + 2, row.right - 10, row.top + 22};
                draw_text(dc, mod.name + L" [" + mod.id + L"]", name_rect,
                    RGB(243, 247, 252), 13, FW_SEMIBOLD);
                RECT detail_rect{row.left + 12, row.top + 22, row.right - 10, row.bottom - 2};
                std::wstring details;
                COLORREF detail_color = RGB(161, 178, 199);
                if (!g_runtime_status_valid) {
                    details = L"loaded in active data.pack; waiting for resource API";
                } else if (g_runtime_state != "ACTIVE") {
                    details = L"loaded in active data.pack; runtime resource API unavailable";
                } else if (mod.overrides == 0) {
                    details = L"active mod tracked; no effective resource overrides";
                } else {
                    details = L"loaded in active data.pack: " + std::to_wstring(mod.overrides) +
                        L" | game read ok " + std::to_wstring(mod.confirmed) +
                        L" | read errors " + std::to_wstring(mod.errors) +
                        L" | not requested " + std::to_wstring(mod.pending);
                    if (mod.errors > 0) detail_color = RGB(255, 126, 126);
                    else if (mod.pending > 0) detail_color = RGB(235, 190, 111);
                    else detail_color = RGB(119, 220, 165);
                }
                draw_text(dc, details, detail_rect, detail_color, 11, FW_NORMAL);
            } else {
                const ActiveResource& resource = g_resources[static_cast<size_t>(index) - g_mods.size()];
                draw_fill(dc, row, RGB(32, 45, 67), 7);
                RECT path_rect{row.left + 12, row.top + 2, row.right - 10, row.top + 22};
                draw_text(dc, resource.path, path_rect, RGB(243, 247, 252), 13, FW_SEMIBOLD);
                RECT detail_rect{row.left + 12, row.top + 22, row.right - 10, row.bottom - 2};
                std::wstring details = resource.mod + L" [" + resource.mod_id + L"] | ";
                COLORREF detail_color = RGB(161, 178, 199);
                if (!g_runtime_status_valid) {
                    details += L"loaded in active data.pack; waiting for resource API";
                } else if (g_runtime_state != "ACTIVE") {
                    details += L"loaded in active data.pack; runtime resource API unavailable";
                } else if (resource.state == "READ_OK") {
                    details += L"loaded in active data.pack; game resource read succeeded";
                    detail_color = RGB(119, 220, 165);
                } else if (resource.state == "READ_ERROR") {
                    details += L"loaded in active data.pack; game resource read failed";
                    detail_color = RGB(255, 126, 126);
                } else if (resource.state == "READ_OK_WITH_ERRORS") {
                    details += L"loaded in active data.pack; reads both succeeded and failed";
                    detail_color = RGB(235, 190, 111);
                } else {
                    details += L"loaded in active data.pack; not requested by the game yet";
                }
                details += L" | attempts " + std::to_wstring(resource.attempts) +
                    L" (ok " + std::to_wstring(resource.successes) +
                    L", errors " + std::to_wstring(resource.failures) + L")";
                draw_text(dc, details, detail_rect, detail_color, 11, FW_NORMAL);
            }
        }
    }

    RECT footer{panel.left + 14, footer_top, panel.right - 12, panel.bottom - 10};
    draw_text(dc, L"Archive hashes were verified before launch; runtime results come from the game's resource API.",
        footer, RGB(128, 151, 176), 11, FW_NORMAL, DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS);
}

void render_overlay(HWND window) {
    RECT client{};
    if (!GetClientRect(window, &client)) return;
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0) return;
    InvalidateRect(window, nullptr, TRUE);
    UpdateWindow(window);
}

void update_overlay_bounds(HWND window) {
    HWND parent = GetWindow(window, GW_OWNER);
    if (!parent || !IsWindow(parent)) return;
    RECT target{};
    GetClientRect(parent, &target);
    RECT current{};
    GetWindowRect(window, &current);
    const int owner_width = target.right - target.left;
    const int owner_height = target.bottom - target.top;
    if (owner_width <= 0 || owner_height <= 0) return;
    POINT origin{0, 0};
    ClientToScreen(parent, &origin);
    const int width = g_panel_open ? kPanelWidth : kBadgeWidth;
    const int desired_panel_height = 164 + std::min(tracked_row_count(), 7) * kResourceRowHeight;
    const int maximum_panel_height = std::max(190, owner_height - kBadgeHeight - kPanelGap - 18);
    const int panel_height = std::max(190, std::min(desired_panel_height, maximum_panel_height));
    const int height = g_panel_open ? kBadgeHeight + kPanelGap + panel_height : kBadgeHeight;
    const int x = origin.x + owner_width - width - 18;
    const int y = origin.y + 18;
    if (current.left != x || current.top != y ||
        current.right - current.left != width || current.bottom - current.top != height) {
        SetWindowPos(window, HWND_TOP, x, y, width, height,
            SWP_NOACTIVATE | SWP_SHOWWINDOW);
        render_overlay(window);
    }
    HWND foreground = GetForegroundWindow();
    DWORD foreground_process = 0;
    if (foreground) GetWindowThreadProcessId(foreground, &foreground_process);
    const bool game_active = foreground == parent || IsChild(parent, foreground) ||
        foreground_process == GetCurrentProcessId();
    if (IsIconic(parent) || !game_active) {
        if (IsWindowVisible(window)) ShowWindow(window, SW_HIDE);
    } else if (!IsWindowVisible(window)) {
        ShowWindow(window, SW_SHOWNA);
        render_overlay(window);
    }
}

LRESULT CALLBACK overlay_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_CREATE:
        log_line("INFO", "badge window received WM_CREATE");
        if (!RegisterHotKey(window, 1, MOD_CONTROL | MOD_NOREPEAT, VK_F10))
            log_line("WARN", "Ctrl+F10 hotkey registration failed (%lu)", GetLastError());
        SetTimer(window, 1, 250, nullptr);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(window, &paint);
        RECT client{};
        GetClientRect(window, &client);
        draw_overlay(dc, client.right - client.left, client.bottom - client.top);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_TIMER:
        if (read_resource_api_status()) render_overlay(window);
        update_overlay_bounds(window);
        return 0;
    case WM_HOTKEY:
        if (wparam == 1) {
            g_panel_open = !g_panel_open;
            update_overlay_bounds(window);
            render_overlay(window);
        }
        return 0;
    case WM_LBUTTONUP: {
        const int x = GET_X_LPARAM(lparam);
        const int y = GET_Y_LPARAM(lparam);
        RECT client{};
        GetClientRect(window, &client);
        const RECT badge = badge_rect(client.right);
        if (x >= badge.left && x < badge.right && y >= badge.top && y < badge.bottom) {
            g_panel_open = !g_panel_open;
            update_overlay_bounds(window);
            render_overlay(window);
            return 0;
        }
        if (g_panel_open) {
            const RECT panel = panel_rect(client.right, client.bottom);
            const RECT close{panel.right - 48, panel.top + 10, panel.right - 12, panel.top + 46};
            if (x >= close.left && x < close.right && y >= close.top && y < close.bottom) {
                g_panel_open = false;
                update_overlay_bounds(window);
                render_overlay(window);
            }
        }
        return 0;
    }
    case WM_MOUSEWHEEL:
        if (g_panel_open) {
            const int delta = GET_WHEEL_DELTA_WPARAM(wparam);
            g_scroll_offset = std::max(0, g_scroll_offset - delta / WHEEL_DELTA);
            render_overlay(window);
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_DESTROY:
        KillTimer(window, 1);
        UnregisterHotKey(window, 1);
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(window, message, wparam, lparam);
    }
}

struct GameWindowSearch {
    DWORD process_id;
    HWND best_window;
    long long best_area;
};

BOOL CALLBACK find_game_window_callback(HWND window, LPARAM parameter) {
    auto* search = reinterpret_cast<GameWindowSearch*>(parameter);
    DWORD process_id = 0;
    if (!search || !IsWindowVisible(window) || GetWindow(window, GW_OWNER) ||
        GetWindowThreadProcessId(window, &process_id) == 0 || process_id != search->process_id) {
        return TRUE;
    }
    const LONG_PTR extended_style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if ((extended_style & WS_EX_TOOLWINDOW) != 0) return TRUE;

    RECT bounds{};
    if (!GetWindowRect(window, &bounds)) return TRUE;
    const long long width = bounds.right - bounds.left;
    const long long height = bounds.bottom - bounds.top;
    if (width < 160 || height < 100) return TRUE;
    const long long area = width * height;
    if (area > search->best_area) {
        search->best_window = window;
        search->best_area = area;
    }
    return TRUE;
}

HWND find_game_window() {
    GameWindowSearch search{GetCurrentProcessId(), nullptr, 0};
    EnumWindows(find_game_window_callback, reinterpret_cast<LPARAM>(&search));
    return search.best_window;
}

DWORD WINAPI overlay_thread(void*) {
    log_line("INFO", "overlay window thread started");
    HWND parent = nullptr;
    for (int attempt = 0; attempt < 200 && !parent; ++attempt) {
        parent = find_game_window();
        if (!parent) Sleep(100);
    }
    if (parent) log_line("INFO", "overlay worker found game window %p", parent);
    if (!parent || !IsWindow(parent)) {
        log_line("WARN", "game window was not available for the mod list overlay");
        return 1;
    }

    const wchar_t* class_name = L"DirtTownModListOverlayWindow";
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = overlay_window_proc;
    window_class.hInstance = g_module;
    window_class.lpszClassName = class_name;
    if (!RegisterClassExW(&window_class) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        log_line("ERROR", "RegisterClassExW failed (%lu)", GetLastError());
        return 2;
    }
    log_line("INFO", "overlay window class registered");

    log_line("INFO", "creating mod list badge for game window %p", parent);
    SetLastError(ERROR_SUCCESS);
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        class_name, L"Dirt Town Mod List", WS_POPUP | WS_VISIBLE,
        0, 0, kBadgeWidth, kBadgeHeight, parent, nullptr, g_module, nullptr);
    if (!window) {
        const DWORD error = GetLastError();
        log_line("ERROR", "CreateWindowExW for mod list failed (%lu)", error);
        UnregisterClassW(class_name, g_module);
        return 3;
    }
    log_line("INFO", "badge window created");
    update_overlay_bounds(window);
    render_overlay(window);
    log_line("INFO", "mod list overlay attached to game window");

    MSG message{};
    int result = 0;
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (IsWindow(window)) DestroyWindow(window);
    UnregisterClassW(class_name, g_module);
    return result < 0 ? 4 : 0;
}

DWORD WINAPI hook_thread(void*) {
    if (!read_session_metadata()) {
        log_line("ERROR", "active-mods.tsv is missing or invalid; overlay will not be installed");
        return 1;
    }
    g_resource_status_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!g_resource_status_event) {
        g_runtime_state = "HOOK_FAILED";
        log_line("ERROR", "could not create resource API status event (%lu)", GetLastError());
    } else {
        install_resource_api();
    }
    g_resource_status_dirty.store(true, std::memory_order_relaxed);
    HANDLE status_thread = CreateThread(nullptr, 0, resource_status_writer_thread, nullptr, 0, nullptr);
    if (!status_thread) {
        g_runtime_state = "HOOK_FAILED";
        log_line("ERROR", "could not start resource API status writer (%lu)", GetLastError());
    } else {
        CloseHandle(status_thread);
        if (g_resource_status_event) SetEvent(g_resource_status_event);
    }
    if (write_hook_ready(g_module_directory)) {
        log_line("INFO", "hook handshake ready (session=%s, pid=%lu, resource API=%s)",
                 g_session_id.c_str(), GetCurrentProcessId(), g_runtime_state.c_str());
    } else {
        log_line("WARN", "hook handshake file could not be written (session=%s)", g_session_id.c_str());
    }
    HANDLE ui_thread = CreateThread(nullptr, 0, overlay_thread, nullptr, 0, nullptr);
    if (!ui_thread) {
        log_line("ERROR", "could not start overlay window thread (%lu)", GetLastError());
        return 3;
    }
    CloseHandle(ui_thread);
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
