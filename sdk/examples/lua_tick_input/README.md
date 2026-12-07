# Example Lua Tick & Input HUD

Demonstrates fixed-timestep 60 Hz simulation callbacks and live native action/axis input queries.

## What It Demonstrates

- `dt.events.on_tick(dt_seconds, tick)` running strictly during active gameplay simulation.
- `dt.input.is_down`, `dt.input.just_pressed`, `dt.input.axis`, and `dt.input.is_captured`.
- Compact in-game HUD panel displaying live tick counters and input states.

## Requirements

- **Dynamic Overlay** mode (`tick_events`, `input_api`, `in_game_ui`).

## Install & Run

1. Copy this folder (or zip it) into `Dirt Town/mods/`.
2. Launch via `modloader_dt.exe` and enable **Example Lua Tick & Input HUD** in **MODS**.
3. Enter any map to observe live simulation ticks and native action inputs.
