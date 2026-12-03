# Example Lua Tick & Input HUD

Demonstrates the **`v0.8.6`** simulation tick and input APIs:

- `dt.has("tick_events")` and `dt.events.on_tick(step_dt, tick)`
- `dt.has("input_api")`, `dt.input.is_down(action)`, `dt.input.just_pressed(action)`, `dt.input.axis(action)`, and `dt.input.is_captured()`
- Live native Dear ImGui HUD display (`dt.ui.panel`)

## Usage

Copy `lua_tick_input/` into your game's `mods/` folder (or install it as a ZIP via `modloader_dt.exe --install-mod`) and launch Dirt Town in Dynamic Overlay mode. Press `Ctrl+F11` to toggle Lua UI panels.
