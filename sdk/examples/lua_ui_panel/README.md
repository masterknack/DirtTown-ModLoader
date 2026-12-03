# Lua In-Game UI Panel Example (`v0.8.5+`)

This example demonstrates how to build a native-styled Dear ImGui panel and track live frame telemetry using **Lua 5.4** (`dt.events.on_frame` and `dt.ui.panel`).

## Features Demonstrated

- Checking optional capabilities safely with `dt.has("in_game_ui")` and `dt.has("frame_events")`.
- Tracking smoothed FPS, session time, and menu vs. gameplay state inside `dt.events.on_frame(fn)`.
- Rendering native Dirt Town widgets (`ui.text`, `ui.progress`, `ui.separator`, `ui.checkbox`, `ui.slider`, `ui.button`).
- Toggling Lua UI visibility in-game with **`Ctrl+F11`** (or **MODS → Diagnostics → lua ui: on/off**).

## Usage

1. Copy this folder into `<GameDir>/mods/ExampleLuaUi/`.
2. Verify discovery with `.\modloader_dt.exe --check-mods`.
3. Launch the game with `.\modloader_dt.exe` in Dynamic Overlay mode.
