---@meta
--- DirtTown ModLoader Lua 5.4 SDK type definitions (LuaLS / EmmyLua).
--- Add this folder to your workspace library settings for IDE autocomplete.

---@class DtModInfo
---@field id string Mod identifier from mod.toml (or folder name)
---@field name string Mod folder name

---@class DtResourceContext
---@field path string Normalized resource path inside data.pack (e.g. "machines/truck.toml")
---@field text string Current resource text/bytes before this script runs
---@field mod_id string ID of the mod owning this callback
---@field mod_name string Folder name of the mod owning this callback

---@class DtTomlApi
local dt_toml = {}

---Read a scalar value (number, boolean, string) or flat array (sequence table) from TOML text.
---Supports top-level keys ("mass") and dotted section keys ("body.color", "drive.engine_torque").
---@param text string
---@param key string
---@return number|boolean|string|(number|boolean|string)[]|nil
function dt_toml.get(text, key) end

---Return updated TOML text with `key` set to `value`, preserving comments and formatting.
---Accepts numbers, booleans, strings, or flat arrays (e.g. `{0.1, 0.7, 0.95}` for colors/vectors).
---Inserts the key into the target `[section]` if it does not already exist.
---@param text string
---@param key string
---@param value number|boolean|string|(number|boolean|string)[]
---@return string
function dt_toml.set(text, key, value) end

---Multiply an existing numeric TOML value by `factor`, returning updated TOML text.
---Returns `text` unchanged if `key` is missing or not numeric.
---@param text string
---@param key string
---@param factor number
---@return string
function dt_toml.mul(text, key, factor) end

---Add `delta` to an existing numeric TOML value, returning updated TOML text.
---Returns `text` unchanged if `key` is missing or not numeric.
---@param text string
---@param key string
---@param delta number
---@return string
function dt_toml.add(text, key, delta) end

---@class DtApi
---@field api_version string ModLoader script API version (e.g. "0.8.4")
---@field overlay_mode "DYNAMIC"|"ARCHIVE" Active overlay mode
---@field mod DtModInfo Metadata for the currently executing mod
---@field toml DtTomlApi Comment-preserving TOML patching helpers
dt = {}

---Check whether an optional SDK capability is active on this build.
---@param capability "logging"|"resource_patch"|"toml_patch"|"in_game_ui"|"tick_events"|"input_api"|"vehicle_api"|"world_api"|string
---@return boolean
function dt.has(capability) end

---Write an informational message to the ModLoader log attributed to this mod.
---@param message string
function dt.log(message) end

---Write a warning message to the ModLoader log attributed to this mod.
---@param message string
function dt.warn(message) end

---Write an error message to the ModLoader log attributed to this mod.
---@param message string
function dt.error(message) end

---Register a resource patch callback invoked when the game opens a matching resource in Dynamic Overlay mode.
---`pattern` may be an exact path ("machines/truck.toml") or wildcard ("machines/*.toml").
---Return a string to replace the resource contents, or return nil to leave it unchanged.
---@param pattern string
---@param callback fun(ctx: DtResourceContext): string|nil
function dt.on_resource(pattern, callback) end
