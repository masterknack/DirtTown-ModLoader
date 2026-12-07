---@meta
--- DirtTown ModLoader SDK 0.8.13-dev9 — Lua 5.4 type definitions (LuaLS / EmmyLua).
--- Add this folder to your workspace library settings for IDE autocomplete.

---@class DtModInfo
---@field id string Mod identifier from mod.toml (or folder name)
---@field name string Mod folder name

---@class DtTomlDoc
---Zero-copy native TOML document handle allocated outside the 8 MiB Lua VM heap.
---Valid only during the `dt.on_toml` or `dt.on_resource` callback that received it.
local dt_toml_doc = {}

---Read a scalar value (number, boolean, string) or flat array from the native TOML document.
---@param key string Top-level key ("minimap") or dotted section key ("drive.max_speed")
---@return number|boolean|string|(number|boolean|string)[]|nil
function dt_toml_doc:get(key) end

---Set `key` to `value` in-place (preserving comments and formatting; inserts key/section if missing).
---Returns `self` for method chaining.
---@param key string
---@param value number|boolean|string|(number|boolean|string)[]
---@return DtTomlDoc self
function dt_toml_doc:set(key, value) end

---Multiply an existing numeric TOML value in-place by `factor`. Returns `self`.
---@param key string
---@param factor number
---@return DtTomlDoc self
function dt_toml_doc:mul(key, factor) end

---Add `delta` to an existing numeric TOML value in-place. Returns `self`.
---@param key string
---@param delta number
---@return DtTomlDoc self
function dt_toml_doc:add(key, delta) end

---Return the current byte size of the native TOML document.
---@return integer bytes
function dt_toml_doc:size() end

---@class DtResourceContext
---@field path string Normalized resource path inside data.pack (e.g. "machines/truck.toml")
---@field text string Current resource text/bytes (loaded lazily into Lua memory on access; for >4 MiB TOML use `ctx.toml` or `dt.on_toml`)
---@field size integer Current resource size in bytes
---@field toml DtTomlDoc Zero-copy native TOML document handle (works on multi-megabyte TOML without using Lua VM heap)
---@field mod_id string ID of the mod owning this callback
---@field mod_name string Folder name of the mod owning this callback

---@alias DtGameState "loading"|"menu"|"gameplay"|"pause"
---@alias DtUiScope "gameplay"|"menu"|"loading"|"all"
---@alias DtUiAnchor "top_left"|"top_center"|"top_right"|"bottom_left"|"bottom_center"|"bottom_right"|"tl"|"tc"|"tr"|"bl"|"bc"|"br"
---@alias DtNotifyKind "info"|"ok"|"warn"|"error"
---@alias DtLifecycleEvent "loading_enter"|"loading_exit"|"menu_enter"|"game_enter"|"pause_enter"|"pause_exit"|"state_change"|"focus_lost"|"focus_gained"|"map_loaded"|"map_unloading"|"map_unloaded"

---@class DtFrameContext
---@field dt number Seconds since the previous frame (ImGuiIO::DeltaTime)
---@field frame integer Monotonic rendered frame counter
---@field width number Viewport width in pixels
---@field height number Viewport height in pixels
---@field in_menu boolean True when the main menu rendered during this frame
---@field focused boolean True while Dirt Town's window is in the foreground
---@field state DtGameState Current lifecycle state ("loading" | "menu" | "gameplay" | "pause")

---@class DtUiPanelToolbarOptions
---@field label? string Short button label shown in the opt-in Mod Toolbar

---@class DtUiPanelOptions
---@field x? number Initial X screen position in pixels (default auto-staggered; ignored when `anchor` is set)
---@field y? number Initial Y screen position in pixels (default auto-staggered; ignored when `anchor` is set)
---@field anchor? DtUiAnchor Screen-edge/corner anchor that adapts automatically to resolution ("top_left", "top_center", "top_right", "bottom_left", "bottom_center", "bottom_right")
---@field offset_x? number Horizontal pixel offset from `anchor` (defaults to 16px inward for left/right anchors, 0 for center)
---@field offset_y? number Vertical pixel offset from `anchor` (defaults to 16px inward for top/bottom anchors)
---@field width? number Panel content width in pixels (180..900 default; 80..900 when `hud` and `frameless` are true; default 320)
---@field open? boolean Whether the panel starts open (default true)
---@field hud? boolean When true, renders as a fixed translucent HUD overlay without a close button
---@field frameless? boolean When true together with `hud = true`, skips the warm-paper panel frame and title header (for custom HUD shapes like circular minimaps)
---@field show_in? DtUiScope Where this panel renders and accepts its hotkey ("gameplay" by default, "menu", "loading", or "all")
---@field hotkey? string Optional per-panel toggle shortcut (e.g. "F9", "Ctrl+F9", "Alt+Shift+M"). Reserved: Ctrl+F11, Ctrl+F12.
---@field auto_cursor? boolean When true (non-HUD), opening this panel in gameplay automatically unlocks the cursor and closing it (via hotkey or X) locks the cursor back when no other auto_cursor panel remains open.
---@field toolbar? boolean|string|DtUiPanelToolbarOptions Opt-in Mod Toolbar button: pass `true` (uses panel title), a short label string, or `{ label = "..." }`. Toolbar stays completely hidden when no mod registers an item.

---@class DtTimerOptions
---@field sim? boolean When true, counts simulation time (pauses in menus and gameplay pause); defaults to false (real session time)

---@class DtHotkeyOptions
---@field when? DtUiScope Where this hotkey is active ("gameplay" by default, "menu", "loading", or "all")

---@alias DtUiColor "default"|"muted"|"info"|"ok"|"warn"|"error"|number[]
---@alias DtUiBadgeKind "default"|"muted"|"info"|"ok"|"live"|"warn"|"restart"|"error"|number[]
---@alias DtUiPresetOption string|{ label: string, value?: any }

---@class DtUiDrawContext
local dt_ui_draw = {}

---Draw wrapped text with an optional named color ("info", "ok", "warn", "error", "muted") or {r, g, b [, a]} in 0..1.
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

---Draw a compact lower-scale native button for inline actions, resets, and dense rows.
---@param label string
---@param active? boolean Highlight button as active
---@return boolean clicked
function dt_ui_draw.small_button(label, active) end

---Draw a checkbox toggle button. Returns the updated boolean value and whether it changed this frame.
---@param label string
---@param value boolean
---@return boolean new_value
---@return boolean changed
function dt_ui_draw.checkbox(label, value) end

---Draw an ON/OFF pill toggle button. Returns the updated boolean value and whether it changed this frame.
---@param label string
---@param value boolean
---@return boolean new_value
---@return boolean changed
function dt_ui_draw.toggle(label, value) end

---Draw an interactive draggable slider track with `-` and `+` fine-step buttons.
---@param label string
---@param value number
---@param min number
---@param max number
---@param step? number Increment per step (defaults to 5% of range)
---@param unit? string Optional display unit suffix (e.g. "%", "km/h", "°C")
---@return number new_value
---@return boolean changed
function dt_ui_draw.slider(label, value, min, max, step, unit) end

---Draw an interactive integer-snapped draggable slider with `-` and `+` buttons.
---@param label string
---@param value integer
---@param min integer
---@param max integer
---@param step? integer Increment per step (default 1)
---@param unit? string Optional display unit suffix
---@return integer new_value
---@return boolean changed
function dt_ui_draw.slider_int(label, value, min, max, step, unit) end

---Draw a compact key-value stepper row with `-` and `+` buttons.
---@param label string
---@param value number
---@param min number
---@param max number
---@param step? number Increment per click (default 1)
---@param unit? string Optional display unit suffix
---@return number new_value
---@return boolean changed
function dt_ui_draw.stepper(label, value, min, max, step, unit) end

---Draw a horizontal tab bar with active highlight and divider line.
---@param items string[] 1..16 tab labels
---@param active_index? integer 1-based active tab index (default 1)
---@param per_row? integer Maximum tabs per horizontal row (default 4)
---@return integer selected_index
---@return boolean changed
function dt_ui_draw.tabs(items, active_index, per_row) end

