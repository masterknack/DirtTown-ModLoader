# Credit Manager

Inspects the local player snapshot and adjusts the native credit balance during local gameplay ticks.

## What It Demonstrates

- `dt.player.current()` (walker vs. occupied machine) and `dt.session()` local-mutation gating.
- `dt.economy.balance()`, `dt.economy.add`, `dt.economy.spend`, and `dt.economy.set_balance` queued cleanly onto `dt.events.on_tick`.

## Requirements

- **Dynamic Overlay** mode (`in_game_ui`, `player_api`, `economy_api`, `tick_events`).
- Local singleplayer sessions only.

## Install & Run

1. Copy this folder (or zip it) into `Dirt Town/mods/`.
2. Launch via `modloader_dt.exe` and enable **Credit Manager** in **MODS**.
3. Enter local gameplay to inspect player state and add, spend, or set credits.
