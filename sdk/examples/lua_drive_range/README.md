# Drive Range

Reversible live drivetrain tuning panel for supported vehicles during local gameplay.

## What It Demonstrates

- Reading live vehicle snapshots via `dt.vehicle.active()`.
- Session-only drivetrain overrides (`range`, `engine_torque`, `engine_max_rpm`, `gear_ratio_scale`) via `dt.vehicle.set(...)` and one-click reset.
- Automatic rollback on seat exit, map unload, or mod disable.

## Requirements

- **Dynamic Overlay** mode (`in_game_ui`, `vehicle_api`, `vehicle_tuning`; optional `vehicle_physics`).
- Local singleplayer sessions only. See [`../../docs/VEHICLE_TUNING_MATRIX.md`](../../docs/VEHICLE_TUNING_MATRIX.md).

## Install & Run

1. Copy this folder (or zip it) into `Dirt Town/mods/`.
2. Launch via `modloader_dt.exe` and enable **Drive Range** in **MODS**.
3. Sit in a supported vehicle in local gameplay to adjust and reset live drivetrain settings.
