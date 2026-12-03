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

---@class DtFrameContext
---@field dt number Seconds since the previous frame (ImGuiIO::DeltaTime)
---@field frame integer Monotonic rendered frame counter
---@field width number Viewport width in pixels
---@field height number Viewport height in pixels
---@field in_menu boolean True when the main menu rendered during this frame

---@class DtUiPanelOptions
---@field x? number Initial X screen position in pixels (default auto-staggered)
---@field y? number Initial Y screen position in pixels (default auto-staggered)
---@field width? number Panel content width in pixels (180..900, default 320)
---@field open? boolean Whether the panel starts open (default true)
---@field hud? boolean When true, renders as a fixed translucent HUD overlay without a close button

---@alias DtUiColor "default"|"muted"|"ok"|"warn"|"error"|number[]

---@class DtUiDrawContext
local dt_ui_draw = {}

---Draw wrapped text with an optional named color ("ok", "warn", "error", "muted") or {r, g, b [, a]} in 0..1.
---@param message string
---@param color? DtUiColor
function dt_ui_draw.text(message, color) end

---Draw a bold section header inside the panel.
---@param title string
function dt_ui_draw.header(title) end

---Draw a native Dirt Town styled button. Returns true on the frame it is clicked.
---@param label string
---@param active? boolean Highlight button as active
---@return boolean clicked
function dt_ui_draw.button(label, active) end

---Draw a checkbox toggle button. Returns the updated boolean value and whether it changed this frame.
---@param label string
---@param value boolean
---@return boolean new_value
---@return boolean changed
function dt_ui_draw.checkbox(label, value) end

---Draw a progress-bar stepper slider with `-` and `+` buttons. Returns the updated number and whether it changed.
---@param label string
---@param value number
---@param min number
---@param max number
---@param step? number Increment per click (defaults to 5% of range)
---@return number new_value
---@return boolean changed
function dt_ui_draw.slider(label, value, min, max, step) end

---Draw a native filled progress bar (fraction clamped to 0.0..1.0) with an optional label above it.
---@param fraction number
---@param label? string
function dt_ui_draw.progress(fraction, label) end

---Draw a horizontal divider line.
function dt_ui_draw.separator() end

---Place the next widget on the same horizontal row.
---@param spacing? number Horizontal spacing in pixels
function dt_ui_draw.same_line(spacing) end

---Insert vertical empty space (default 6 px).
---@param height? number
function dt_ui_draw.spacer(height) end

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

---@class DtEventsApi
local dt_events = {}

---Register a callback invoked once per rendered frame on the render thread.
---Requires capability `"frame_events"`. Automatically disabled after 3 consecutive runtime errors.
---@param callback fun(frame: DtFrameContext)
function dt_events.on_frame(callback) end

---@class DtUiApi
local dt_ui = {}

---Register a native-styled Dear ImGui panel or HUD overlay drawn every frame (both in menus and gameplay).
---Requires capability `"in_game_ui"`. Players can toggle all Lua panels with Ctrl+F11 or in MODS -> Diagnostics.
---@param id string Unique panel identifier within this mod
---@param title string Visible header title
---@param draw_fn fun(ui: DtUiDrawContext)
---@param options? DtUiPanelOptions
function dt_ui.panel(id, title, draw_fn, options) end

---Open or close a panel registered by this mod.
---@param id string
---@param open boolean
---@return boolean found
function dt_ui.set_open(id, open) end

---Check whether a panel registered by this mod is currently open.
---@param id string
---@return boolean open
function dt_ui.is_open(id) end

---Return whether Lua UI panels are globally visible (toggled by Ctrl+F11).
---@return boolean visible
function dt_ui.is_visible() end

---Set global visibility for Lua UI panels.
---@param visible boolean
function dt_ui.set_visible(visible) end

---@class DtApi
---@field api_version string ModLoader script API version (e.g. "0.8.5")
---@field overlay_mode "DYNAMIC"|"ARCHIVE" Active overlay mode
---@field mod DtModInfo Metadata for the currently executing mod
---@field toml DtTomlApi Comment-preserving TOML patching helpers
---@field events DtEventsApi Frame & lifecycle event hooks
---@field ui DtUiApi Native in-game Dear ImGui panel & HUD API
dt = {}

---Check whether an optional SDK capability is active on this build.
---@param capability "logging"|"resource_patch"|"toml_patch"|"in_game_ui"|"frame_events"|"tick_events"|"input_api"|"vehicle_api"|"world_api"|string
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
