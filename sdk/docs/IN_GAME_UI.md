# In-Game UI & Frame Events Guide (`v0.8.5+`)

Starting with **v0.8.5**, `dt_hook.dll` hooks Dirt Town's `ImGui::Render()` pass (located via unique AOB signature scanning) so Lua 5.4 mods can run per-frame logic and draw native-styled panels and HUD widgets **both in the main menu and during gameplay**.

## 1. Checking Capabilities Safely

Always gate UI and frame hooks with `dt.has(...)` so your mod degrades cleanly on future or unsupported builds:

```lua
if dt.has("frame_events") then
    dt.events.on_frame(function(frame)
        -- frame.dt, frame.frame, frame.width, frame.height, frame.in_menu
    end)
end

if dt.has("in_game_ui") then
    dt.ui.panel("my_panel", "My Mod", function(ui)
        ui.text("Hello from Lua 5.4!", "ok")
    end)
end
```

Players can show/hide all Lua UI panels at any time by pressing **`Ctrl+F11`** or clicking **`lua ui: on / off`** in **MODS → Diagnostics** (enable **`[x] Expert`** in the **MODS** header to view the Diagnostics tab).

### In-Game Cursor Mode (`Ctrl+F12`)

During live gameplay, Dirt Town locks the mouse to relative camera look (`SDL_SetWindowRelativeMouseMode`). Starting in **`v0.8.6`**, press **`Ctrl+F12`** at any time during gameplay to unlock the Windows mouse cursor and interact directly with Lua UI panels **without pausing or opening the `Esc` menu** — simulation and keyboard/gamepad driving keep running while mouse camera-look is paused.

- Press **`Ctrl+F12`** again (or **`Esc`**, or hide Lua UI with **`Ctrl+F11`**) to return mouse control to the game.
- Lua scripts can also read or toggle cursor mode via `dt.ui.is_cursor_mode()` and `dt.ui.set_cursor_mode(true|false)`.
- While cursor mode is active, hovering or clicking interactive panels still respects normal ImGui input-capture muting for `dt.input.*`.

## 2. Registering Panels & HUD Overlays (`dt.ui.panel`)

```lua
dt.ui.panel(id, title, draw_fn, {
    x = 24,                 -- Initial X position in pixels (ignored if `anchor` is set)
    y = 24,                 -- Initial Y position in pixels (ignored if `anchor` is set)
    anchor = "top_right",   -- Optional resolution-adaptive anchor: "top_left"|"top_center"|"top_right"|"bottom_left"|"bottom_center"|"bottom_right"
    offset_x = -16,         -- Optional X offset from anchor (defaults to 16px inward for left/right anchors, 0 for center)
    offset_y = 16,          -- Optional Y offset from anchor (defaults to 16px inward for top/bottom anchors)
    width = 300,            -- Content width in pixels (180..900; 80..900 for frameless HUDs)
    open = true,            -- Starts visible (can be toggled with dt.ui.set_open or hotkey)
    hud = false,            -- true = fixed HUD overlay without close button; false = draggable panel
    frameless = false,      -- Optional (`hud = true`): omit warm-paper background & title header bar (`v0.8.13+`)
    show_in = "gameplay",   -- "gameplay" (default), "menu", "loading", or "all"
    hotkey = "F9",          -- Optional per-panel toggle shortcut (e.g. "F9", "Alt+T", "Ctrl+Shift+M")
    auto_cursor = true,     -- Optional (non-HUD): unlock mouse cursor on open in gameplay, lock back on close (hotkey or X)
    toolbar = "MY MOD",     -- Optional opt-in Mod Toolbar button: `true`, `"LABEL"`, or `{ label = "LABEL" }`
})
```

### Simple HUD Anchoring & Toast Notifications (`v0.8.7+`)

