# Example Lua UI Panel & Gear Settings

Demonstrates a native-styled in-game UI panel with live frame telemetry, toolbar button, hotkeys, and declarative gear-icon settings (`dt.config`).

## What It Demonstrates

- `dt.events.on_frame(fn)` for smoothed 5 Hz FPS and session telemetry.
- `dt.ui.panel(...)` with `anchor`, `hotkey = "F10"`, `auto_cursor = true`, `toolbar = "FPS"`, and `dt.notify(...)`.
- `dt.config.register(...)`, `dt.config.get/set`, and live `dt.config.on_change` exposing a native gear **`⚙ CONFIG`** button in **MODS** (both Main Menu and **ESC** pause menu), with automatic fallback to `dt.storage`.

## Requirements

- **Dynamic Overlay** mode (`in_game_ui`, `frame_events`; optional `mod_config`, `storage`).

## Install & Run

1. Copy this folder (or zip it) into `Dirt Town/mods/`.
2. Launch via `modloader_dt.exe` and enable **Example Lua UI Panel** in **MODS**.
3. In gameplay, press **`F10`** to toggle the panel, **`Ctrl+F11`** to toggle all Lua UI, or open **ESC → MODS → `⚙ CONFIG`** to tweak settings live.
