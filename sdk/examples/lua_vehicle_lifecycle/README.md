# Vehicle Delivery

Demonstrates spawning vehicles from the native delivery catalogue, placing them with terrain/clearance checks, and returning mod-spawned vehicles.

## What It Demonstrates

- `dt.vehicle.spawn_options()` catalogue queries and `dt.vehicle.spawn(...)` placement (delivery pad, ahead of player, or exact X/Z coordinates).
- Safe `dt.vehicle.remove(id)` for vehicles spawned by the mod during the current map session.
- `dt.entity.*` roster inspection and automatic cleanup on `map_unloading`.

## Requirements

- **Dynamic Overlay** mode (`in_game_ui`, `vehicle_lifecycle`, `vehicle_placement`; optional `vehicle_spawn_catalog`, `entity_api`).
- Local singleplayer sessions only.

## Install & Run

1. Copy this folder (or zip it) into `Dirt Town/mods/`.
2. Launch via `modloader_dt.exe` and enable **Vehicle Delivery** in **MODS**.
3. Enter local gameplay to spawn, inspect, and return vehicles from the panel.