---Draw a compact selector (`<`, expandable scrollable dropdown list, `>`) for 1..64 options.
---@param label string
---@param items string[] 1..64 option labels
---@param selected_index? integer 1-based selected index (default 1)
---@param max_height? number Optional max dropdown scroll height in pixels (default 168)
---@return integer selected_index
---@return boolean changed
function dt_ui_draw.combo(label, items, selected_index, max_height) end

---Draw a full-width clickable list row with paper-ink hover/selection styling and optional right-aligned text.
---@param label string
---@param selected? boolean
---@param right_text? string
---@param right_color? DtUiColor
---@return boolean clicked
function dt_ui_draw.selectable(label, selected, right_text, right_color) end

---@alias DtUiListItem string|{ label: string, right?: string, color?: DtUiColor }

---Draw a scrollable single-selection ListBox (0..256 items).
---@param label? string Optional header label (displays selected / count)
---@param items DtUiListItem[]
---@param selected_index? integer 1-based selected index
---@param height? number Scroll container height in pixels (default 140, clamped 44..480)
---@return integer selected_index
---@return boolean changed
function dt_ui_draw.listbox(label, items, selected_index, height) end

---@alias DtUiMultiItem string|{ key?: string, label: string, right?: string }

---Draw a scrollable multi-selection ListBox. Toggles boolean entries in `selected_map` in place.
---@param label? string Optional header label (displays checked / total)
---@param items DtUiMultiItem[]
---@param selected_map table<string|integer, boolean>
---@param height? number Scroll container height in pixels (default 140, clamped 44..480)
---@return string|integer|nil changed_key
---@return boolean changed
function dt_ui_draw.multi_select(label, items, selected_map, height) end

---Draw a compact single-row segmented control bar for 1..8 options.
---@param label? string Optional caption above the segmented bar
---@param items string[]
---@param selected_index? integer 1-based selected index (default 1)
---@return integer selected_index
---@return boolean changed
function dt_ui_draw.segmented(label, items, selected_index) end

---Draw a compact single-line mouse-draggable numeric field (drag horizontally; Shift = 0.25x, Ctrl = 4x; click `<`/`>` to step).
---@param label string
---@param value number
---@param speed? number Step size per drag unit / click (default 1)
---@param min_val? number Minimum value
---@param max_val? number Maximum value
---@param unit? string Optional unit suffix
---@return number value
---@return boolean changed
function dt_ui_draw.drag_number(label, value, speed, min_val, max_val, unit) end

---Draw an interactive single-line text input box (click to focus, Enter submits, Esc cancels, Backspace deletes).
---@param label string
---@param value string
---@param max_len? integer Maximum string length (1..256, default 64)
---@return string value
---@return boolean changed
---@return boolean submitted
function dt_ui_draw.input_text(label, value, max_len) end

---Draw an interactive keybind capture button (click, then press any key + Ctrl/Alt/Shift; Esc/Backspace clears).
---@param label string
---@param combo string Current hotkey string (e.g. "Ctrl+Shift+U" or "")
---@return string combo
---@return boolean changed
function dt_ui_draw.keybind(label, combo) end

---@class DtUiTableOptions
---@field height? number Optional scrollable body height in pixels
---@field widths? number[] Optional relative column weights
---@field selected? integer Optional 1-based highlighted row index
---@field id? string Optional stable scroll ID

---Draw a native multi-column data table with alternating row shading and optional scrollable body.
---Returns the 1-based clicked row index or nil.
---@param headers string[] 1..8 column headers
---@param rows (string|number)[][] 0..256 rows
---@param opts? DtUiTableOptions
---@return integer|nil clicked_row
function dt_ui_draw.table(headers, rows, opts) end

---Begin a styled visual grouping card header with colored left accent stripe. Always pair with `ui.end_card()`.
---@param title string
---@param subtitle? string
---@param kind? "info"|"ok"|"warn"|"error"|"neutral"
function dt_ui_draw.begin_card(title, subtitle, kind) end

---End the innermost visual card opened by `ui.begin_card`.
function dt_ui_draw.end_card() end

---Begin a multi-column layout (1..4 equal-width columns). Advance with `ui.next_column()` and close with `ui.end_columns()`.
---@param count integer Number of columns (1..4)
function dt_ui_draw.begin_columns(count) end

---Advance cursor to the next column inside a `ui.begin_columns` region.
function dt_ui_draw.next_column() end

---End the innermost `ui.begin_columns` region and restore full panel width below the tallest column.
function dt_ui_draw.end_columns() end

---@class DtUiPlotOptions
---@field min? number Manual Y-axis minimum (auto-scaled when omitted)
---@field max? number Manual Y-axis maximum (auto-scaled when omitted)
---@field height? number Plot height in pixels (default 68, clamped 28..300)
---@field color? DtUiColor Series color
---@field overlay? string Optional caption drawn inside top-left of the plot

---Draw a dynamic real-time line chart with interactive hover crosshair readout.
---@param label? string
---@param values number[] Up to 256 numeric samples
---@param opts? DtUiPlotOptions
function dt_ui_draw.plot_lines(label, values, opts) end

---Draw a dynamic vertical bar chart / histogram with interactive hover highlight.
---@param label? string
---@param values number[] Up to 256 numeric samples
---@param opts? DtUiPlotOptions
function dt_ui_draw.plot_bars(label, values, opts) end

---@alias DtUiCanvasCmd
---| { [1]: "clear", [2]?: DtUiColor, [3]?: number }
---| { [1]: "rect", [2]: number, [3]: number, [4]: number, [5]: number, [6]: DtUiColor, [7]?: number }
---| { [1]: "border", [2]: number, [3]: number, [4]: number, [5]: number, [6]: DtUiColor, [7]?: number }
---| { [1]: "line", [2]: number, [3]: number, [4]: number, [5]: number, [6]: DtUiColor, [7]?: number }
---| { [1]: "dot", [2]: number, [3]: number, [4]: number, [5]: DtUiColor }
---| { [1]: "circle", [2]: number, [3]: number, [4]: number, [5]: DtUiColor }
---| { [1]: "ring", [2]: number, [3]: number, [4]: number, [5]: number, [6]: DtUiColor }
---| { [1]: "arc", [2]: number, [3]: number, [4]: number, [5]: number, [6]: number, [7]: number, [8]: DtUiColor }
---| { [1]: "tri", [2]: number, [3]: number, [4]: number, [5]: number, [6]: number, [7]: number, [8]: DtUiColor }
---| { [1]: "text", [2]: number, [3]: number, [4]: string, [5]?: DtUiColor, [6]?: "left"|"center"|"right" }

---Draw an interactive 2D vector canvas (radar, minimap, analog gauge, custom overlay) with up to 512 draw commands.
---`"clear"` as command `[1]` overrides/clears the default canvas backing (pass transparent `{0,0,0,0}` or omit color for frameless HUD transparency).
---`"arc"` angles use clockwise degrees from 12 o'clock (`0` = top, `90` = right, `180` = bottom, `225..495` = 270 deg gauge sweep).
---Returns click state, mouse coordinates relative to canvas top-left, and hover state.
---@param id string
---@param width number
---@param height number
---@param commands DtUiCanvasCmd[]
---@return boolean clicked
---@return number rel_x
---@return number rel_y
---@return boolean hovered
function dt_ui_draw.canvas(id, width, height, commands) end

---Draw a dynamic procedural pixel image / heatmap / heightmap preview (1..64 x 1..64 grid of colors).
---@param label? string
---@param width integer 1..64
---@param height integer 1..64
---@param pixels (DtUiColor|nil)[] Row-major `width * height` color entries (nil = transparent)
---@param scale? number Optional pixel size in screen pixels (auto-fits panel width when omitted)
function dt_ui_draw.pixel_image(label, width, height, pixels, scale) end

