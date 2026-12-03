# Lua In-Game UI Panel Example (`v0.8.5+` – `v0.8.7`)

This example demonstrates how to build a native-styled Dear ImGui panel with live frame telemetry, persistent per-mod settings, anchored placement, toast notifications, and an opt-in Mod Toolbar button using **Lua 5.4**.

## Features Demonstrated

- Checking optional capabilities safely with `dt.has("in_game_ui")`, `dt.has("frame_events")`, and `dt.has("storage")`.
- Tracking smoothed FPS, session time, and menu vs. gameplay state inside `dt.events.on_frame(fn)` (with 5 Hz display throttling for crisp numbers at high FPS).
- Rendering native Dirt Town widgets (`ui.text`, `ui.progress`, `ui.separator`, `ui.checkbox`, `ui.slider`, `ui.button`).
- Persisting user settings (`show_details`, `target_fps`) across restarts with `dt.storage.get` / `dt.storage.set`.
- Resolution-adaptive anchoring (`anchor = "top_left"`), gameplay-only scoping (`show_in = "gameplay"`), per-panel toggle hotkey (`hotkey = "F10"`) with `auto_cursor = true`, an opt-in Mod Toolbar button (`toolbar = "FPS"`), and toast notifications (`dt.notify`).
- Toggling global Lua UI visibility in-game with **`Ctrl+F11`** (or **MODS → `[x] Expert` → Diagnostics → lua ui: on/off**).

## Usage

1. Copy this folder into `<GameDir>/mods/ExampleLuaUi/` (or zip it and drop `ExampleLuaUi.zip` directly into `mods/`).
2. Verify discovery with `.\modloader_dt.exe --check-mods`.
3. Launch the game with `.\modloader_dt.exe` in Dynamic Overlay mode.
