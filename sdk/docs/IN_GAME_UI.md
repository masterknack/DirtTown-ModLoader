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

Players can show/hide all Lua UI panels at any time by pressing **`Ctrl+F11`** or clicking **`lua ui: on / off`** in **MODS → Diagnostics**.

### In-Game Cursor Mode (`Ctrl+F12`)

During live gameplay, Dirt Town locks the mouse to relative camera look (`SDL_SetWindowRelativeMouseMode`). Starting in **`v0.8.6`**, press **`Ctrl+F12`** at any time during gameplay to unlock the Windows mouse cursor and interact directly with Lua UI panels **without pausing or opening the `Esc` menu** — simulation and keyboard/gamepad driving keep running while mouse camera-look is paused.

- Press **`Ctrl+F12`** again (or **`Esc`**, or hide Lua UI with **`Ctrl+F11`**) to return mouse control to the game.
- Lua scripts can also read or toggle cursor mode via `dt.ui.is_cursor_mode()` and `dt.ui.set_cursor_mode(true|false)`.
- While cursor mode is active, hovering or clicking interactive panels still respects normal ImGui input-capture muting for `dt.input.*`.

## 2. Registering Panels & HUD Overlays (`dt.ui.panel`)

```lua
dt.ui.panel(id, title, draw_fn, {
    x = 24,               -- Initial X position in pixels
    y = 24,               -- Initial Y position in pixels
    width = 300,          -- Content width in pixels (180..900)
    open = true,          -- Starts visible (can be toggled with dt.ui.set_open or hotkey)
    hud = false,          -- true = fixed HUD overlay without close button; false = draggable panel
    show_in = "gameplay", -- "gameplay" (default), "menu", "loading", or "all"
    hotkey = "F9",        -- Optional per-panel toggle shortcut (e.g. "F9", "Alt+T", "Ctrl+Shift+M")
    auto_cursor = true,   -- Optional (non-HUD): unlock mouse cursor on open in gameplay, lock back on close (hotkey or X)
})
```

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

## 3. Widget Reference (Inside `draw_fn(ui)`)

The `ui` table passed to `draw_fn(ui)` is strictly scoped to that draw pass (calling `ui.*` outside `draw_fn` throws an error). Every widget uses Dirt Town's own native ImGui style:

| Function | Return | Description |
| :--- | :--- | :--- |
| `ui.header(text)` | — | Bold section header |
| `ui.text(msg [, color])` | — | Wrapped text; `color` can be `"default"`, `"muted"`, `"ok"`, `"warn"`, `"error"`, or `{ r, g, b [, a] }` (`0..1`) |
| `ui.button(label [, active])` | `boolean` | Native button; returns `true` on the frame clicked |
| `ui.checkbox(label, value)` | `new_val, changed` | Native toggle (`[x]` / `[ ]`) |
| `ui.slider(label, val, min, max [, step])` | `new_val, changed` | Progress bar + `-` / `+` stepper buttons |
| `ui.progress(fraction [, label])` | — | Native filled bar (`0.0..1.0`) with optional label |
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

## 5. Safety & Performance Guardrails

- **Per-frame instruction limit:** each `on_frame` or `dt.ui.panel` callback is capped at **250,000 Lua VM instructions** per frame so a runaway loop cannot freeze rendering.
- **Automatic circuit breaker:** if a frame callback or UI panel throws **3 consecutive runtime errors**, ModLoader automatically disables that callback/panel and logs the error once instead of spamming every frame.
- **Keep `draw_fn` lightweight:** avoid allocating large strings or tables every frame; compute heavy values lazily or at a lower cadence.

See [`../examples/lua_ui_panel/`](../examples/lua_ui_panel/) for a complete runnable mod combining a live FPS HUD with an interactive settings panel.
