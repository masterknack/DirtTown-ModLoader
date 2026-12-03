#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct lua_State;

namespace dt_hook {

constexpr size_t kMaxStorageFileBytes = 64 * 1024;
constexpr int kMaxJsonDepth = 8;
constexpr size_t kMaxJsonObjectKeys = 256;
constexpr size_t kMaxJsonArrayItems = 512;

struct JsonValue {
    enum class Type : uint8_t {
        Null = 0,
        Bool,
        Number,
        String,
        Array,
        Object,
    };

    Type type = Type::Null;
    bool bool_val = false;
    double num_val = 0.0;
    std::string str_val;
    std::vector<JsonValue> arr_val;
    std::map<std::string, JsonValue> obj_val;

    static JsonValue make_null() { return JsonValue{}; }
    static JsonValue make_bool(bool v) { JsonValue j; j.type = Type::Bool; j.bool_val = v; return j; }
    static JsonValue make_number(double v) { JsonValue j; j.type = Type::Number; j.num_val = v; return j; }
    static JsonValue make_string(std::string v) { JsonValue j; j.type = Type::String; j.str_val = std::move(v); return j; }
    static JsonValue make_array() { JsonValue j; j.type = Type::Array; return j; }
    static JsonValue make_object() { JsonValue j; j.type = Type::Object; return j; }
};

bool json_parse(const std::string& text, JsonValue& out, std::string& err_out);
std::string json_stringify(const JsonValue& value, bool pretty = false);

// Safe Lua <-> JsonValue conversion (rejects functions/userdata/threads/cycles, enforces depth & size limits).
bool json_from_lua(lua_State* L, int index, JsonValue& out, std::string& err_out, int depth = 0);
void json_push_lua(lua_State* L, const JsonValue& value);

// Sandboxed per-mod persistent storage under `<modloader>/mod-data/<mod_id>.json`.
bool mod_storage_valid_mod_id(const std::wstring& mod_id, std::wstring& safe_name_out);
std::wstring mod_storage_directory();
bool mod_storage_get(const std::wstring& mod_id, const std::string& key, JsonValue& out);
bool mod_storage_set(const std::wstring& mod_id, const std::string& key, const JsonValue& value, std::string& err_out);
bool mod_storage_delete(const std::wstring& mod_id, const std::string& key);
void mod_storage_clear(const std::wstring& mod_id);
bool mod_storage_save(const std::wstring& mod_id, std::string& err_out);
void mod_storage_flush_dirty(double dt_seconds, bool force = false);
void mod_storage_shutdown();

} // namespace dt_hook