---@class DtUiTextBoxOpts
---@field max_len? integer Maximum text length (1..2048, default 512)
---@field height? number Box height in pixels (default 24 single-line, 72 multiline)
---@field multiline? boolean Enable word-wrapped multiline editing (Enter adds newline, Ctrl+Enter submits)
---@field read_only? boolean Display-only text box (ignores keyboard input)
---@field placeholder? string Placeholder text shown when empty and unfocused

---Draw a single-line or multiline text box (`v0.8.12+`).
---@param label? string
---@param value string
---@param options? DtUiTextBoxOpts|integer Options table or integer `max_len`
---@return string text
---@return boolean changed
---@return boolean submitted
function dt_ui_draw.text_box(label, value, options) end

---Alias for `ui.text_box` (`v0.8.12+`).
---@param label? string
---@param value string
---@param options? DtUiTextBoxOpts|integer
---@return string text
---@return boolean changed
---@return boolean submitted
function dt_ui_draw.textbox(label, value, options) end

---@class DtUiComboBoxOpts
---@field max_height? number Maximum expanded dropdown height in pixels (56..360, default 156)
---@field searchable? boolean Show an inline live filter box at the top of the expanded dropdown
---@field placeholder? string Placeholder shown when no item is selected

---Draw a dropdown ComboBox (`[ Selected ▼ ]`) with auto-scrolling and optional live search (`v0.8.12+`).
---@param label? string
---@param items (string|DtUiListItem)[] 1..256 options
---@param selected integer 1-based currently selected index
---@param options? DtUiComboBoxOpts
---@return integer selected
---@return boolean changed
function dt_ui_draw.combobox(label, items, selected, options) end

---@class DtUiTabItem
---@field label string Tab title
---@field badge? string Optional short status badge rendered inside the tab pill

---Begin a framed TabView container with a connected tab strip and optional per-tab badges (`v0.8.12+`).
---Always pair with `ui.end_tab_view()` (auto-unwound on Lua error).
---@param id string Unique tab view identifier
---@param tabs (string|DtUiTabItem)[] 1..24 tabs
---@param active_index integer 1-based active tab index
---@return integer active_index
---@return boolean changed
function dt_ui_draw.begin_tab_view(id, tabs, active_index) end

---Close a TabView container opened with `ui.begin_tab_view` (`v0.8.12+`).
function dt_ui_draw.end_tab_view() end

---@class DtUiImageOpts
---@field label? string Optional caption rendered above the image
---@field width? number Display width in screen pixels (auto-fits panel width when omitted)
---@field height? number Display height in screen pixels (preserves aspect ratio when omitted)
---@field overlays? DtUiCanvasCmd[] Optional vector overlays drawn crisp on top of the scaled image

---Render a retained dynamic RGBA32 image created via `dt.ui.create_image` (`v0.8.12+`).
---Returns click state, display-local coordinates `(rel_x, rel_y)`, and hover state.
---@param img_or_id DtUiImage|string Image handle or ID string from `dt.ui.create_image`
---@param options? DtUiImageOpts
---@return boolean clicked
---@return number rel_x
---@return number rel_y
---@return boolean hovered
function dt_ui_draw.image(img_or_id, options) end

---@class DtUiMapCircleOpts
---@field radius? number Circle radius in pixels (36..220, default 92)
---@field zoom_meters? number Visible map diameter across the circle in meters (25..1200, default 180; alias `zoom`)
---@field center_x? number World X center override (defaults to active vehicle or local player position)
---@field center_z? number World Z center override
---@field player_yaw? number Player arrow clockwise yaw in radians (`atan(dir.x, -dir.z)`)
---@field heading? number Map rotation clockwise heading in radians when `rotate` is true
---@field rotate? boolean Rotate the map with `heading` (Heading-Up when true, North-Up when false; alias `rotate_with_heading`)
---@field opacity? number Overall widget opacity 0.15..1.0 (default 0.94)
---@field source? "auto"|"site_map"|"minimap"|"radar" Preferred map texture (`"auto"` tries `site_map` then `minimap`, default `"auto"`)
---@field show_north? boolean Draw rotating North (`N`) pill on the rim when `show_compass` is false (default true)
---@field show_compass? boolean Draw outer 360° compass ring with radial ticks and N/E/S/W markers (default true)
---@field top_label? string Optional short centered pill label rendered above the top bezel (e.g. `"14:25"`)
---@field bg_color? DtUiColor Inner disc / out-of-bounds background color (`{0,0,0,0}` for transparent edge)
---@field show_player? boolean Draw center directional chevron for player/vehicle (default true; alias `show_player_arrow`)
---@field show_markers? boolean Draw `dt.map.set_marker` waypoints (default true)
---@field show_vehicles? boolean Draw vehicles from `dt.vehicle.list()` (default true)
---@field border_color? DtUiColor Outer ring color
---@field player_color? DtUiColor Center arrow chevron color
---@field vehicle_color? DtUiColor Vehicle dot color

---@class DtUiMapCircleInfo
---@field source "site_map"|"minimap"|"none" Texture used for the circle background (`"none"` = radar grid fallback)
---@field hovered boolean
---@field x number Mouse X relative to circle bounds (pixels)
---@field y number Mouse Y relative to circle bounds (pixels)

---Render a circular topographic minimap widget (`v0.8.13+`). Requires `in_game_ui` + `map_api` (`"site_minimap"`).
---@param id string Unique widget ID inside this panel
---@param options? DtUiMapCircleOpts
---@return boolean clicked
---@return DtUiMapCircleInfo info
function dt_ui_draw.map_circle(id, options) end

---Draw a row of compact preset buttons. Returns the selected value (or 1-based index for string entries) and whether it changed.
---@param label? string Optional caption above the preset row
---@param items DtUiPresetOption[] 1..16 preset entries
---@param current? any Currently active index or value to highlight
---@return any selected
---@return boolean changed
function dt_ui_draw.presets(label, items, current) end

---Draw a two-column key-value readout row (label left, value right).
---@param label string
---@param value string
---@param color? DtUiColor Optional color for the value text
function dt_ui_draw.row(label, value, color) end

---Draw a compact rounded status pill badge (composable with `ui.same_line()`).
---@param text string
---@param kind? DtUiBadgeKind Named badge style ("live", "restart", "ok", "info", "warn", "error", "muted") or {r, g, b [, a]}
function dt_ui_draw.badge(text, kind) end

---Draw a warm-paper tinted inline status/callout banner with a colored left accent bar.
---@param message string
---@param kind? DtNotifyKind Banner style ("info" default, "ok", "warn", "error")
function dt_ui_draw.banner(message, kind) end

---Draw a collapsible accordion header with persistent per-panel open state. Returns true while expanded.
---@param title string
---@param default_open? boolean Initial expanded state (default false)
---@return boolean is_open
function dt_ui_draw.section(title, default_open) end

---Begin a scrollable child region inside the panel (height 20..2000 px, max nesting depth 4). Always pair with `ui.end_scroll()`.
---@param id string
---@param height number
---@return boolean visible
function dt_ui_draw.begin_scroll(id, height) end

---End the innermost scrollable child region opened by `ui.begin_scroll`.
function dt_ui_draw.end_scroll() end

---Draw a bordered color preview square with an optional label beside it.
---@param label string
---@param r number|number[] Red channel in 0..1, or `{ r, g, b }` table
---@param g? number Green channel in 0..1 (or pixel size when `r` is a table)
---@param b? number Blue channel in 0..1
---@param size? number Optional swatch size in pixels
function dt_ui_draw.color_swatch(label, r, g, b, size) end

---Draw a compact RGB color editor (live swatch preview, quick color presets, and R/G/B draggable tracks).
---@param label string
---@param r number Red channel in 0..1
---@param g number Green channel in 0..1
---@param b number Blue channel in 0..1
---@return number r
---@return number g
---@return number b
---@return boolean changed
function dt_ui_draw.color_picker(label, r, g, b) end

---Draw a native filled progress bar (fraction clamped to 0.0..1.0) with optional label and fill color.
---@param fraction number
---@param label? string
---@param color? DtUiColor
function dt_ui_draw.progress(fraction, label, color) end

