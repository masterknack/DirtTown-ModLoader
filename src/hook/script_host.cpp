#include "state.hpp"
#include "script_host.hpp"

extern "C" {
#include "third_party/lua/src/lua.h"
#include "third_party/lua/src/lauxlib.h"
#include "third_party/lua/src/lualib.h"
}

#include <cmath>
#include <iomanip>
#include <sstream>

namespace dt_hook {

namespace {

constexpr size_t kMaxLuaMemoryBytes = 8 * 1024 * 1024;
constexpr int kMaxLuaInstructionsPerCall = 2000000;
constexpr size_t kMaxScriptFileBytes = 1024 * 1024;
constexpr size_t kMaxScriptOutputBytes = 16 * 1024 * 1024;
constexpr size_t kMaxHooksPerMod = 64;
constexpr size_t kMaxRecentScriptErrors = 32;

struct LuaMemoryTracker {
    size_t used = 0;
    size_t limit = kMaxLuaMemoryBytes;
};

struct RegisteredResourceHook {
    std::wstring mod_id;
    std::wstring mod_name;
    std::string pattern_lower;
    int callback_ref = LUA_NOREF;
};

struct ScriptHostState {
    lua_State* L = nullptr;
    LuaMemoryTracker memory{};
    std::vector<RegisteredResourceHook> hooks;
    std::unordered_map<std::wstring, size_t> hooks_per_mod;
    std::wstring current_mod_id;
    std::wstring current_mod_name;
    unsigned int loaded_scripts = 0;
    unsigned int failed_scripts = 0;
    unsigned int patches_applied = 0;
    unsigned int runtime_errors = 0;
    std::deque<std::string> recent_errors;
};

std::mutex g_script_mutex;
ScriptHostState g_host;

void record_script_error_locked(const std::string& message) {
    ++g_host.runtime_errors;
    if (g_host.recent_errors.size() >= kMaxRecentScriptErrors) {
        g_host.recent_errors.pop_front();
    }
    g_host.recent_errors.push_back(message);
}

void* bounded_lua_alloc(void* ud, void* ptr, size_t osize, size_t nsize) {
    auto* tracker = static_cast<LuaMemoryTracker*>(ud);
    const size_t old_bytes = ptr ? osize : 0;
    if (nsize == 0) {
        if (ptr) {
            tracker->used = (tracker->used >= old_bytes) ? (tracker->used - old_bytes) : 0;
            std::free(ptr);
        }
        return nullptr;
    }
    if (nsize > old_bytes && (nsize - old_bytes) > (tracker->limit - tracker->used)) {
        return nullptr;
    }
    void* resized = std::realloc(ptr, nsize);
    if (!resized) return nullptr;
    if (nsize >= old_bytes) {
        tracker->used += (nsize - old_bytes);
    } else {
        const size_t diff = old_bytes - nsize;
        tracker->used = (tracker->used >= diff) ? (tracker->used - diff) : 0;
    }
    return resized;
}

void instruction_limit_hook(lua_State* L, lua_Debug*) {
    luaL_error(L, "script exceeded instruction limit");
}

std::string ascii_lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

bool wildcard_match_lower(const char* pattern, const char* text) {
    const char* star = nullptr;
    const char* star_text = nullptr;
    while (*text) {
        if (*pattern == '?' || *pattern == *text) {
            ++pattern;
            ++text;
        } else if (*pattern == '*') {
            star = pattern++;
            star_text = text;
        } else if (star) {
            pattern = star + 1;
            text = ++star_text;
        } else {
            return false;
        }
    }
    while (*pattern == '*') ++pattern;
    return *pattern == '\0';
}

// --- Comment-preserving TOML scalar helpers ---

std::string trim_ws(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t')) ++start;
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t')) --end;
    return s.substr(start, end - start);
}

struct TomlLine {
    std::string body;
    std::string eol;
};

std::vector<TomlLine> split_toml_lines(const std::string& text) {
    std::vector<TomlLine> lines;
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t lf = text.find('\n', pos);
        if (lf == std::string::npos) {
            lines.push_back({text.substr(pos), ""});
            break;
        }
        if (lf > pos && text[lf - 1] == '\r') {
            lines.push_back({text.substr(pos, lf - 1 - pos), "\r\n"});
        } else {
            lines.push_back({text.substr(pos, lf - pos), "\n"});
        }
        pos = lf + 1;
    }
    return lines;
}

std::string join_toml_lines(const std::vector<TomlLine>& lines) {
    std::string out;
    for (const TomlLine& line : lines) {
        out += line.body;
        out += line.eol;
    }
    return out;
}

size_t find_comment_start(const std::string& line) {
    bool in_double = false;
    bool in_single = false;
    bool escaped = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];
        if (in_double) {
            if (escaped) {
                escaped = false;
            } else if (ch == '\\') {
                escaped = true;
            } else if (ch == '"') {
                in_double = false;
            }
        } else if (in_single) {
            if (ch == '\'') in_single = false;
        } else {
            if (ch == '"') in_double = true;
            else if (ch == '\'') in_single = true;
            else if (ch == '#') return i;
        }
    }
    return std::string::npos;
}

