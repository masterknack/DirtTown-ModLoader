#include "mod_storage.hpp"
#include "state.hpp"

extern "C" {
#include "third_party/lua/src/lua.h"
#include "third_party/lua/src/lauxlib.h"
}

#include <cmath>
#include <cstdio>
#include <unordered_map>

namespace dt_hook {

namespace {

struct JsonParser {
    const std::string& s;
    size_t pos = 0;

    void skip_ws() {
        while (pos < s.size() &&
               (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\r' || s[pos] == '\n')) {
            ++pos;
        }
    }

    bool parse_string(std::string& out, std::string& err) {
        if (pos >= s.size() || s[pos] != '"') {
            err = "expected '\"'";
            return false;
        }
        ++pos;
        out.clear();
        while (pos < s.size()) {
            const char ch = s[pos++];
            if (ch == '"') return true;
            if (static_cast<unsigned char>(ch) < 0x20) {
                err = "unescaped control character in JSON string";
                return false;
            }
            if (ch == '\\') {
                if (pos >= s.size()) {
                    err = "unterminated escape in JSON string";
                    return false;
                }
                const char esc = s[pos++];
                switch (esc) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'b':  out.push_back('\b'); break;
                case 'f':  out.push_back('\f'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'u': {
                    if (pos + 4 > s.size()) {
                        err = "short \\u escape in JSON string";
                        return false;
                    }
                    uint32_t cp = 0;
                    for (int k = 0; k < 4; ++k) {
                        const char h = s[pos++];
                        cp <<= 4;
                        if (h >= '0' && h <= '9') cp |= static_cast<uint32_t>(h - '0');
                        else if (h >= 'a' && h <= 'f') cp |= static_cast<uint32_t>(10 + (h - 'a'));
                        else if (h >= 'A' && h <= 'F') cp |= static_cast<uint32_t>(10 + (h - 'A'));
                        else {
                            err = "invalid hex digit in \\u escape";
                            return false;
                        }
                    }
                    if (cp <= 0x7F) {
                        out.push_back(static_cast<char>(cp));
                    } else if (cp <= 0x7FF) {
                        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    } else {
                        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    }
                    break;
                }
                default:
                    err = "unsupported escape in JSON string";
                    return false;
                }
            } else {
                out.push_back(ch);
            }
            if (out.size() > kMaxStorageFileBytes) {
                err = "JSON string exceeds size limit";
                return false;
            }
        }
        err = "unterminated JSON string";
        return false;
    }

    bool parse_value(JsonValue& out, std::string& err, int depth) {
        if (depth > kMaxJsonDepth) {
            err = "JSON nesting depth exceeded";
            return false;
        }
        skip_ws();
        if (pos >= s.size()) {
            err = "unexpected end of JSON";
            return false;
        }
        const char ch = s[pos];
        if (ch == 'n') {
            if (s.compare(pos, 4, "null") == 0) {
                pos += 4;
                out = JsonValue::make_null();
                return true;
            }
            err = "invalid literal";
            return false;
        }
        if (ch == 't') {
            if (s.compare(pos, 4, "true") == 0) {
                pos += 4;
                out = JsonValue::make_bool(true);
                return true;
            }
            err = "invalid literal";
            return false;
        }
        if (ch == 'f') {
            if (s.compare(pos, 5, "false") == 0) {
                pos += 5;
                out = JsonValue::make_bool(false);
                return true;
            }
            err = "invalid literal";
            return false;
        }
        if (ch == '"') {
            std::string str;
            if (!parse_string(str, err)) return false;
            out = JsonValue::make_string(std::move(str));
            return true;
        }
        if (ch == '[') {
            ++pos;
            out = JsonValue::make_array();
            skip_ws();
            if (pos < s.size() && s[pos] == ']') {
                ++pos;
                return true;
            }
            while (pos < s.size()) {
                if (out.arr_val.size() >= kMaxJsonArrayItems) {
                    err = "JSON array exceeds item limit";
                    return false;
                }
                JsonValue elem;
                if (!parse_value(elem, err, depth + 1)) return false;
                out.arr_val.push_back(std::move(elem));
                skip_ws();
                if (pos < s.size() && s[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (pos < s.size() && s[pos] == ']') {
                    ++pos;
                    return true;
                }
                err = "expected ',' or ']' in JSON array";
                return false;
            }
            err = "unterminated JSON array";
            return false;
        }
        if (ch == '{') {
            ++pos;
            out = JsonValue::make_object();
            skip_ws();
            if (pos < s.size() && s[pos] == '}') {
                ++pos;
                return true;
            }
            while (pos < s.size()) {
                skip_ws();
                std::string key;
                if (!parse_string(key, err)) return false;
                skip_ws();
                if (pos >= s.size() || s[pos] != ':') {
                    err = "expected ':' after JSON key";
                    return false;
                }
                ++pos;
                JsonValue val;
                if (!parse_value(val, err, depth + 1)) return false;
                if (out.obj_val.size() >= kMaxJsonObjectKeys && out.obj_val.find(key) == out.obj_val.end()) {
                    err = "JSON object exceeds key limit";
                    return false;
                }
                out.obj_val[std::move(key)] = std::move(val);
                skip_ws();
                if (pos < s.size() && s[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (pos < s.size() && s[pos] == '}') {
                    ++pos;
                    return true;
                }
                err = "expected ',' or '}' in JSON object";
                return false;
            }
            err = "unterminated JSON object";
            return false;
        }
        if (ch == '-' || (ch >= '0' && ch <= '9')) {
            const char* start = s.c_str() + pos;
            char* end = nullptr;
            errno = 0;
            const double val = std::strtod(start, &end);
            if (!end || end == start || errno == ERANGE || !std::isfinite(val)) {
                err = "invalid JSON number";
                return false;
            }
            pos = static_cast<size_t>(end - s.c_str());
            out = JsonValue::make_number(val);
            return true;
        }
        err = "unexpected character in JSON";
        return false;
    }
};

void append_json_escaped(std::string& out, const std::string& str) {
    out.push_back('"');
    for (unsigned char ch : str) {
        switch (ch) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (ch < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04X", static_cast<unsigned int>(ch));
                out += buf;
            } else {
                out.push_back(static_cast<char>(ch));
            }
            break;
        }
    }
    out.push_back('"');
}

void stringify_impl(const JsonValue& v, std::string& out, bool pretty, int indent) {
    switch (v.type) {
    case JsonValue::Type::Null:
        out += "null";
        break;
    case JsonValue::Type::Bool:
        out += v.bool_val ? "true" : "false";
        break;
    case JsonValue::Type::Number: {
        if (!std::isfinite(v.num_val)) {
            out += "0";
            break;
        }
        const double rounded = std::round(v.num_val);
        char buf[64];
        if (std::fabs(v.num_val - rounded) < 1e-12 &&
            rounded >= -9007199254740992.0 && rounded <= 9007199254740992.0) {
            std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(rounded));
        } else {
            std::snprintf(buf, sizeof(buf), "%.12g", v.num_val);
        }
        out += buf;
        break;
    }
    case JsonValue::Type::String:
        append_json_escaped(out, v.str_val);
        break;
    case JsonValue::Type::Array: {
        out.push_back('[');
        for (size_t i = 0; i < v.arr_val.size(); ++i) {
            if (i > 0) out.push_back(',');
            if (pretty) {
                out.push_back('\n');
                out.append(static_cast<size_t>((indent + 1) * 2), ' ');
            }
            stringify_impl(v.arr_val[i], out, pretty, indent + 1);
        }
        if (pretty && !v.arr_val.empty()) {
            out.push_back('\n');
            out.append(static_cast<size_t>(indent * 2), ' ');
        }
        out.push_back(']');
        break;
    }
    case JsonValue::Type::Object: {
        out.push_back('{');
        size_t idx = 0;
        for (const auto& kv : v.obj_val) {
            if (idx++ > 0) out.push_back(',');
            if (pretty) {
                out.push_back('\n');
                out.append(static_cast<size_t>((indent + 1) * 2), ' ');
            }
            append_json_escaped(out, kv.first);
            out += pretty ? ": " : ":";
            stringify_impl(kv.second, out, pretty, indent + 1);
        }
        if (pretty && !v.obj_val.empty()) {
            out.push_back('\n');
            out.append(static_cast<size_t>(indent * 2), ' ');
        }
        out.push_back('}');
        break;
    }
    }
}

struct ModStoreEntry {
    bool loaded = false;
    bool dirty = false;
    JsonValue root = JsonValue::make_object();
};

std::mutex g_storage_mutex;
std::unordered_map<std::wstring, ModStoreEntry> g_stores;
double g_autosave_accum_sec = 0.0;
constexpr double kAutoSaveIntervalSec = 0.5;

bool read_file_bounded(const std::wstring& path, std::string& out) {
    out.clear();
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION info{};
    const bool regular = GetFileInformationByHandle(file, &info) &&
        !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
        !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
    LARGE_INTEGER size{};
    if (!regular || !GetFileSizeEx(file, &size) || size.QuadPart < 0 ||
        static_cast<size_t>(size.QuadPart) > kMaxStorageFileBytes) {
        CloseHandle(file);
        return false;
    }
    out.resize(static_cast<size_t>(size.QuadPart));
    size_t total = 0;
    while (total < out.size()) {
        DWORD read = 0;
        if (!ReadFile(file, out.data() + total,
                      static_cast<DWORD>(out.size() - total), &read, nullptr) || read == 0) {
            CloseHandle(file);
            out.clear();
            return false;
        }
        total += read;
    }
    CloseHandle(file);
    return true;
}

bool write_file_atomic(const std::wstring& path, const std::string& data, std::string& err_out) {
    if (data.size() > kMaxStorageFileBytes) {
        err_out = "storage payload exceeds 64 KiB limit";
        return false;
    }
    const std::wstring tmp_path = path + L".tmp";
    HANDLE file = CreateFileW(tmp_path.c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        err_out = "unable to open storage file for writing";
        return false;
    }
    size_t total = 0;
    while (total < data.size()) {
        DWORD written = 0;
        if (!WriteFile(file, data.data() + total,
                       static_cast<DWORD>(data.size() - total), &written, nullptr) || written == 0) {
            CloseHandle(file);
            DeleteFileW(tmp_path.c_str());
            err_out = "failed writing storage file";
            return false;
        }
        total += written;
    }
    CloseHandle(file);
    if (!MoveFileExW(tmp_path.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp_path.c_str());
        err_out = "failed committing storage file";
        return false;
    }
    return true;
}

ModStoreEntry& ensure_store_loaded_locked(const std::wstring& mod_id, const std::wstring& safe_name) {
    ModStoreEntry& entry = g_stores[safe_name];
    if (entry.loaded) return entry;
    entry.loaded = true;
    entry.root = JsonValue::make_object();

    const std::wstring dir = mod_storage_directory();
    if (dir.empty()) return entry;
    const std::wstring path = dir + L"\\" + safe_name + L".json";
    std::string text;
    if (!read_file_bounded(path, text) || text.empty()) return entry;

    JsonValue parsed;
    std::string err;
    if (json_parse(text, parsed, err) && parsed.type == JsonValue::Type::Object) {
        entry.root = std::move(parsed);
    } else {
        std::string id_utf8;
        wide_to_utf8(mod_id, id_utf8);
        emit_lua_log("WARN", id_utf8, "Ignored corrupted storage JSON: " + err);
    }
    return entry;
}

bool save_store_locked(const std::wstring& safe_name, ModStoreEntry& entry, std::string& err_out) {
    const std::wstring dir = mod_storage_directory();
    if (dir.empty()) {
        err_out = "storage directory unavailable";
        return false;
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    const std::wstring path = dir + L"\\" + safe_name + L".json";
    std::string serialized = json_stringify(entry.root, true);
    serialized.push_back('\n');
    if (!write_file_atomic(path, serialized, err_out)) {
        return false;
    }
    entry.dirty = false;
    return true;
}

} // namespace

bool json_parse(const std::string& text, JsonValue& out, std::string& err_out) {
    err_out.clear();
    if (text.size() > kMaxStorageFileBytes) {
        err_out = "JSON exceeds 64 KiB limit";
        return false;
    }
    JsonParser parser{text, 0};
    if (!parser.parse_value(out, err_out, 0)) return false;
    parser.skip_ws();
    if (parser.pos != text.size()) {
        err_out = "trailing characters after JSON value";
        return false;
    }
    return true;
}

std::string json_stringify(const JsonValue& value, bool pretty) {
    std::string out;
    out.reserve(256);
    stringify_impl(value, out, pretty, 0);
    return out;
}

bool json_from_lua(lua_State* L, int index, JsonValue& out, std::string& err_out, int depth) {
    if (depth > kMaxJsonDepth) {
        err_out = "table nesting exceeds max depth (8)";
        return false;
    }
    const int abs_idx = lua_absindex(L, index);
    const int t = lua_type(L, abs_idx);
    switch (t) {
    case LUA_TNIL:
        out = JsonValue::make_null();
        return true;
    case LUA_TBOOLEAN:
        out = JsonValue::make_bool(lua_toboolean(L, abs_idx) != 0);
        return true;
    case LUA_TNUMBER: {
        const double num = static_cast<double>(lua_tonumber(L, abs_idx));
        if (!std::isfinite(num)) {
            err_out = "NaN/Infinity numbers are not supported";
            return false;
        }
        out = JsonValue::make_number(num);
        return true;
    }
    case LUA_TSTRING: {
        size_t len = 0;
        const char* ptr = lua_tolstring(L, abs_idx, &len);
        if (len > kMaxStorageFileBytes) {
            err_out = "string exceeds 64 KiB limit";
            return false;
        }
        out = JsonValue::make_string(ptr ? std::string(ptr, len) : std::string());
        return true;
    }
    case LUA_TTABLE: {
        // Detect pure 1..N sequence arrays vs string-keyed objects.
        bool is_array = true;
        lua_Integer max_int_key = 0;
        size_t count = 0;
        lua_pushnil(L);
        while (lua_next(L, abs_idx) != 0) {
            ++count;
            if (count > kMaxJsonArrayItems) {
                lua_pop(L, 2);
                err_out = "table exceeds maximum entry limit";
                return false;
            }
            if (lua_type(L, -2) == LUA_TNUMBER && lua_isinteger(L, -2)) {
                const lua_Integer k = lua_tointeger(L, -2);
                if (k >= 1) {
                    if (k > max_int_key) max_int_key = k;
                } else {
                    is_array = false;
                }
            } else {
                is_array = false;
            }
            lua_pop(L, 1);
        }

        if (count == 0) {
            out = JsonValue::make_object();
            return true;
        }
        if (is_array && static_cast<size_t>(max_int_key) == count) {
            out = JsonValue::make_array();
            out.arr_val.reserve(count);
            for (lua_Integer i = 1; i <= max_int_key; ++i) {
                lua_rawgeti(L, abs_idx, i);
                JsonValue elem;
                const bool ok = json_from_lua(L, -1, elem, err_out, depth + 1);
                lua_pop(L, 1);
                if (!ok) return false;
                out.arr_val.push_back(std::move(elem));
            }
            return true;
        }

        if (count > kMaxJsonObjectKeys) {
            err_out = "object table exceeds 256-key limit";
            return false;
        }
        out = JsonValue::make_object();
        lua_pushnil(L);
        while (lua_next(L, abs_idx) != 0) {
            if (lua_type(L, -2) != LUA_TSTRING) {
                lua_pop(L, 2);
                err_out = "table keys must be strings (or 1..N integer array)";
                return false;
            }
            size_t klen = 0;
            const char* kptr = lua_tolstring(L, -2, &klen);
            if (!kptr || klen == 0 || klen > 128) {
                lua_pop(L, 2);
                err_out = "object key length must be 1..128 bytes";
                return false;
            }
            JsonValue val;
            if (!json_from_lua(L, -1, val, err_out, depth + 1)) {
                lua_pop(L, 2);
                return false;
            }
            out.obj_val[std::string(kptr, klen)] = std::move(val);
            lua_pop(L, 1);
        }
        return true;
    }
    default:
        err_out = std::string("unsupported Lua value type '") + lua_typename(L, t) + "'";
        return false;
    }
}

void json_push_lua(lua_State* L, const JsonValue& value) {
    switch (value.type) {
    case JsonValue::Type::Null:
        lua_pushnil(L);
        break;
    case JsonValue::Type::Bool:
        lua_pushboolean(L, value.bool_val ? 1 : 0);
        break;
    case JsonValue::Type::Number: {
        const double rounded = std::round(value.num_val);
        if (std::isfinite(value.num_val) && std::fabs(value.num_val - rounded) < 1e-12 &&
            rounded >= -9007199254740992.0 && rounded <= 9007199254740992.0) {
            lua_pushinteger(L, static_cast<lua_Integer>(rounded));
        } else {
            lua_pushnumber(L, value.num_val);
        }
        break;
    }
    case JsonValue::Type::String:
        lua_pushlstring(L, value.str_val.data(), value.str_val.size());
        break;
    case JsonValue::Type::Array: {
        lua_createtable(L, static_cast<int>(value.arr_val.size()), 0);
        for (size_t i = 0; i < value.arr_val.size(); ++i) {
            json_push_lua(L, value.arr_val[i]);
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        break;
    }
    case JsonValue::Type::Object: {
        lua_createtable(L, 0, static_cast<int>(value.obj_val.size()));
        for (const auto& kv : value.obj_val) {
            lua_pushlstring(L, kv.first.data(), kv.first.size());
            json_push_lua(L, kv.second);
            lua_rawset(L, -3);
        }
        break;
    }
    }
}

bool mod_storage_valid_mod_id(const std::wstring& mod_id, std::wstring& safe_name_out) {
    safe_name_out.clear();
    if (mod_id.empty() || mod_id.size() > 64) return false;
    if (mod_id[0] == L'.') return false;
    for (size_t i = 0; i < mod_id.size(); ++i) {
        const wchar_t ch = mod_id[i];
        const bool ok = (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') ||
                        (ch >= L'0' && ch <= L'9') || ch == L'.' || ch == L'_' || ch == L'-';
        if (!ok) return false;
        if (ch == L'.' && i + 1 < mod_id.size() && mod_id[i + 1] == L'.') return false;
    }
    safe_name_out = mod_id;
    return true;
}

std::wstring mod_storage_directory() {
    if (!g_module_directory.empty()) {
        return g_module_directory + L"\\mod-data";
    }
    if (!g_runtime_directory.empty()) {
        const size_t slash = g_runtime_directory.find_last_of(L"\\/");
        if (slash != std::wstring::npos && slash > 0) {
            return g_runtime_directory.substr(0, slash) + L"\\mod-data";
        }
    }
    return L"";
}

bool mod_storage_get(const std::wstring& mod_id, const std::string& key, JsonValue& out) {
    std::wstring safe;
    if (key.empty() || key.size() > 128 || !mod_storage_valid_mod_id(mod_id, safe)) return false;
    std::lock_guard<std::mutex> guard(g_storage_mutex);
    ModStoreEntry& entry = ensure_store_loaded_locked(mod_id, safe);
    const auto it = entry.root.obj_val.find(key);
    if (it == entry.root.obj_val.end()) return false;
    out = it->second;
    return true;
}

bool mod_storage_set(const std::wstring& mod_id, const std::string& key, const JsonValue& value, std::string& err_out) {
    std::wstring safe;
    if (key.empty() || key.size() > 128) {
        err_out = "storage key must be 1..128 bytes";
        return false;
    }
    if (!mod_storage_valid_mod_id(mod_id, safe)) {
        err_out = "invalid mod_id for storage";
        return false;
    }
    std::lock_guard<std::mutex> guard(g_storage_mutex);
    ModStoreEntry& entry = ensure_store_loaded_locked(mod_id, safe);
    if (value.type == JsonValue::Type::Null) {
        if (entry.root.obj_val.erase(key) > 0) {
            entry.dirty = true;
        }
        return true;
    }
    if (entry.root.obj_val.size() >= kMaxJsonObjectKeys &&
        entry.root.obj_val.find(key) == entry.root.obj_val.end()) {
        err_out = "storage exceeds 256-key limit";
        return false;
    }
    JsonValue candidate = entry.root;
    candidate.obj_val[key] = value;
    if (json_stringify(candidate, true).size() + 1 > kMaxStorageFileBytes) {
        err_out = "storage would exceed 64 KiB file limit";
        return false;
    }
    entry.root = std::move(candidate);
    entry.dirty = true;
    return true;
}

bool mod_storage_delete(const std::wstring& mod_id, const std::string& key) {
    std::wstring safe;
    if (key.empty() || key.size() > 128 || !mod_storage_valid_mod_id(mod_id, safe)) return false;
    std::lock_guard<std::mutex> guard(g_storage_mutex);
    ModStoreEntry& entry = ensure_store_loaded_locked(mod_id, safe);
    if (entry.root.obj_val.erase(key) > 0) {
        entry.dirty = true;
        return true;
    }
    return false;
}

void mod_storage_clear(const std::wstring& mod_id) {
    std::wstring safe;
    if (!mod_storage_valid_mod_id(mod_id, safe)) return;
    std::lock_guard<std::mutex> guard(g_storage_mutex);
    ModStoreEntry& entry = ensure_store_loaded_locked(mod_id, safe);
    if (!entry.root.obj_val.empty()) {
        entry.root.obj_val.clear();
        entry.dirty = true;
    }
}

bool mod_storage_save(const std::wstring& mod_id, std::string& err_out) {
    std::wstring safe;
    if (!mod_storage_valid_mod_id(mod_id, safe)) {
        err_out = "invalid mod_id for storage";
        return false;
    }
    std::lock_guard<std::mutex> guard(g_storage_mutex);
    ModStoreEntry& entry = ensure_store_loaded_locked(mod_id, safe);
    return save_store_locked(safe, entry, err_out);
}

void mod_storage_flush_dirty(double dt_seconds, bool force) {
    std::lock_guard<std::mutex> guard(g_storage_mutex);
    if (!force) {
        g_autosave_accum_sec += dt_seconds;
        if (g_autosave_accum_sec < kAutoSaveIntervalSec) return;
    }
    g_autosave_accum_sec = 0.0;
    for (auto& kv : g_stores) {
        if (!kv.second.dirty) continue;
        std::string err;
        save_store_locked(kv.first, kv.second, err);
    }
}

void mod_storage_shutdown() {
    mod_storage_flush_dirty(0.0, true);
    std::lock_guard<std::mutex> guard(g_storage_mutex);
    g_stores.clear();
    g_autosave_accum_sec = 0.0;
}

} // namespace dt_hook