---Draw a horizontal divider line.
function dt_ui_draw.separator() end

---Return true when the mouse cursor is hovering over the previous widget drawn in this panel.
---Requires capability `"ui_widgets"`. Always false inside non-interactive HUD overlays.
---@return boolean hovered
function dt_ui_draw.is_hovered() end

---Show a floating tooltip bubble if the previous widget in this panel is hovered.
---Returns whether the previous widget was hovered. Requires capability `"ui_widgets"`.
---@param text string Tooltip text
---@return boolean hovered
function dt_ui_draw.tooltip(text) end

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
---Returns a handle ID that can be passed to `dt.events.off(id)`.
---@param callback fun(frame: DtFrameContext)
---@return integer handle
function dt_events.on_frame(callback) end

---Register a callback invoked on every fixed-timestep gameplay simulation tick (typically 60 Hz, dt = 1/60 s).
---Does not fire during main menu idle, pause, backdrop pre-simulation, or replay seek.
---Requires capability `"tick_events"`. Automatically disabled after 3 consecutive runtime errors.
---Returns a handle ID that can be passed to `dt.events.off(id)`.
---@param callback fun(dt: number, tick: integer)
---@return integer handle
function dt_events.on_tick(callback) end

---Subscribe to a game lifecycle event or custom mod event:
---Built-in lifecycle events: `"loading_enter"`, `"loading_exit"`, `"menu_enter"`, `"game_enter"`, `"pause_enter"`, `"pause_exit"`, `"state_change"` (`fn(new_state, prev_state)`), `"focus_lost"`, `"focus_gained"`, `"map_loaded"` (`fn(map)`), `"map_unloading"` (`fn(map)`), `"map_unloaded"` (`fn(map)`).
---Custom events: any 1..64 char name matching `[A-Za-z0-9_.:-]` (e.g. `"economy:payout"`), emitted via `dt.events.emit(name, payload)`.
---Returns a handle ID that can be passed to `dt.events.off(id)`.
---@param event DtLifecycleEvent|string
---@param callback fun(...: any)
---@return integer handle
function dt_events.on(event, callback) end

---Emit a custom mod event to all subscribed `dt.events.on(name, fn)` listeners across mods.
---Reserved lifecycle event names cannot be emitted. `payload` (optional) must be JSON-serializable and is deep-copied per listener for isolation.
---Returns the number of listeners notified.
---@param name string
---@param payload? any
---@return integer notified_count
function dt_events.emit(name, payload) end

---Unsubscribe a callback, timer, hotkey, or standalone toolbar button registered by this mod (`on_frame`, `on_tick`, `on`, `after`, `every`, `on_hotkey`, `toolbar_button`).
---Returns true if the handle existed and belonged to this mod.
---@param handle integer
---@return boolean removed
function dt_events.off(handle) end

---Schedule a one-shot callback to run after `seconds`. Pass `{ sim = true }` to pause the timer in menus and pause.
---Returns a handle ID that can be canceled with `dt.events.off(id)`.
---@param seconds number
---@param callback fun()
---@param options? DtTimerOptions
---@return integer handle
function dt_events.after(seconds, callback, options) end

---Schedule a repeating callback every `seconds` (clamped to >= 0.01s). Pass `{ sim = true }` to count simulation time only.
---Returns a handle ID that can be stopped with `dt.events.off(id)`.
---@param seconds number
---@param callback fun()
---@param options? DtTimerOptions
---@return integer handle
function dt_events.every(seconds, callback, options) end

---Return the current game lifecycle state (`"loading"`, `"menu"`, `"gameplay"`, or `"pause"`).
---@return DtGameState state
function dt_events.state() end

---@class DtTimeApi
local dt_time = {}

---Return monotonic session elapsed time in seconds (advances on rendered frames).
---@return number seconds
function dt_time.now() end

---Return accumulated live gameplay simulation time in seconds (pauses in menus and gameplay pause).
---@return number seconds
function dt_time.sim() end

---@class DtInputApi
local dt_input = {}

---Return true while a named game action (from bindings.toml / key_layouts.toml / pad_layouts.toml,
---e.g. `"machines.brake"`, `"machines.drive"`, `"player.jump"`, `"player.camera"`) is held down.
---Safely returns false for unknown action names, when `"input_api"` is unavailable, or when menus/ImGui capture input.
---@param action string
---@return boolean down
function dt_input.is_down(action) end

---Return true on the rising edge when a named game action was just pressed.
---Inside `dt.events.on_tick` this uses a latched per-tick edge so fast taps at high FPS are never missed and low-FPS multi-tick frames never double-fire.
---Inside `dt.events.on_frame` / `dt.ui.panel` this reports the per-frame rising edge.
---Safely returns false for unknown action names or when menus/ImGui capture input.
---@param action string
---@return boolean pressed
function dt_input.just_pressed(action) end

---Return the live analog/bipolar axis value in `[-1.0, 1.0]` for a named game action
---(combining keyboard, mouse, gamepad, and dual-stick/wheel bindings).
---Button/trigger actions return `1.0` while pressed and `0.0` otherwise.
---Safely returns `0.0` for unknown action names or when menus/ImGui capture input.
---@param action string
---@return number value
function dt_input.axis(action) end

---Return true when gameplay input is currently muted (main menu, pause, unfocused window, MODS panel open, or ImGui capturing keyboard/text input).
---@return boolean captured
function dt_input.is_captured() end

---Register a standalone keyboard shortcut for headless/background mods (no UI panel required).
---Accepts combos like `"F8"`, `"Alt+B"`, `"Ctrl+Shift+M"` (`Ctrl+F11` and `Ctrl+F12` are reserved).
---Returns a handle ID (or `nil` if the combo is invalid/reserved) removable via `dt.input.off_hotkey(id)` or `dt.events.off(id)`.
---@param combo string
---@param callback fun()
---@param options? DtHotkeyOptions
---@return integer|nil handle
function dt_input.on_hotkey(combo, callback, options) end

---Remove a standalone hotkey previously registered by this mod via `dt.input.on_hotkey`.
---@param handle integer
---@return boolean removed
function dt_input.off_hotkey(handle) end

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

---Set global visibility for Lua UI panels. Turning visibility off also disables UI cursor mode.
---@param visible boolean
function dt_ui.set_visible(visible) end

---Return true when in-game UI cursor mode (`Ctrl+F12`) is currently unlocking the mouse cursor during gameplay.
---Always returns false if the cursor-mode hook is unavailable on this build.
---@return boolean active
function dt_ui.is_cursor_mode() end

---Enable or disable in-game UI cursor mode programmatically during gameplay (same effect as pressing `Ctrl+F12`).
---Automatically turns off when entering a menu, unfocusing the game, pressing `Esc`, or hiding Lua UI (`Ctrl+F11`).
---@param enabled boolean
function dt_ui.set_cursor_mode(enabled) end

---Show a non-intrusive toast notification at the top-center of the screen (alias for `dt.notify`).
---Rate-limited per mod (burst 6, 2/sec refill) with up to 6 active toasts.
---@param message string
---@param kind? DtNotifyKind Notification style (`"info"` default, `"ok"`, `"warn"`, `"error"`)
---@param duration? number Display duration in seconds (default 3.0, clamped 0.5..15.0)
---@return boolean queued
function dt_ui.notify(message, kind, duration) end

---Register a standalone button in the opt-in Mod Toolbar (which stays completely hidden when no mod adds an item).
---Returns a handle ID removable via `dt.ui.remove_toolbar_button(id)` or `dt.events.off(id)`.
---@param id string Unique button identifier within this mod
---@param label string Short button label
---@param callback fun() Invoked when clicked in-game
---@param options? { show_in?: DtUiScope }
---@return integer handle
function dt_ui.toolbar_button(id, label, callback, options) end

---Remove a standalone toolbar button previously registered by this mod via `dt.ui.toolbar_button`.
---@param id_or_handle string|integer Button ID string or numeric handle
---@return boolean removed
function dt_ui.remove_toolbar_button(id_or_handle) end