bool parse_section_header(const std::string& line, std::string& section_out) {
    const size_t comment = find_comment_start(line);
    const std::string code = trim_ws(comment == std::string::npos ? line : line.substr(0, comment));
    if (code.size() < 2 || code.front() != '[' || code.back() != ']') return false;
    if (code.size() >= 4 && code[1] == '[' && code[code.size() - 2] == ']') {
        section_out = trim_ws(code.substr(2, code.size() - 4));
        return true;
    }
    section_out = trim_ws(code.substr(1, code.size() - 2));
    return true;
}

struct KeyMatch {
    bool found = false;
    size_t line_index = 0;
    std::string prefix;
    std::string raw_value;
    std::string suffix;
    size_t section_end_line = std::string::npos;
    bool section_found = false;
};

void split_dotted_key(const std::string& full_key, std::string& section, std::string& key) {
    const size_t dot = full_key.rfind('.');
    if (dot == std::string::npos) {
        section.clear();
        key = trim_ws(full_key);
    } else {
        section = trim_ws(full_key.substr(0, dot));
        key = trim_ws(full_key.substr(dot + 1));
    }
}

KeyMatch locate_toml_key(const std::vector<TomlLine>& lines, const std::string& target_section,
                         const std::string& target_key) {
    KeyMatch match;
    std::string current_section;
    bool in_target_section = target_section.empty();
    if (in_target_section) {
        match.section_found = true;
        match.section_end_line = 0;
    }

    for (size_t i = 0; i < lines.size(); ++i) {
        std::string parsed_section;
        if (parse_section_header(lines[i].body, parsed_section)) {
            if (in_target_section && !target_section.empty() && match.section_end_line == std::string::npos) {
                match.section_end_line = i;
            }
            if (target_section.empty() && in_target_section) {
                match.section_end_line = i;
                in_target_section = false;
            }
            current_section = parsed_section;
            in_target_section = (current_section == target_section);
            if (in_target_section) {
                match.section_found = true;
                match.section_end_line = std::string::npos;
            }
            continue;
        }
        if (!in_target_section) continue;

        const size_t comment = find_comment_start(lines[i].body);
        const std::string code_part = (comment == std::string::npos)
            ? lines[i].body
            : lines[i].body.substr(0, comment);
        const std::string comment_part = (comment == std::string::npos)
            ? ""
            : lines[i].body.substr(comment);

        const size_t eq = code_part.find('=');
        if (eq == std::string::npos) continue;
        const std::string lhs = trim_ws(code_part.substr(0, eq));
        std::string unquoted_lhs = lhs;
        if (unquoted_lhs.size() >= 2 &&
            ((unquoted_lhs.front() == '"' && unquoted_lhs.back() == '"') ||
             (unquoted_lhs.front() == '\'' && unquoted_lhs.back() == '\''))) {
            unquoted_lhs = unquoted_lhs.substr(1, unquoted_lhs.size() - 2);
        }
        if (unquoted_lhs != target_key) continue;

        size_t val_start = eq + 1;
        while (val_start < code_part.size() && (code_part[val_start] == ' ' || code_part[val_start] == '\t')) {
            ++val_start;
        }
        size_t val_end = code_part.size();
        while (val_end > val_start && (code_part[val_end - 1] == ' ' || code_part[val_end - 1] == '\t')) {
            --val_end;
        }
        match.found = true;
        match.line_index = i;
        match.prefix = code_part.substr(0, val_start);
        match.raw_value = code_part.substr(val_start, val_end - val_start);
        match.suffix = code_part.substr(val_end) + comment_part;
        return match;
    }

    if (in_target_section && match.section_end_line == std::string::npos) {
        match.section_end_line = lines.size();
    }
    return match;
}