- **`anchor` + `offset_x` / `offset_y`**: pin a HUD overlay or panel to any screen edge or corner (`"top_left"`, `"top_center"`, `"top_right"`, `"bottom_left"`, `"bottom_center"`, `"bottom_right"`, or short aliases `"tl"`, `"tc"`, `"tr"`, `"bl"`, `"bc"`, `"br"`). Anchored HUDs automatically adapt to viewport resizes (1080p, 1440p, 4K, ultrawide) with sensible 16 px inward default margins — no manual `frame.width` math needed:
  ```lua
  dt.ui.panel("mini_hud", "SPEED", function(ui)
      ui.text("Ready", "ok")
  end, { hud = true, anchor = "bottom_right", width = 200 })
  ```
- **`dt.notify(message [, kind [, duration]])`** (also available as `dt.ui.notify(...)`, gated by `dt.has("hud_api")`): shows a clean, auto-expiring warm-paper toast card at `top_center` with a colored status stripe (`"info"` default, `"ok"`, `"warn"`, `"error"`) and duration in seconds (default `3.0`, clamped `0.5..15.0`). Rate-limited per mod (burst 6, refill 2/sec) with up to 6 simultaneous toasts so mods cannot spam the screen.

### Opt-In Mod Toolbar (`v0.8.7+`)

- By default, **no toolbar is drawn at all** — the screen stays 100% vanilla if no mod opts in.
- Any panel can add a toggle button to the compact bottom-center Mod Toolbar by setting `toolbar = true`, `toolbar = "FPS"`, or `toolbar = { label = "FPS" }`. Clicking the button toggles the panel (respecting `auto_cursor` just like its hotkey).
- Headless mods without panels can also add standalone action buttons:
  ```lua
  local btn_id = dt.ui.toolbar_button("quick_ping", "PING", function()
      dt.notify("Ping triggered!", "ok", 2.0)
  end, { show_in = "gameplay" })
  -- Later: dt.ui.remove_toolbar_button("quick_ping") or dt.events.off(btn_id)
  ```
- Toolbar items respect `show_in` (`"gameplay"` by default) and automatically hide when global Lua UI is hidden (`Ctrl+F11`).

### Panel Visibility Context (`show_in`), Hotkeys & `auto_cursor` (`v0.8.6+`)

- **`show_in`**: controls where the panel is allowed to draw and accept its `hotkey`:
  - `"gameplay"` *(default)* — stays cleanly hidden in the Main Menu **and on loading screens**, and renders once live gameplay starts.
  - `"menu"` — renders only in the Main Menu (useful for mod configuration screens).
  - `"loading"` — renders only during loading screens.
  - `"all"` — renders across loading screens, Main Menu, and gameplay.