---Return the latest primary game viewport width and height in pixels (`0, 0` before the first rendered frame).
---@return number width
---@return number height
function dt_ui.screen_size() end

---@class DtUiHeightmapOpts
---@field min_y? number Fixed minimum elevation for shading normalization
---@field max_y? number Fixed maximum elevation for shading normalization
---@field water_y? number Optional elevation below which pixels are tinted as water
---@field contours? boolean Draw elevation contour lines (default `true`)
---@field contour_step? number Elevation spacing in meters between contour lines (default `4.0`)

---@class DtUiImage
local dt_ui_image = {}

---Return the pixel dimensions of this dynamic image (`0, 0` if destroyed).
---@return integer width
---@return integer height
function dt_ui_image:size() end

---Fill the entire image buffer with a single color (defaults to transparent black).
---@param color? DtUiColor
function dt_ui_image:clear(color) end

---Set a single 0-based pixel `(x, y)` (silently clamped/ignored outside bounds).
---@param x integer
---@param y integer
---@param color DtUiColor
function dt_ui_image:set_pixel(x, y, color) end

---Fill a 0-based pixel rectangle `(x, y, w, h)` with `color`.
---@param x integer
---@param y integer
---@param w integer
---@param h integer
---@param color DtUiColor
function dt_ui_image:fill_rect(x, y, w, h, color) end

---Draw a 1-pixel Bresenham line between 0-based pixel coordinates `(x0, y0)` and `(x1, y1)`.
---@param x0 integer
---@param y0 integer
---@param x1 integer
---@param y1 integer
---@param color DtUiColor
function dt_ui_image:draw_line(x0, y0, x1, y1, color) end

---Draw a filled disc or outline circle centered at `(cx, cy)` with pixel radius `r`.
---@param cx integer
---@param cy integer
---@param r integer
---@param color DtUiColor
---@param filled? boolean Default `true`
function dt_ui_image:draw_circle(cx, cy, r, color, filled) end

---Render live hillshaded terrain elevation directly in C++ from `dt.world.height_at` into this image.
---Ideal for dynamic minimaps, terrain radars, and elevation heatmaps.
---@param min_x number
---@param min_z number
---@param max_x number
---@param max_z number
---@param options? DtUiHeightmapOpts
---@return boolean ok
---@return number min_y
---@return number max_y
function dt_ui_image:blit_heightmap(min_x, min_z, max_x, max_z, options) end

---Release this dynamic image buffer immediately (all images are also cleaned up on mod unload).
function dt_ui_image:destroy() end

---Create or resize a retained C++ RGBA32 dynamic image buffer (`1..128 x 1..128`, max 16 per mod) (`v0.8.12+`).
---@param id string Per-mod unique image identifier
---@param width integer 1..128
---@param height integer 1..128
---@return DtUiImage
function dt_ui.create_image(id, width, height) end

---Look up an existing retained dynamic image created by this mod, or `nil` if not found (`v0.8.12+`).
---@param id string
---@return DtUiImage?
function dt_ui.get_image(id) end

---@class DtStorageApi
local dt_storage = {}

---Read a saved value from this mod's sandboxed JSON store (`modloader/mod-data/<mod_id>.json`).
---Returns `default` (or `nil`) if `key` is not stored.
---@param key string
---@param default? any
---@return any
function dt_storage.get(key, default) end

---Store a JSON-serializable value (boolean, number, string, or nested table) under `key` for this mod.
---Passing `nil` deletes the key. Changes auto-save atomically (debounced 0.5s and flushed on shutdown).
---Rejects functions, userdata, NaN/Inf, depth > 8, and total store size > 64 KiB.
---@param key string
---@param value any
---@return boolean ok
function dt_storage.set(key, value) end

---Delete a single key from this mod's sandboxed storage.
---@param key string
---@return boolean removed
function dt_storage.delete(key) end

---Clear all stored keys for this mod.
function dt_storage.clear() end

---Immediately flush pending storage changes to disk (`modloader/mod-data/<mod_id>.json`).
---@return boolean ok
function dt_storage.save() end

---@class DtConfigField
---@field key string Unique setting key (1..64 chars)
---@field label? string Display label in the MODS config panel
---@field type "bool"|"int"|"float"|"string"|"choice"|"color"|"keybind" Field widget type
---@field default any Default value matching `type`
---@field min? number Minimum value for `"int"` / `"float"`
---@field max? number Maximum value for `"int"` / `"float"`
---@field step? number Step increment for `"int"` / `"float"`
---@field unit? string Optional unit suffix (e.g. `"m/s"`, `"%"`)
---@field options? string[] Allowed string choices for `"choice"`
---@field description? string Optional hover tooltip description
---@field section? string Optional visual section header grouping consecutive fields

---@class DtConfigApi
local dt_config = {}

---Register a declarative mod configuration schema (`v0.8.12+`).
---Mods that register a schema automatically get a gear **config** button in the in-game MODS panel
---(accessible from both the Main Menu and the ESC Pause Menu).
---Values persist automatically in `modloader/mod-data/<mod_id>.json`.
---@param schema DtConfigField[] Up to 64 typed configuration fields
---@param on_change? fun(key: string, value: any) Optional live callback invoked whenever a setting changes
---@return table<string, any> values Resolved current values keyed by field `key`
function dt_config.register(schema, on_change) end

---Alias for `dt.config.register`.
---@param schema DtConfigField[]
---@param on_change? fun(key: string, value: any)
---@return table<string, any>
function dt_config.define(schema, on_change) end

---Get the current value of a registered config key, or `nil` if unknown.
---@param key string
---@return any
function dt_config.get(key) end

---Validate, persist, and update a registered config key, firing `on_change`.
---@param key string
---@param value any
---@return boolean ok
function dt_config.set(key, value) end

---Return a shallow copy of all registered config values `{ [key] = value }`.
---@return table<string, any>
function dt_config.all() end

---Reset one key (or all registered keys if `key` is omitted) back to defaults.
---@param key? string
---@return boolean ok
function dt_config.reset(key) end

---Set or replace the live `on_change(key, value)` callback for this mod's config.
---@param callback fun(key: string, value: any)
function dt_config.on_change(callback) end

---@class DtVec3
---@field x number
---@field y number
---@field z number

---@class DtWorldTime
---@field tick integer
---@field seconds number
---@field dt number

---@class DtWeather
---@field temp_c number
---@field rain_mm_h number
---@field snow_m_h number
---@field raining boolean
---@field snowing boolean
---@field cycle boolean Whether the automatic weather cycle is running
---@field precipitation boolean Whether the current weather phase is wet/precipitating
---@field overridden boolean Whether a mod currently overrides live weather

---@class DtWeatherOptions
---@field temp_c? number Air temperature in Celsius (clamped -50..60)
---@field rain_mm_h? number Rain rate in mm/h (clamped 0..200)
---@field snow_m_h? number Snowfall rate in m/h (clamped 0..5)
---@field cycle? boolean Pause/resume automatic weather cycle (defaults to false when setting temp/rain/snow)
---@field precipitation? boolean Precipitation phase flag (auto-derived from rain/snow if omitted)

---@class DtWorldEnv
---@field sun_hour number Sun time of day in hours (0..24)
---@field sun_azimuth_deg number Sun azimuth angle in degrees (0..360)
---@field sun_latitude_deg number Latitude angle in degrees (0..75)
---@field day_minutes number Day cycle duration in minutes (0..120; 0 pauses sun movement)
---@field cloud_coverage number Cloud coverage (0..1)
---@field cloud_height number Cloud layer height in meters (50..2000)
---@field cloud_shadow number Cloud shadow intensity (0..1)
---@field night_stars number Star visibility intensity (0..0.5)
---@field night_cycle_minutes number Night cycle duration in minutes (0..120)
---@field overridden boolean Whether a mod currently overrides Look environment settings