bool parse_toml_number(const std::string& raw, double& out, bool& is_int) {
    if (raw.empty()) return false;
    std::string cleaned;
    cleaned.reserve(raw.size());
    for (char ch : raw) {
        if (ch != '_') cleaned.push_back(ch);
    }
    if (cleaned.empty()) return false;
    char* end_int = nullptr;
    errno = 0;
    const long long iv = std::strtoll(cleaned.c_str(), &end_int, 10);
    if (errno == 0 && end_int && *end_int == '\0') {
        out = static_cast<double>(iv);
        is_int = true;
        return true;
    }
    char* end_dbl = nullptr;
    errno = 0;
    const double dv = std::strtod(cleaned.c_str(), &end_dbl);
    if (errno == 0 && end_dbl && *end_dbl == '\0' && std::isfinite(dv)) {
        out = dv;
        is_int = false;
        return true;
    }
    return false;
}

bool parse_toml_string(const std::string& raw, std::string& out) {
    if (raw.size() < 2) return false;
    if (raw.front() == '\'' && raw.back() == '\'') {
        out = raw.substr(1, raw.size() - 2);
        return true;
    }
    if (raw.front() == '"' && raw.back() == '"') {
        out.clear();
        for (size_t i = 1; i + 1 < raw.size(); ++i) {
            if (raw[i] == '\\' && i + 2 < raw.size()) {
                ++i;
                switch (raw[i]) {
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                default: out.push_back(raw[i]); break;
                }
            } else {
                out.push_back(raw[i]);
            }
        }
        return true;
    }
    return false;
}

std::string format_toml_string(const std::string& value) {
    std::string out = "\"";
    for (unsigned char ch : value) {
        switch (ch) {
        case '\\': out += "\\\\"; break;
        case '"': out += "\\\""; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (ch >= 32) out.push_back(static_cast<char>(ch));
            break;
        }
    }
    out.push_back('"');
    return out;
}

std::string format_toml_number(double value, bool prefer_int) {
    if (prefer_int && std::isfinite(value)) {
        const double rounded = std::round(value);
        if (std::fabs(value - rounded) < 1e-9 &&
            rounded >= -9e15 && rounded <= 9e15) {
            return std::to_string(static_cast<long long>(rounded));
        }
    }
    std::ostringstream oss;
    oss << std::setprecision(10) << value;
    std::string formatted = oss.str();
    if (!prefer_int && formatted.find('.') == std::string::npos &&
        formatted.find('e') == std::string::npos && formatted.find('E') == std::string::npos) {
        formatted += ".0";
    }
    return formatted;
}

std::string toml_set_raw(const std::string& text, const std::string& full_key,
                         const std::string& encoded_value) {
    std::string section;
    std::string key;
    split_dotted_key(full_key, section, key);
    if (key.empty()) return text;

    const std::string default_eol = (text.find("\r\n") != std::string::npos) ? "\r\n" : "\n";
    std::vector<TomlLine> lines = split_toml_lines(text);
    const KeyMatch match = locate_toml_key(lines, section, key);
    if (match.found) {
        lines[match.line_index].body = match.prefix + encoded_value + match.suffix;
        return join_toml_lines(lines);
    }

    if (match.section_found) {
        size_t insert_at = match.section_end_line;
        while (insert_at > 0 && trim_ws(lines[insert_at - 1].body).empty()) {
            --insert_at;
        }
        if (insert_at > 0 && lines[insert_at - 1].eol.empty()) {
            lines[insert_at - 1].eol = default_eol;
        }
        lines.insert(lines.begin() + static_cast<ptrdiff_t>(insert_at),
                     TomlLine{key + " = " + encoded_value, default_eol});
        return join_toml_lines(lines);
    }

    if (!lines.empty() && lines.back().eol.empty()) {
        lines.back().eol = default_eol;
    }
    if (!lines.empty() && !trim_ws(lines.back().body).empty()) {
        lines.push_back(TomlLine{"", default_eol});
    }
    if (!section.empty()) {
        lines.push_back(TomlLine{"[" + section + "]", default_eol});
    }
    lines.push_back(TomlLine{key + " = " + encoded_value, default_eol});
    return join_toml_lines(lines);
}

// --- Lua C bindings ---

int lua_dt_has(lua_State* L) {
    const char* cap = luaL_checkstring(L, 1);
    const bool supported =
        std::strcmp(cap, "logging") == 0 ||
        std::strcmp(cap, "resource_patch") == 0 ||
        std::strcmp(cap, "toml_patch") == 0;
    lua_pushboolean(L, supported ? 1 : 0);
    return 1;
}

int lua_dt_log_impl(lua_State* L, const char* level) {
    const char* message = luaL_checkstring(L, 1);
    std::string mod_utf8;
    if (!wide_to_utf8(g_host.current_mod_id, mod_utf8) || mod_utf8.empty()) {
        mod_utf8 = "lua";
    }
    log_line(level, "[lua:%s] %s", mod_utf8.c_str(), message);
    return 0;
}

