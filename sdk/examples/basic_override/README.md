# Example Override

Minimal starter layout for a file-replacement mod that overrides files inside Dirt Town's `data.pack`.

## What It Demonstrates

- Standard `mod.toml` structure with `[mod]` and `[compatibility]`.
- Exact-path resource replacement mirroring `data.pack` (for example `machines/truck.toml`).

## Requirements

- Works in both **Dynamic Overlay** and **Archive Mode** (no Lua capabilities required).

## Install & Run

1. Copy this folder into `Dirt Town/mods/basic_override/`.
2. Copy a real file from `data.pack` (for example using `.\modloader_dt.exe --create-mod basic_override --resource machines/truck.toml`) and edit it.
3. Validate with `.\modloader_dt.exe --check-mods`, then launch via `modloader_dt.exe`.