---@class DtWorldEnvOptions
---@field sun_hour? number Sun time of day in hours (clamped 0..24)
---@field sun_azimuth_deg? number Sun azimuth angle in degrees (clamped 0..360)
---@field sun_latitude_deg? number Latitude angle in degrees (clamped 0..75)
---@field day_minutes? number Day length in minutes (clamped 0..120; 0 freezes sun_hour)
---@field cloud_coverage? number Cloud coverage (clamped 0..1)
---@field cloud_height? number Cloud layer height in meters (clamped 50..2000)
---@field cloud_shadow? number Cloud shadow intensity (clamped 0..1)
---@field night_stars? number Star visibility intensity (clamped 0..0.5)
---@field night_cycle_minutes? number Night cycle duration in minutes (clamped 0..120)

---@class DtWorldApi
local dt_world = {}

---@return DtWorldTime?
function dt_world.time() end

---@param x number World x in meters
---@param z number World z in meters
---@return number? height Terrain elevation in meters during a gameplay tick callback
function dt_world.height_at(x, z) end

---@return DtWeather?
function dt_world.weather() end

---Temporarily override live session weather (`temp_c`, `rain_mm_h`, `snow_m_h`, `cycle`, `precipitation`).
---Each call replaces this mod's rule. Pass retained fields to release individual fields.
---Passing `nil` clears the rule. Values are restored on a simulation tick when no mod retains them.
---Invalid, non-finite or empty option tables raise a Lua error. Requires `"weather_control"`.
---@param opts DtWeatherOptions|nil
---@return boolean ok
---@return string? err
function dt_world.set_weather(opts) end

---Clear this mod's live weather override and restore prior engine weather values.
---@return boolean removed
function dt_world.clear_weather() end

---Read live sky, sun, cloud, and night environment values from the active Look state.
---Returns `nil` outside gameplay or when `"env_control"` is unavailable.
---@return DtWorldEnv?
function dt_world.env() end

---Temporarily override live sky, sun, cloud, and night environment settings (e.g. `sun_hour`, `day_minutes`, `cloud_coverage`).
---Passing `nil` restores this mod's environment override. Automatically restored on mod unload.
---Requires capability `"env_control"`.
---@param opts DtWorldEnvOptions|nil
---@return boolean ok
---@return string? err
function dt_world.set_env(opts) end

---Clear this mod's live environment override and restore prior Look values.
---@return boolean removed
function dt_world.clear_env() end

---@class DtCameraSnapshot
---@field pos DtVec3 Camera position in meters
---@field dir DtVec3 Unit forward vector
---@field fov number Field of view in degrees
---@field yaw number Radians
---@field pitch number Radians
---@field roll number Radians
---@field near number Near plane distance
---@field mode "chase"|"cab"|"free"|"unknown"

---@class DtCameraApi
local dt_camera = {}

---@return DtCameraSnapshot?
function dt_camera.get() end

---@class DtMapBounds
---@field min_x number
---@field min_z number
---@field max_x number
---@field max_z number
---@field size_x number
---@field size_z number
---@field cell_size number

---@class DtMapInfo
---@field id string Stable site/map identifier (e.g. "flower_hill")
---@field name string Display name from the site TOML (e.g. "Flower Hill")
---@field resource? string Normalized resource path when loaded from data.pack (e.g. "sites/flower_hill/flower_hill.toml")
---@field loaded boolean True while the map is loaded in active gameplay; false in unloading/unloaded events
---@field bounds? DtMapBounds Active map bounds in world meters when available

---@class DtMapTextureStatus
---@field available boolean True once this texture has been captured during the current map session
---@field captured_frame integer Monotonic HUD frame number when this slot was last updated

---@class DtMapTextures
---@field site_map DtMapTextureStatus ESC site-map topographic texture status
---@field minimap DtMapTextureStatus Live minimap texture status
---@field textured_circle boolean True when ImDrawList textured circle primitives resolved cleanly

---@class DtMapMarkerEntry
---@field id string Marker ID key
---@field label string Display label
---@field x number World X in meters
---@field z number World Z in meters
---@field color integer Packed RGBA color

---@class DtMapMarker
---@field x number World x in meters
---@field z number World z in meters
---@field label? string
---@field color? DtUiColor

---@class DtMapApi
local dt_map = {}

---@return boolean
function dt_map.is_open() end

---@return boolean
function dt_map.minimap_visible() end

---@return DtMapBounds?
function dt_map.bounds() end

---Return metadata for the active loaded map, or `nil` in menus, loading screens, or unsupported builds.
---@return DtMapInfo?
function dt_map.current() end

---Return capture availability of the native `site_map` and `minimap` textures for `ui.map_circle`.
---@return DtMapTextures
function dt_map.textures() end

---Return all active mod markers registered via `dt.map.set_marker`.
---@return DtMapMarkerEntry[]
function dt_map.markers() end

---@param id string 1–64 ASCII letters, digits, or characters in `_.:-`
---@param marker DtMapMarker
---@return boolean registered
function dt_map.set_marker(id, marker) end

---@param id string
---@return boolean removed
function dt_map.remove_marker(id) end

---@return integer removed
function dt_map.clear_markers() end

---@alias DtNativeHudSlot "vehicle_hud"|"mission_note"|"minimap"|"stick_card"|"brief"|"site_map"|"balance"|"truck_card"|"track_card"|"tool_belt"|"debug_dump"
---@alias DtNativeHudWindow DtNativeHudSlot|"station_board"|"pause_card"|"pause_menu"|"controls"|"keys"|"time_sheet"|"sell"|"notice"|"respawn"|"recover"

---@class DtNativeHudPosition
---@field anchor? DtUiAnchor
---@field x? number Horizontal offset from the anchor (alias: `offset_x`)
---@field y? number Vertical offset from the anchor (alias: `offset_y`)
---@field offset_x? number Alias for `x` (matches `dt.ui.panel` options)
---@field offset_y? number Alias for `y` (matches `dt.ui.panel` options)

---@class DtNativeHudApi
local dt_hud = {}

---@return DtNativeHudSlot[]
function dt_hud.list() end

---List tracked native windows drawn in the last rendered frame. Check native_hud_windows first.
---@return DtNativeHudWindow[]
function dt_hud.windows() end

---Hide a supported slot for this mod with false. Pass true to release this mod's hide rule.
---@param name DtNativeHudSlot
---@param visible boolean
---@return boolean applied False when the slot is inactive
function dt_hud.set_visible(name, visible) end

---Return whether an active slot is allowed by the combined mod hide rules.
---The game can still decide whether to draw the slot. Inactive slots return false.
---@param name DtNativeHudSlot
---@return boolean visible
function dt_hud.is_visible(name) end

---@param name DtNativeHudSlot
---@param position? DtNativeHudPosition Pass nil to release this mod's position override
---@return boolean applied
function dt_hud.set_pos(name, position) end

---@param name DtNativeHudSlot
---@param draw fun(ui: DtUiDrawContext)
---@return integer? handle Remove the callback with dt.events.off(handle)
function dt_hud.extend(name, draw) end

---@param name DtNativeHudSlot
---@param draw? fun(ui: DtUiDrawContext) Pass nil to release this mod's replacement
---@return integer|boolean|nil handle_or_cleared
function dt_hud.replace(name, draw) end

---@param name? DtNativeHudSlot Defaults to all slots owned by this mod
function dt_hud.clear(name) end

---@class DtVehiclePhysicsSnapshot
---@field stock_engine_torque number Configured maximum torque in N*m
---@field stock_engine_max_rpm number Configured RPM limit
---@field idle_rpm number Configured idle speed in RPM
---@field engine_torque number Torque supplied to the last wheel-drive step in N*m
---@field engine_max_rpm number RPM limit supplied to the last wheel-drive step
---@field gear_ratio_scale? number Effective multiplier for forward and reverse gear ratios
---@field drive_force? number Longitudinal drive force requested by the solver before traction limits