int lua_dt_log(lua_State* L) { return lua_dt_log_impl(L, "INFO"); }
int lua_dt_warn(lua_State* L) { return lua_dt_log_impl(L, "WARN"); }
int lua_dt_error(lua_State* L) { return lua_dt_log_impl(L, "ERROR"); }

int lua_dt_on_resource(lua_State* L) {
    const char* pattern = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    if (!pattern || !*pattern || std::strlen(pattern) > 256) {
        return luaL_error(L, "invalid resource pattern");
    }
    size_t& mod_count = g_host.hooks_per_mod[g_host.current_mod_id];
    if (mod_count >= kMaxHooksPerMod) {
        return luaL_error(L, "mod exceeded maximum resource hook limit");
    }
    std::string normalized(pattern);
    std::replace(normalized.begin(), normalized.end(), '\\', '/');
    lua_pushvalue(L, 2);
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    g_host.hooks.push_back({
        g_host.current_mod_id,
        g_host.current_mod_name,
        ascii_lower(std::move(normalized)),
        ref
    });
    ++mod_count;
    return 0;
}

bool parse_toml_array(const std::string& raw, std::vector<std::string>& elements_out) {
    elements_out.clear();
    if (raw.size() < 2 || raw.front() != '[' || raw.back() != ']') return false;
    const std::string inner = trim_ws(raw.substr(1, raw.size() - 2));
    if (inner.empty()) return true;

    bool in_double = false;
    bool in_single = false;
    bool escaped = false;
    size_t start = 0;
    for (size_t i = 0; i < inner.size(); ++i) {
        const char ch = inner[i];
        if (in_double) {
            if (escaped) escaped = false;
            else if (ch == '\\') escaped = true;
            else if (ch == '"') in_double = false;
        } else if (in_single) {
            if (ch == '\'') in_single = false;
        } else {
            if (ch == '"') in_double = true;
            else if (ch == '\'') in_single = true;
            else if (ch == '[' || ch == ']' || ch == '{' || ch == '}') return false;
            else if (ch == ',') {
                const std::string item = trim_ws(inner.substr(start, i - start));
                if (item.empty()) return false;
                elements_out.push_back(item);
                start = i + 1;
            }
        }
    }
    if (in_double || in_single) return false;
    const std::string tail = trim_ws(inner.substr(start));
    if (!tail.empty()) {
        elements_out.push_back(tail);
    }
    return true;
}

void push_toml_scalar_or_raw(lua_State* L, const std::string& raw_value) {
    if (raw_value == "true") {
        lua_pushboolean(L, 1);
        return;
    }
    if (raw_value == "false") {
        lua_pushboolean(L, 0);
        return;
    }
    std::string parsed_str;
    if (parse_toml_string(raw_value, parsed_str)) {
        lua_pushlstring(L, parsed_str.data(), parsed_str.size());
        return;
    }
    double parsed_num = 0.0;
    bool is_int = false;
    if (parse_toml_number(raw_value, parsed_num, is_int)) {
        if (is_int && parsed_num >= -9e15 && parsed_num <= 9e15) {
            lua_pushinteger(L, static_cast<lua_Integer>(std::llround(parsed_num)));
        } else {
            lua_pushnumber(L, parsed_num);
        }
        return;
    }
    lua_pushlstring(L, raw_value.data(), raw_value.size());
}

bool encode_lua_scalar_to_toml(lua_State* L, int idx, std::string& out, const char*& error_out) {
    const int value_type = lua_type(L, idx);
    if (value_type == LUA_TBOOLEAN) {
        out = lua_toboolean(L, idx) ? "true" : "false";
        return true;
    }
    if (value_type == LUA_TNUMBER) {
        if (lua_isinteger(L, idx)) {
            out = std::to_string(static_cast<long long>(lua_tointeger(L, idx)));
            return true;
        }
        const double num = lua_tonumber(L, idx);
        if (!std::isfinite(num)) {
            error_out = "TOML numeric value must be finite";
            return false;
        }
        out = format_toml_number(num, false);
        return true;
    }
    if (value_type == LUA_TSTRING) {
        size_t str_len = 0;
        const char* str_ptr = lua_tolstring(L, idx, &str_len);
        out = format_toml_string(std::string(str_ptr, str_len));
        return true;
    }
    error_out = "TOML value must be a number, boolean, or string";
    return false;
}

