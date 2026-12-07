# DirtTown ModLoader Starter Templates

<!-- sdk-meta-start -->
- **SDK / ModLoader Version:** `0.8.13-dev6`
- **Verified Steam Builds (App ID `5275590`):** `27140130`, `27184849`
<!-- sdk-meta-end -->

Use these templates to create a clean, compatible Dirt Town mod in under a minute.

## Quick Start

1. Create a folder under your Dirt Town installation: `Dirt Town/mods/MyMod/`.
2. Copy [`mod.toml`](mod.toml) into `Dirt Town/mods/MyMod/mod.toml` and update `id`, `name`, `author`, `description`, and `[compatibility]`.
3. For a Lua script mod, copy [`init.lua`](init.lua) into `Dirt Town/mods/MyMod/scripts/init.lua` and customize it.
4. *(Optional)* Add [`../lua/`](../lua/) to your VS Code / LuaLS workspace library for full autocomplete on `dt.*`.
5. Validate your mod before launching:
   ```powershell
   .\modloader_dt.exe --check-mods
   ```
6. Launch the game via `modloader_dt.exe`. If your script registers settings via `dt.config.register(...)`, a native gear **`⚙ CONFIG`** button appears automatically next to your mod in the **MODS** panel (Main Menu and **ESC** pause menu).

## Packaging for Players

Zip the `MyMod/` folder so the archive contains `MyMod/mod.toml` (and `MyMod/scripts/init.lua` and/or resource overrides). Players can drop `MyMod.zip` straight into `Dirt Town/mods/` without unpacking.