---@class DtVehicleTractionSnapshot
---@field stock_rimpull number Configured maximum tractive force in newtons
---@field rimpull number Tractive force limit supplied to the last matching step in newtons
---@field stock_engine_power number Configured engine power in watts
---@field engine_power number Engine power supplied to the last matching step in watts
---@field drive_force? number Requested drive force in newtons

---@class DtVehicleSnapshot
---@field id integer Session-stable vehicle ID (never a raw pointer)
---@field slot integer 1-based slot index in Sim.machines
---@field name string Machine name / class from engine memory (e.g. "dozer", "truck")
---@field active boolean True when the local player is currently seated in / driving this vehicle
---@field seats? integer Total seats reported for this machine (`>= 1` = drivable, `0` = non-drivable / walker / stored)
---@field drivable? boolean True when `seats > 0` and the machine is ready to enter
---@field pos DtVec3 World position in meters
---@field dir DtVec3 Unit forward direction vector
---@field yaw number Heading angle in radians (`atan2(dir.x, dir.z)`)
---@field vel DtVec3 Linear velocity vector in m/s
---@field speed number Scalar speed in m/s
---@field speed_kmh number Scalar speed in km/h
---@field rpm? number Live engine revolutions per minute for the active vehicle
---@field rpm_max? number Effective sampled engine RPM limit for the active vehicle, including any live wheel-drive override
---@field top_speed? number Effective max speed in m/s (available on the active driven vehicle, including any live top-speed override)
---@field stock_top_speed? number Configured stock max speed in m/s when live top-speed tuning is supported on the active vehicle
---@field range? integer 1-based active gear/speed range index (available on the active driven vehicle)
---@field range_count? integer Total available speed ranges (available on the active driven vehicle)
---@field physics? DtVehiclePhysicsSnapshot Active local native wheel-drive tuning and telemetry
---@field traction? DtVehicleTractionSnapshot Active local tractive-force tuning and telemetry

---@class DtVehicleSpawnOption
---@field class string Native class identifier
---@field delivery boolean The class is registered and accepted by the delivery API
---@field placement boolean The class is registered and the terrain placement capability is available

---@class DtVehicleApi
local dt_vehicle = {}

---Return snapshots of all live vehicles/machines in the active world (`{}` outside gameplay or on unsupported builds).
---@return DtVehicleSnapshot[]
function dt_vehicle.list() end

---Return the vehicle the player is currently driving, or `nil` on foot / in menus / on unsupported builds.
---@return DtVehicleSnapshot?
function dt_vehicle.active() end

---Look up a live vehicle snapshot by its session-stable `id`, or `nil` if not found / despawned.
---@param id integer
---@return DtVehicleSnapshot?
function dt_vehicle.get(id) end

---Return the number of live vehicles in the active world (`0` outside gameplay).
---@return integer
function dt_vehicle.count() end

---Request a local drive range or supported engine/transmission override for the active vehicle.
---Pass nil to restore the game's setting. Changes apply on the next matching native step.
---@param id integer
---@param property "range"|"engine_torque"|"engine_max_rpm"|"gear_ratio_scale"|"rimpull"|"engine_power"|"top_speed"
---@param value? number Range is a 1-based integer.
---@return boolean accepted
---@return string? reason
function dt_vehicle.set(id, property, value) end

---Relocate a live vehicle (and any seated local player / attached machines) on a valid gameplay tick.
---Requires capability `"vehicle_teleport"`. Validates native footprint clearance and map bounds.
---@param id integer Live vehicle snapshot ID
---@param destination { x: number, z: number, yaw?: number }|number World destination table or X coordinate in metres
---@param z? number World Z coordinate when passing numeric coordinates
---@param yaw? number Optional heading in radians
---@return boolean applied
---@return string? reason
---@return ("map_edge"|"water"|"slope"|"solid")? detail Native clearance detail when recognized.
function dt_vehicle.teleport(id, destination, z, yaw) end

---Enter the specified live drivable vehicle seat (default seat index `0`, driver seat) during local gameplay.
---Requires capability `"vehicle_seat"`. Safe to invoke from hotkey, UI, or tick callbacks.
---@param id integer Live vehicle snapshot ID
---@param seat? integer 0-based seat index (default `0`, clamped to `0..15`)
---@param instant? boolean Snap camera instantly without glide transition (default `true`)
---@return boolean entered
---@return string? reason
function dt_vehicle.enter(id, seat, instant) end

---Exit the currently seated vehicle back on foot during local gameplay.
---Requires capability `"vehicle_seat"`. Safe to invoke from hotkey, UI, or tick callbacks.
---@return boolean exited
---@return string? reason
function dt_vehicle.exit() end

---Return allowlisted entries from the game's current ship catalogue.
---Returns an empty list until the catalogue is ready or outside local gameplay.
---@return DtVehicleSpawnOption[]
function dt_vehicle.spawn_options() end

---Queue a vehicle delivery or terrain placement in the current local game.
---Newly placed machines receive a native local player owner for normal game saves.
---@param class_name string Native machine or supported prop class
---@param placement? "in_front"|{ x: number, z: number } Requires the vehicle_placement capability. Omit for delivery.
---@return integer? request
---@return string? reason
function dt_vehicle.spawn(class_name, placement) end

---Queue the return of a live vehicle spawned by this mod during the current map session.
---@param id integer Scoped vehicle snapshot ID
---@return integer? request
---@return string? reason
function dt_vehicle.remove(id) end

---Read a request owned by this mod. The first read of a completed result consumes it.
---Older completed results may be evicted if the queue fills. Map unload clears pending and completed requests.
---@param request integer
---@return "pending"|"done"|"failed"|nil status
---@return integer|string|nil id_or_reason
function dt_vehicle.result(request) end

---@class DtEntitySnapshot : DtVehicleSnapshot
---@field kind "player"|"station"|"machine" Category within the game's shared machine roster

---@class DtEntityApi
local dt_entity = {}

---@return DtEntitySnapshot[]
function dt_entity.list() end

---@param id integer
---@return DtEntitySnapshot?
function dt_entity.get(id) end

---@return integer
function dt_entity.count() end

---@alias DtGameFeatureId "weather_cycle"|"weather_precipitation"|"open_edge_water"|"drive_right"|"hide_native_hud"

---@class DtGameFeature
---@field id DtGameFeatureId Allowlisted reversible feature identifier
---@field label string Human-readable description
---@field enabled boolean Effective current state
---@field default_enabled boolean Original state observed before mod overrides
---@field overridden boolean True while at least one mod overrides this feature
---@field reversible boolean Always true (restored on clear or mod unload)
---@field scope "session" Active scope

---@class DtGameApi
local dt_game = {}

---@class DtGameSession
---@field mode "local"|"multiplayer"|"replay"|"editor"
---@field local_mutations boolean Whether this is a local gameplay context. Each write API has its own checks.
---@field role? "host"|"client" Read-only multiplayer role when recognized. Does not grant write access.

---Read the latest gameplay session classification on a verified build.
---@return DtGameSession?
function dt_game.session() end

---Return the allowlisted reversible session features and their current states.
---@return DtGameFeature[]
function dt_game.features() end

---Return a single allowlisted feature state by `id`, or `nil` if unknown/unavailable.
---@param id DtGameFeatureId
---@return DtGameFeature?
function dt_game.feature(id) end

---Set or clear this mod's reversible session override for an allowlisted game feature.
---Pass `nil` for `enabled` to release this mod's override and restore the original state.
---Only `scope = "session"` (default) is supported; non-allowlisted IDs raise an error.
---@param id DtGameFeatureId
---@param enabled boolean|nil
---@param scope? "session"
---@return boolean applied
function dt_game.set_feature_enabled(id, enabled, scope) end

---Clear this mod's override for `id`, or all of this mod's feature overrides if omitted.
---@param id? DtGameFeatureId
---@return boolean removed
function dt_game.clear_feature(id) end

---@class DtPlayerSnapshot : DtVehicleSnapshot
---@field mode "on_foot"|"seated" The transform belongs to the walker or occupied machine respectively

