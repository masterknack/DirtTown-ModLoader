# Example Lua Patch

Demonstrates conflict-free TOML patching with sandboxed Lua 5.4 so multiple mods can safely edit the same `data.pack` configuration file.

## What It Demonstrates

- Capability checking with `dt.has("toml_patch")`.
- Dynamic resource patching via `dt.on_resource` and comment-preserving `dt.toml.*` helpers (`mul`, `set`, `add`).

## Requirements

- **Dynamic Overlay** mode (`toml_patch` capability).

## Install & Run

1. Copy this folder (or zip it) into `Dirt Town/mods/`.
2. Launch via `modloader_dt.exe` and confirm **Example Lua Patch** is enabled in **MODS**.
3. Check the ModLoader console for `[lua:example-lua-patch]` patch messages.