int lua_dt_toml_get(lua_State* L) {
    size_t text_len = 0;
    const char* text_ptr = luaL_checklstring(L, 1, &text_len);
    const char* key_ptr = luaL_checkstring(L, 2);
    std::string section;
    std::string key;
    split_dotted_key(key_ptr, section, key);
    if (key.empty()) {
        lua_pushnil(L);
        return 1;
    }
    const std::vector<TomlLine> lines = split_toml_lines(std::string(text_ptr, text_len));
    const KeyMatch match = locate_toml_key(lines, section, key);
    if (!match.found) {
        lua_pushnil(L);
        return 1;
    }
    std::vector<std::string> array_items;
    if (parse_toml_array(match.raw_value, array_items)) {
        lua_createtable(L, static_cast<int>(array_items.size()), 0);
        for (size_t i = 0; i < array_items.size(); ++i) {
            push_toml_scalar_or_raw(L, array_items[i]);
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }
    push_toml_scalar_or_raw(L, match.raw_value);
    return 1;
}

int lua_dt_toml_set(lua_State* L) {
    size_t text_len = 0;
    const char* text_ptr = luaL_checklstring(L, 1, &text_len);
    const char* key_ptr = luaL_checkstring(L, 2);
    std::string encoded;
    const int value_type = lua_type(L, 3);
    if (value_type == LUA_TTABLE) {
        const lua_Unsigned len = lua_rawlen(L, 3);
        if (len > 256) {
            return luaL_error(L, "dt.toml.set array exceeds maximum length (256)");
        }
        encoded = "[";
        for (lua_Unsigned i = 1; i <= len; ++i) {
            lua_rawgeti(L, 3, static_cast<lua_Integer>(i));
            std::string elem_encoded;
            const char* elem_err = nullptr;
            const bool ok = encode_lua_scalar_to_toml(L, -1, elem_encoded, elem_err);
            lua_pop(L, 1);
            if (!ok) {
                return luaL_error(L, "dt.toml.set array element %d: %s",
                                  static_cast<int>(i), elem_err ? elem_err : "invalid value");
            }
            if (i > 1) encoded += ", ";
            encoded += elem_encoded;
        }
        encoded += "]";
    } else {
        const char* scalar_err = nullptr;
        if (!encode_lua_scalar_to_toml(L, 3, encoded, scalar_err)) {
            return luaL_error(L, "dt.toml.set expects a number, boolean, string, or flat array (%s)",
                              scalar_err ? scalar_err : "invalid value");
        }
    }

    const std::string updated = toml_set_raw(std::string(text_ptr, text_len), key_ptr, encoded);
    lua_pushlstring(L, updated.data(), updated.size());
    return 1;
}

int lua_dt_toml_math_impl(lua_State* L, bool multiply) {
    size_t text_len = 0;
    const char* text_ptr = luaL_checklstring(L, 1, &text_len);
    const char* key_ptr = luaL_checkstring(L, 2);
    const double operand = luaL_checknumber(L, 3);
    if (!std::isfinite(operand)) {
        return luaL_error(L, "TOML math operand must be finite");
    }
    const std::string input(text_ptr, text_len);
    std::string section;
    std::string key;
    split_dotted_key(key_ptr, section, key);
    if (key.empty()) {
        lua_pushlstring(L, input.data(), input.size());
        return 1;
    }
    const std::vector<TomlLine> lines = split_toml_lines(input);
    const KeyMatch match = locate_toml_key(lines, section, key);
    double current = 0.0;
    bool was_int = false;
    if (!match.found || !parse_toml_number(match.raw_value, current, was_int)) {
        lua_pushlstring(L, input.data(), input.size());
        return 1;
    }
    const double next = multiply ? (current * operand) : (current + operand);
    if (!std::isfinite(next)) {
        return luaL_error(L, "TOML math result is not finite");
    }
    const bool keep_int = was_int && std::fabs(next - std::round(next)) < 1e-9;
    const std::string updated = toml_set_raw(input, key_ptr, format_toml_number(next, keep_int));
    lua_pushlstring(L, updated.data(), updated.size());
    return 1;
}

int lua_dt_toml_mul(lua_State* L) { return lua_dt_toml_math_impl(L, true); }
int lua_dt_toml_add(lua_State* L) { return lua_dt_toml_math_impl(L, false); }

void set_current_mod_table_locked(lua_State* L, const std::wstring& mod_id, const std::wstring& mod_name) {
    g_host.current_mod_id = mod_id;
    g_host.current_mod_name = mod_name;
    std::string id_utf8;
    std::string name_utf8;
    wide_to_utf8(mod_id, id_utf8);
    wide_to_utf8(mod_name, name_utf8);

    lua_getglobal(L, "dt");
    if (lua_istable(L, -1)) {
        lua_newtable(L);
        lua_pushlstring(L, id_utf8.data(), id_utf8.size());
        lua_setfield(L, -2, "id");
        lua_pushlstring(L, name_utf8.data(), name_utf8.size());
        lua_setfield(L, -2, "name");
        lua_setfield(L, -2, "mod");
    }
    lua_pop(L, 1);
}

bool ensure_lua_vm_locked() {
    if (g_host.L) return true;
    g_host.memory = LuaMemoryTracker{};
    lua_State* L = lua_newstate(&bounded_lua_alloc, &g_host.memory);
    if (!L) return false;

    luaL_requiref(L, "_G", luaopen_base, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
    lua_pop(L, 1);

    // Strip unsafe globals from base library.
    for (const char* forbidden : {"dofile", "loadfile", "load", "collectgarbage", "package", "io", "os", "debug"}) {
        lua_pushnil(L);
        lua_setglobal(L, forbidden);
    }

    // Create global `dt` API table.
    lua_newtable(L);
    lua_pushstring(L, MODLOADER_VERSION);
    lua_setfield(L, -2, "api_version");
    lua_pushstring(L, g_overlay_mode.empty() ? "DYNAMIC" : g_overlay_mode.c_str());
    lua_setfield(L, -2, "overlay_mode");

    lua_pushcfunction(L, &lua_dt_has);
    lua_setfield(L, -2, "has");
    lua_pushcfunction(L, &lua_dt_log);
    lua_setfield(L, -2, "log");
    lua_pushcfunction(L, &lua_dt_warn);
    lua_setfield(L, -2, "warn");
    lua_pushcfunction(L, &lua_dt_error);
    lua_setfield(L, -2, "error");
    lua_pushcfunction(L, &lua_dt_on_resource);
    lua_setfield(L, -2, "on_resource");

    // Create `dt.toml` subtable.
    lua_newtable(L);
    lua_pushcfunction(L, &lua_dt_toml_get);
    lua_setfield(L, -2, "get");
    lua_pushcfunction(L, &lua_dt_toml_set);
    lua_setfield(L, -2, "set");
    lua_pushcfunction(L, &lua_dt_toml_mul);
    lua_setfield(L, -2, "mul");
    lua_pushcfunction(L, &lua_dt_toml_add);
    lua_setfield(L, -2, "add");
    lua_setfield(L, -2, "toml");

    lua_setglobal(L, "dt");
    g_host.L = L;
    return true;
}

bool read_verified_script_file(const ActiveScript& script, std::string& content_out, std::string& error_out) {
    if (g_mods_root_final.empty()) {
        error_out = "mods root unavailable";
        return false;
    }
    std::wstring relative = script.source_path;
    std::replace(relative.begin(), relative.end(), L'/', L'\\');
    const std::wstring candidate = g_mods_root + L"\\" + relative;
    HANDLE file = CreateFileW(candidate.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error_out = "script file not found";
        return false;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    const bool regular = GetFileInformationByHandle(file, &info) &&
        !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
        !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
    const std::wstring final_path = final_path_for_handle(file);
    if (!regular || final_path.empty() || final_path.size() <= g_mods_root_final.size() ||
        CompareStringOrdinal(final_path.data(), static_cast<int>(g_mods_root_final.size()),
            g_mods_root_final.data(), static_cast<int>(g_mods_root_final.size()), TRUE) != CSTR_EQUAL) {
        CloseHandle(file);
        error_out = "script file rejected by path containment check";
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 ||
        static_cast<unsigned long long>(size.QuadPart) > kMaxScriptFileBytes) {
        CloseHandle(file);
        error_out = "script file exceeds 1 MiB limit";
        return false;
    }
    std::vector<char> bytes(static_cast<size_t>(size.QuadPart));
    size_t total = 0;
    while (total < bytes.size()) {
        DWORD read = 0;
        const DWORD want = static_cast<DWORD>(std::min<size_t>(bytes.size() - total, 64 * 1024));
        if (!ReadFile(file, bytes.data() + total, want, &read, nullptr) || read == 0) {
            CloseHandle(file);
            error_out = "failed reading script file";
            return false;
        }
        total += read;
    }
    CloseHandle(file);
    std::string actual_hash;
    if (!sha256_bytes(bytes, actual_hash) || actual_hash != script.sha256) {
        error_out = "script hash changed after activation";
        return false;
    }
    content_out.assign(bytes.begin(), bytes.end());
    return true;
}

bool load_source_locked(const std::wstring& mod_id, const std::wstring& mod_name,
                        const std::wstring& script_label, const std::string& source_code,
                        std::string& error_out) {
    if (!ensure_lua_vm_locked()) {
        error_out = "failed to initialize Lua 5.4 VM";
        ++g_host.failed_scripts;
        record_script_error_locked(error_out);
        return false;
    }
    lua_State* L = g_host.L;
    set_current_mod_table_locked(L, mod_id, mod_name);

    std::string chunk_name = "@";
    std::string label_utf8;
    if (wide_to_utf8(script_label, label_utf8) && !label_utf8.empty()) {
        chunk_name += label_utf8;
    } else {
        chunk_name += "script.lua";
    }

    // Strip UTF-8 BOM if present.
    const char* code_ptr = source_code.data();
    size_t code_len = source_code.size();
    if (code_len >= 3 && static_cast<unsigned char>(code_ptr[0]) == 0xEF &&
        static_cast<unsigned char>(code_ptr[1]) == 0xBB &&
        static_cast<unsigned char>(code_ptr[2]) == 0xBF) {
        code_ptr += 3;
        code_len -= 3;
    }

    // Text-only chunk loading ("t") prevents binary bytecode injection.
    if (luaL_loadbufferx(L, code_ptr, code_len, chunk_name.c_str(), "t") != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        error_out = err ? err : "Lua syntax error";
        lua_pop(L, 1);
        ++g_host.failed_scripts;
        record_script_error_locked(chunk_name + ": " + error_out);
        log_line("ERROR", "Lua load error (%s): %s", chunk_name.c_str(), error_out.c_str());
        return false;
    }

    lua_sethook(L, &instruction_limit_hook, LUA_MASKCOUNT, kMaxLuaInstructionsPerCall);
    const int status = lua_pcall(L, 0, 0, 0);
    lua_sethook(L, nullptr, 0, 0);
    if (status != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        error_out = err ? err : "Lua runtime error";
        lua_pop(L, 1);
        ++g_host.failed_scripts;
        record_script_error_locked(chunk_name + ": " + error_out);
        log_line("ERROR", "Lua init error (%s): %s", chunk_name.c_str(), error_out.c_str());
        return false;
    }
    ++g_host.loaded_scripts;
    return true;
}

} // namespace

void script_host_shutdown() {
    std::lock_guard<std::mutex> guard(g_script_mutex);
    if (g_host.L) {
        lua_close(g_host.L);
        g_host.L = nullptr;
    }
    g_host = ScriptHostState{};
}

bool script_host_load_source(const std::wstring& mod_id, const std::wstring& mod_name,
                             const std::wstring& script_label, const std::string& source_code,
                             std::string& error_out) {
    std::lock_guard<std::mutex> guard(g_script_mutex);
    return load_source_locked(mod_id, mod_name, script_label, source_code, error_out);
}

bool script_host_initialize_from_session() {
    script_host_shutdown();
    std::vector<ActiveScript> scripts_copy;
    {
        std::lock_guard<std::mutex> guard(g_state_mutex);
        scripts_copy = g_scripts;
    }
    if (scripts_copy.empty()) return true;

    // Sort descending by priority_rank so lowest-priority mod loads first
    // and highest-priority (#1, rank 0) runs last and has final say on patches.
    std::stable_sort(scripts_copy.begin(), scripts_copy.end(),
                     [](const ActiveScript& a, const ActiveScript& b) {
                         return a.priority_rank > b.priority_rank;
                     });

    std::lock_guard<std::mutex> guard(g_script_mutex);
    bool all_ok = true;
    for (const ActiveScript& script : scripts_copy) {
        std::string content;
        std::string error;
        if (!read_verified_script_file(script, content, error)) {
            ++g_host.failed_scripts;
            std::string label;
            wide_to_utf8(script.source_path, label);
            record_script_error_locked(label + ": " + error);
            log_line("ERROR", "Script verification failed (%s): %s", label.c_str(), error.c_str());
            all_ok = false;
            continue;
        }
        if (!load_source_locked(script.mod_id, script.mod_name, script.source_path, content, error)) {
            all_ok = false;
        }
    }
    log_line("INFO", "Lua 5.4 host ready (loaded=%u, failed=%u, hooks=%u)",
             g_host.loaded_scripts, g_host.failed_scripts,
             static_cast<unsigned int>(g_host.hooks.size()));
    return all_ok;
}

bool script_host_has_matching_hooks(const std::wstring& resource_path) {
    std::lock_guard<std::mutex> guard(g_script_mutex);
    if (!g_host.L || g_host.hooks.empty()) return false;
    std::string path_utf8;
    if (!wide_to_utf8(resource_path, path_utf8) || path_utf8.empty()) return false;
    std::replace(path_utf8.begin(), path_utf8.end(), '\\', '/');
    const std::string lower_path = ascii_lower(std::move(path_utf8));
    for (const RegisteredResourceHook& hook : g_host.hooks) {
        if (wildcard_match_lower(hook.pattern_lower.c_str(), lower_path.c_str())) {
            return true;
        }
    }
    return false;
}

ScriptTransformResult apply_resource_scripts(const std::wstring& resource_path,
                                             std::vector<char>& bytes) {
    ScriptTransformResult result;
    std::lock_guard<std::mutex> guard(g_script_mutex);
    if (!g_host.L || g_host.hooks.empty()) return result;

    std::string path_utf8;
    if (!wide_to_utf8(resource_path, path_utf8) || path_utf8.empty()) return result;
    std::replace(path_utf8.begin(), path_utf8.end(), '\\', '/');
    const std::string lower_path = ascii_lower(path_utf8);

    lua_State* L = g_host.L;
    for (const RegisteredResourceHook& hook : g_host.hooks) {
        if (!wildcard_match_lower(hook.pattern_lower.c_str(), lower_path.c_str())) {
            continue;
        }
        ++result.hooks_matched;
        set_current_mod_table_locked(L, hook.mod_id, hook.mod_name);

        lua_rawgeti(L, LUA_REGISTRYINDEX, hook.callback_ref);
        lua_newtable(L);
        lua_pushlstring(L, path_utf8.data(), path_utf8.size());
        lua_setfield(L, -2, "path");
        lua_pushlstring(L, bytes.data(), bytes.size());
        lua_setfield(L, -2, "text");
        std::string mod_id_utf8;
        std::string mod_name_utf8;
        wide_to_utf8(hook.mod_id, mod_id_utf8);
        wide_to_utf8(hook.mod_name, mod_name_utf8);
        lua_pushlstring(L, mod_id_utf8.data(), mod_id_utf8.size());
        lua_setfield(L, -2, "mod_id");
        lua_pushlstring(L, mod_name_utf8.data(), mod_name_utf8.size());
        lua_setfield(L, -2, "mod_name");

        lua_sethook(L, &instruction_limit_hook, LUA_MASKCOUNT, kMaxLuaInstructionsPerCall);
        const int status = lua_pcall(L, 1, 1, 0);
        lua_sethook(L, nullptr, 0, 0);

        if (status != LUA_OK) {
            const char* err = lua_tostring(L, -1);
            std::string err_text = err ? err : "Lua callback error";
            lua_pop(L, 1);
            const std::string full_err = mod_name_utf8 + " (" + path_utf8 + "): " + err_text;
            record_script_error_locked(full_err);
            log_line("ERROR", "Lua resource callback failed: %s", full_err.c_str());
            if (result.error.empty()) result.error = full_err;
            continue;
        }

        if (lua_isstring(L, -1)) {
            size_t out_len = 0;
            const char* out_ptr = lua_tolstring(L, -1, &out_len);
            if (out_len > kMaxScriptOutputBytes) {
                const std::string full_err = mod_name_utf8 + " (" + path_utf8 + "): output exceeds 16 MiB";
                record_script_error_locked(full_err);
                log_line("ERROR", "Lua resource callback rejected: %s", full_err.c_str());
                if (result.error.empty()) result.error = full_err;
            } else if (out_len != bytes.size() ||
                       (out_len > 0 && std::memcmp(out_ptr, bytes.data(), out_len) != 0)) {
                bytes.assign(out_ptr, out_ptr + out_len);
                result.modified = true;
                ++result.hooks_modified;
                ++g_host.patches_applied;
                result.last_mod_id = hook.mod_id;
                result.last_mod_name = hook.mod_name;
            }
        }
        lua_pop(L, 1);
    }
    return result;
}

ScriptHostSummary script_host_summary() {
    std::lock_guard<std::mutex> guard(g_script_mutex);
    ScriptHostSummary out;
    out.loaded_scripts = g_host.loaded_scripts;
    out.failed_scripts = g_host.failed_scripts;
    out.registered_hooks = static_cast<unsigned int>(g_host.hooks.size());
    out.patches_applied = g_host.patches_applied;
    out.runtime_errors = g_host.runtime_errors;
    out.recent_errors.assign(g_host.recent_errors.begin(), g_host.recent_errors.end());
    return out;
}

} // namespace dt_hook