---@class DtPlayerFlyState
---@field active boolean True while free flight / noclip is active
---@field noclip boolean True when terrain floor clamp and solid collisions are disabled
---@field speed number Flight speed in m/s (2..120)
---@field pos DtVec3 Current world position in metres

---@class DtPlayerApi
local dt_player = {}

---Read the local player's current gameplay transform and movement mode.
---@return DtPlayerSnapshot|nil
function dt_player.current() end

---Relocate the local player (on foot, or together with the currently occupied vehicle when `with_vehicle` is not false) on a valid gameplay tick.
---The engine preserves heading unless `yaw` is supplied and validates clearance and ground. At most one native relocation attempt per tick across callers.
---@param destination { x: number, z: number, yaw?: number, with_vehicle?: boolean }|number World coordinates in metres
---@param z? number World Z coordinate when passing numeric coordinates
---@param opts? { yaw?: number, with_vehicle?: boolean }|number Optional yaw or options table
---@return boolean applied
---@return string? reason
---@return ("map_edge"|"water"|"slope"|"solid")? detail Native clearance detail when recognized.
function dt_player.teleport(destination, z, opts) end

---Read the current local player Fly / No Clip state on a verified build (`player_fly` capability).
---@return DtPlayerFlyState|nil
function dt_player.fly() end

---Toggle local player Fly / No Clip mode on foot (`player_fly` capability).
---While active, W/A/S/D moves along camera look, Space ascends, Ctrl/C descends, and Shift boosts speed 2.5x.
---Automatically disables and restores native physics on vehicle entry, map unload, or mod unload.
---@param enabled boolean
---@param opts? { noclip?: boolean, speed?: number } Optional mode flags (`noclip` default true, `speed` 2..120 m/s)
---@return boolean applied
---@return string? reason
function dt_player.set_fly(enabled, opts) end

---@class DtEconomyStats
---@field balance number Current credit balance
---@field starting_balance number Site starting credit balance
---@field total_sales number Cumulative revenue earned from sales
---@field recovery_paid number Cumulative recovery fees paid
---@field net_change number Net balance change since starting balance

---@class DtEconomyApi
local dt_economy = {}

---Read the local game's last sampled native credit balance.
---@return number|nil balance
function dt_economy.balance() end

---Read read-only native economy counters for the current local site (`economy_api`).
---@return DtEconomyStats|nil stats
function dt_economy.stats() end

---Add positive credits during a gameplay tick. Normal game saves can retain this change.
---@param amount number
---@return number|nil balance
---@return string? reason
function dt_economy.add(amount) end

---Spend positive credits during a gameplay tick. Rejects amounts above the current balance.
---@param amount number
---@return number|nil balance
---@return string? reason
function dt_economy.spend(amount) end

---Set the native credit balance during a gameplay tick. Accepts 0 through 1,000,000,000.
---@param amount number
---@return number|nil balance
---@return string? reason
function dt_economy.set_balance(amount) end

---@class DtPaintApi
local dt_paint = {}

---Register a native paint-shop swatch during script initialization. Requires `paint_shop_api`.
---@param id string Mod-local ID of 1–32 letters, digits, dots, underscores or hyphens
---@param r number Red in [0, 1]
---@param g number Green in [0, 1]
---@param b number Blue in [0, 1]
---@return boolean ok
---@return string? reason
function dt_paint.add(id, r, g, b) end

---@class DtPaintModel
---@field model string Stock model key
---@field parts string[] Paintable parts for this model

---List stock model and part keys. Added in 0.8.11-dev8. Returns an empty list without `vehicle_model_paint`.
---Use `type(dt.paint.model_parts) == "function"` for compatibility with earlier versions.
---@return DtPaintModel[]
function dt_paint.model_parts() end

---Set a part color in the local player's active model palette on a gameplay tick.
---Requires `vehicle_model_paint`. Applies to all matching instances using that palette.
---Returns false and a reason on refusal. Invalid argument types raise a Lua error.
---@param model string Stock model key from model_parts()
---@param part string Paint area from the selected model
---@param r number Red in [0, 1]
---@param g number Green in [0, 1]
---@param b number Blue in [0, 1]
---@param save_in_profile? boolean Added in dev8, default false. Requires vehicle_model_paint_profile when true. Shared across the player's worlds. A site's own color takes precedence. Saving and reload need in-game verification.
---@return boolean applied
---@return string? reason
function dt_paint.set_model_part(model, part, r, g, b, save_in_profile) end

---@class DtApi
---@field api_version string ModLoader script API version (e.g. "0.8.11-dev2")
---@field overlay_mode "DYNAMIC"|"ARCHIVE" Active overlay mode
---@field mod DtModInfo Metadata for the currently executing mod
---@field toml DtTomlApi Comment-preserving TOML patching helpers
---@field storage DtStorageApi Sandboxed per-mod persistent JSON storage
---@field config DtConfigApi Declarative Mod Config schema API + native MODS gear UI (`mod_config`)
---@field events DtEventsApi Frame, simulation tick, lifecycle/custom event bus, and timer hooks
---@field time DtTimeApi Session and simulation elapsed clocks
---@field input DtInputApi Safe gameplay action/axis queries and standalone hotkeys
---@field ui DtUiApi Native in-game Dear ImGui panel, HUD, toast, and toolbar API
---@field world DtWorldApi Simulation time, terrain, live weather, and sky/sun/cloud environment
---@field camera DtCameraApi Camera pose and optics
---@field map DtMapApi Map and minimap state, active map identity, and markers
---@field hud DtNativeHudApi Native game HUD overrides
---@field vehicle DtVehicleApi Live vehicle/machine snapshots and active seat telemetry
---@field entity DtEntityApi Read-only snapshots of the game's shared machine roster
---@field player DtPlayerApi Local player movement mode and transform
---@field economy DtEconomyApi Native credit balance for local gameplay
---@field paint DtPaintApi Native model palette and paint-shop swatches
---@field game DtGameApi Allowlisted reversible session feature toggles
dt = {}

---Check whether an optional SDK capability is active on this build.
---@param capability "logging"|"resource_patch"|"toml_patch"|"toml_doc"|"storage"|"mod_config"|"in_game_ui"|"hud_api"|"ui_widgets"|"site_minimap"|"frame_events"|"tick_events"|"input_api"|"world_api"|"camera_api"|"map_api"|"native_hud_api"|"native_hud_windows"|"vehicle_api"|"vehicle_tuning"|"vehicle_physics"|"vehicle_traction"|"vehicle_top_speed"|"vehicle_teleport"|"vehicle_seat"|"vehicle_lifecycle"|"vehicle_placement"|"vehicle_spawn_catalog"|"vehicle_model_paint"|"vehicle_model_paint_profile"|"entity_api"|"game_features"|"game_session"|"weather_control"|"env_control"|"player_api"|"player_teleport"|"player_fly"|"economy_api"|"paint_shop_api"|string
---@return boolean
function dt.has(capability) end

---Show a non-intrusive toast notification at the top-center of the screen.
---Requires capability `"hud_api"` (same hook as `"in_game_ui"`).
---@param message string
---@param kind? DtNotifyKind Notification style (`"info"` default, `"ok"`, `"warn"`, `"error"`)
---@param duration? number Display duration in seconds (default 3.0, clamped 0.5..15.0)
---@return boolean queued
function dt.notify(message, kind, duration) end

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
---Return a string to replace the resource contents, mutate `ctx.toml` in-place, or return nil to leave it unchanged.
---@param pattern string
---@param callback fun(ctx: DtResourceContext): string|nil
function dt.on_resource(pattern, callback) end

---Register a zero-copy native TOML patch callback invoked when the game opens a matching resource in Dynamic Overlay mode.
---Ideal for large TOML files (>4 MiB such as `sites/flower_hill/flower_hill.toml`) because edits happen outside the 8 MiB Lua VM heap.
---Requires capability `"toml_doc"`.
---@param pattern string
---@param callback fun(doc: DtTomlDoc, path: string)
function dt.on_toml(pattern, callback) end
