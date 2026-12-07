# Realistic Vehicle HUD

Compact, native-styled vehicle instrument cluster showing live speed (KM/H or MPH) and engine RPM while seated.

## What It Demonstrates

- `dt.vehicle.active()` live snapshots (speed, RPM, drive range, configured top speed).
- Anchored HUD overlay (`dt.ui.panel` with `anchor` and unit toggle persisted via `dt.storage`).

## Requirements

- **Dynamic Overlay** mode (`in_game_ui`, `vehicle_api`; optional `hud_api`, `storage`).

## Install & Run

1. Copy this folder (or zip it) into `Dirt Town/mods/`.
2. Launch via `modloader_dt.exe` and enable **Realistic Vehicle HUD** in **MODS**.
3. Enter any supported vehicle in gameplay to view the live speedometer and tachometer.
