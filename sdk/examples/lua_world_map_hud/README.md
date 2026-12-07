# Example Lua World, Map & HUD

Demonstrates live world/terrain inspection, reversible weather and sky overrides, custom map markers, and native HUD visibility controls.

## What It Demonstrates

- `dt.map.current()`, `dt.world.time()`, `dt.world.weather()`, `dt.world.height_at(x, z)`, and `dt.camera.get()`.
- Reversible `dt.weather.*` and `dt.env.*` overrides (temperature, rain, snow, sun hour).
- Custom minimap and site-map markers via `dt.map.set_marker` / `clear_markers`.
- Native HUD visibility controls via `dt.hud.set_visible` / `clear`.

## Requirements

- **Dynamic Overlay** mode (`in_game_ui`, `world_api`, `map_api`; optional `weather_control`, `env_control`, `native_hud_api`).

## Install & Run

1. Copy this folder (or zip it) into `Dirt Town/mods/`.
2. Launch via `modloader_dt.exe` and enable **Example Lua World, Map & HUD** in **MODS**.
3. Enter local gameplay to inspect world readouts, place markers, and test weather/HUD overrides.