- **`hotkey`**: lets each mod bind its own toggle key (`F1`–`F12`, `A`–`Z`, `0`–`9`, `Numpad0`–`Numpad9`, `Tab`, `Insert`, `Delete`, `Home`, `End`, `PageUp`, `PageDown`, `` ` ``, `-`, `=`, `[`, `]`, optionally prefixed with `Ctrl+`, `Alt+`, `Shift+`).
  - Pressing a panel's hotkey toggles `panel.open` — including reopening a panel that the player previously closed with **`X`** during gameplay (and automatically restoring global UI visibility if hidden with `Ctrl+F11`).
  - If a mod omits `hotkey`, closing the panel with `X` leaves it closed until opened from **MODS → Diagnostics** or via `dt.ui.set_open(...)`.
  - Built-in shortcuts **`Ctrl+F11`** (global visibility) and **`Ctrl+F12`** (manual cursor mode) are reserved by ModLoader.
- **`auto_cursor = true`** (ignored for `hud = true`):
  - Opening the panel during live gameplay (via its `hotkey` or `dt.ui.set_open(id, true)`) automatically unlocks the Windows mouse cursor so the player can interact immediately.
  - Closing the panel (via its `hotkey`, clicking **`X`**, or `dt.ui.set_open(id, false)`) automatically locks the cursor back to the game once no other `auto_cursor` panel remains open.

Helper methods:
- `dt.ui.set_open(id, true|false)` — programmatically show or hide one of your mod's panels.
- `dt.ui.is_open(id)` — check if your panel is currently open.
- `dt.ui.is_visible()` / `dt.ui.set_visible(bool)` — read/set global Lua UI visibility (`Ctrl+F11`).
- `dt.ui.is_cursor_mode()` / `dt.ui.set_cursor_mode(bool)` — read/set in-game UI cursor mode (`Ctrl+F12`, `v0.8.6+`).
- `dt.ui.screen_size()` — return the primary game viewport `(width, height)` in pixels (`v0.8.12+`).

## 3. Widget Reference (Inside `draw_fn(ui)`)

The `ui` table passed to `draw_fn(ui)` is strictly scoped to that draw pass (calling `ui.*` outside `draw_fn` throws an error). Check `dt.has("ui_widgets")` before relying on the expanded v0.8.12 widget suite on older ModLoader builds. Every widget uses Dirt Town's own native ImGui style:

| Function | Return | Description |
| :--- | :--- | :--- |
| `ui.header(text)` | — | Bold section header |
| `ui.text(msg [, color])` | — | Wrapped text; `color` can be `"default"`, `"muted"`, `"info"`, `"ok"`, `"warn"`, `"error"`, or `{ r, g, b [, a] }` (`0..1`) |
| `ui.button(label [, active])` | `boolean` | Native button; returns `true` on the frame clicked |
| `ui.small_button(label [, active])` | `boolean` | Compact lower-scale native button for inline actions and dense rows (`v0.8.12+`) |
| `ui.checkbox(label, value)` | `new_val, changed` | Native toggle (`[x]` / `[ ]`) |
| `ui.toggle(label, value)` | `new_val, changed` | Compact `ON` / `OFF` pill toggle (`v0.8.12+`) |
| `ui.slider(label, val, min, max [, step, unit])` | `new_val, changed` | Clickable & draggable native slider track + `-` / `+` fine-step buttons with optional unit (`v0.8.12+`) |
| `ui.slider_int(label, val, min, max [, step, unit])` | `new_int, changed` | Integer-snapped draggable slider (`v0.8.12+`) |
| `ui.stepper(label, val, min, max [, step, unit])` | `new_val, changed` | Compact key-value row with `-` and `+` buttons (`v0.8.12+`) |
| `ui.tabs(items, active_index [, per_row])` | `index, changed` | Horizontal tab bar with active highlight and bottom separator (`v0.8.12+`) |
| `ui.begin_tab_view(id, tabs, active_index)` / `ui.end_tab_view()` | `index, changed` / — | Connected framed TabView container supporting optional per-tab badge pills (`{ label, badge? }`, auto-unwound on error) (`v0.8.12+`) |
| `ui.combo(label, items, selected_index [, max_height])` | `index, changed` | Compact `<` / expandable auto-scrolling dropdown (`>5` items) / `>` option selector (`v0.8.12+`) |
| `ui.combobox(label?, items, selected [, opts])` | `index, changed` | Single-field `[ Selected ▼ ]` dropdown with auto-scroll (`max_height`), optional right labels, and optional live filter (`opts.searchable = true`) (`v0.8.12+`) |
| `ui.selectable(label [, selected, right_text, right_color])` | `boolean` | Full-width clickable list row with paper-ink hover/active styling and optional right text (`v0.8.12+`) |
| `ui.listbox(label?, items, selected [, height])` | `index, changed` | Scrollable single-select ListBox (`0..256` strings or `{ label, right?, color? }`) (`v0.8.12+`) |
| `ui.multi_select(label?, items, selected_map [, height])` | `changed_key, changed` | Scrollable multi-selection ListBox toggling booleans in `selected_map` (`v0.8.12+`) |
| `ui.segmented(label?, items, selected)` | `index, changed` | Single-row horizontal segmented pill selector (`1..8` options) (`v0.8.12+`) |
| `ui.drag_number(label, val [, speed, min, max, unit])` | `new_val, changed` | Compact single-line mouse-draggable numeric field (`Shift` 0.25×, `Ctrl` 4×, `<`/`>` step) (`v0.8.12+`) |
| `ui.input_text(label, value [, max_len])` | `text, changed, submitted` | Click-to-focus keyboard text box (`Enter` submits, `Esc` cancels, `Backspace` deletes) (`v0.8.12+`) |
| `ui.text_box(label?, value [, opts])` (`ui.textbox`) | `text, changed, submitted` | Single-line or word-wrapped multiline text box (`opts = { max_len, height, multiline, read_only, placeholder }`; `Ctrl+Enter` submits multiline) (`v0.8.12+`) |
| `ui.keybind(label, combo)` | `combo, changed` | Click-to-capture hotkey picker (`Ctrl`/`Alt`/`Shift` + key; `Esc`/`Backspace` clears) (`v0.8.12+`) |
| `ui.table(headers, rows [, opts])` | `clicked_row?` | Native multi-column table (`1..8` cols, `0..256` rows, zebra shading, optional scrollable `height`, `widths`, `selected`) (`v0.8.12+`) |
| `ui.begin_card(title [, subtitle, kind])` / `ui.end_card()` | — | Styled visual grouping card with colored accent bar (auto-unwound on error) (`v0.8.12+`) |
| `ui.begin_columns(count)` / `ui.next_column()` / `ui.end_columns()` | — | Multi-column layout (`1..4` equal-width columns, auto-unwound on error) (`v0.8.12+`) |
| `ui.plot_lines(label?, values [, opts])` | — | Dynamic real-time line chart (`opts = { min, max, height, color, overlay }`) with hover crosshair (`v0.8.12+`) |
| `ui.plot_bars(label?, values [, opts])` | — | Dynamic vertical bar chart / histogram with hover readout (`v0.8.12+`) |
| `ui.canvas(id, w, h, commands)` | `clicked, rx, ry, hovered` | Interactive 2D vector canvas (`rect`, `border`, `line`, `dot`, `circle`, `ring`, `arc`, `tri`, `clear`, aligned `text`, up to 512 commands) (`v0.8.12+` / v2 `v0.8.13+`) |
| `ui.pixel_image(label?, w, h, pixels [, scale])` | — | Procedural dynamic pixel grid / heatmap / heightmap preview (`1..64 × 1..64`, RLE-batched) (`v0.8.12+`) |
| `ui.image(img [, opts])` | `clicked, rx, ry, hovered` | Retained dynamic RGBA32 surface (`1..128 × 1..128`) created via `dt.ui.create_image` with `:blit_heightmap` and vector `overlays` (`v0.8.12+`) |
| `ui.map_circle(id [, opts])` | `clicked, info` | Circular topographic minimap (`site_minimap`) with exact map-bounds polygon clipping, rotated `site_map` / `minimap` textures, compass bezel (`N`/`E`/`S`/`W`), top clock pill, player chevron, vehicles, and markers (`v0.8.13+`) |
| `ui.presets(label?, items, current?)` | `selected, changed` | Row of quick preset buttons (strings or `{ label, value }` tables) (`v0.8.12+`) |
| `ui.row(label, value [, color])` | — | Two-column key-value readout row (`v0.8.12+`) |
| `ui.badge(text [, kind])` | — | Compact rounded pill badge (`"live"`, `"restart"`, `"ok"`, `"info"`, `"warn"`, `"error"`, `"muted"`, or `{r,g,b}`) (`v0.8.12+`) |
| `ui.banner(message [, kind])` | — | Tinted inline status callout box with colored left accent bar (`v0.8.12+`) |
| `ui.section(title [, default_open])` | `boolean` | Collapsible accordion section with persistent per-panel open state (`v0.8.12+`) |
| `ui.begin_scroll(id, height)` / `ui.end_scroll()` | `boolean` / — | Native scrollable child region (`20..2000` px, auto-closed on error) (`v0.8.12+`) |
| `ui.color_swatch(label, r, g, b [, size])` | — | Bordered rounded RGB color preview box (`r,g,b` in `0..1`, or `{r,g,b}` table) (`v0.8.12+`) |
| `ui.color_picker(label, r, g, b)` | `r, g, b, changed` | Live color swatch, 6 quick presets, and draggable R/G/B tracks (`v0.8.12+`) |
| `ui.progress(fraction [, label, color])` | — | Native filled bar (`0.0..1.0`) with optional label and fill color |
| `ui.is_hovered()` | `boolean` | Returns `true` when the cursor hovers over the previous widget (`v0.8.12+`) |
| `ui.tooltip(text)` | `boolean` | Draws a floating tooltip bubble if the previous widget is hovered (`v0.8.12+`) |
| `ui.separator()` | — | Horizontal divider line |
| `ui.same_line([spacing])` | — | Place the next widget on the same row |
| `ui.spacer([height])` | — | Vertical empty spacing (default `6` px) |

## 4. Per-Frame Callbacks (`dt.events.on_frame`)

```lua
local elapsed = 0
local fps_smooth = 60

dt.events.on_frame(function(frame)
    elapsed = elapsed + frame.dt
    if frame.dt > 0.0001 then
        fps_smooth = fps_smooth * 0.92 + (1.0 / frame.dt) * 0.08
    end
end)
```

Fields on `frame`:
- `frame.dt` (`number`) — seconds since the previous frame.
- `frame.frame` (`integer`) — monotonic frame counter.
- `frame.width`, `frame.height` (`number`) — current viewport resolution in pixels.
- `frame.in_menu` (`boolean`) — `true` while the main menu is active.
- `frame.focused` (`boolean`) — `true` while Dirt Town's window is in the foreground.
- `frame.state` (`string`) — current lifecycle state (`"loading"`, `"menu"`, `"gameplay"`, or `"pause"`).

## 5. Safety & Performance Guardrails

- **Per-frame instruction limit:** each `on_frame` or `dt.ui.panel` callback is capped at **250,000 Lua VM instructions** per frame so a runaway loop cannot freeze rendering.
- **Automatic circuit breaker:** if a frame callback or UI panel throws **3 consecutive runtime errors**, ModLoader automatically disables that callback/panel and logs the error once instead of spamming every frame.
- **Keep `draw_fn` lightweight:** avoid allocating large strings or tables every frame; compute heavy values lazily or at a lower cadence.

See [`../examples/lua_ui_panel/`](../examples/lua_ui_panel/) for a complete runnable mod combining a live FPS HUD with an interactive settings panel, and [`../examples/lua_circle_minimap/`](../examples/lua_circle_minimap/) for a `frameless = true` circular HUD minimap.

## 6. Declarative Mod Config UI (`dt.config`, Gear Button in MODS)

Any Lua mod can register a typed configuration schema via `dt.config.register(schema [, on_change])` (capability `mod_config`). Compatible mods automatically display a native gear **config** button on their card inside the **MODS** panel (both in the Main Menu and in the in-game **ESC** pause menu):

```lua
if dt.has("mod_config") then
    local cfg = dt.config.register({
        { key = "enabled", label = "Enable helper", type = "bool", default = true, section = "General" },
        { key = "speed",   label = "Move speed",    type = "float", default = 18, min = 2, max = 120, step = 2, unit = "m/s" },
        { key = "mode",    label = "Mode",          type = "choice", options = {"Safe", "Fast"}, default = "Safe" },
    }, function(key, val)
        dt.log("Config changed live: " .. key .. " = " .. tostring(val))
    end)
end
```

Supported types: `"bool"`, `"int"`, `"float"`, `"string"`, `"choice"`, `"color"`, and `"keybind"`. Values persist automatically in `modloader/mod-data/<mod_id>.json` and apply live without restarting Dirt Town.
