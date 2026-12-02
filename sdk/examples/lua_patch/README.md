# Lua TOML Patch Example

This example shows how to patch a game resource dynamically using **Lua 5.4** without replacing the entire file from `data.pack`.

## Why use a Lua patch?

When two mods both override `machines/truck.toml` as a full file, only the higher-priority mod wins. With `scripts/init.lua` and `dt.on_resource(...)`:

- Multiple mods can patch different keys of the same TOML file without conflicts.
- Patches apply from lowest priority to highest priority (`#1` runs last and has final say).
- Works directly in Dynamic Overlay mode without modifying `data.pack`.

## Usage

1. Copy this folder into `<GameDir>/mods/ExampleLuaPatch/`.
2. Preview scripts and overrides:
   ```powershell
   .\modloader_dt.exe --check-mods
   ```
3. Launch the game with `.\modloader_dt.exe`.
