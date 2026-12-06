# Creating Resource-Override Mods

Resource-override mods replace existing files inside Dirt Town's `data.pack` archive — such as vehicle `.toml` configs, `.mesh` models, `.png` textures, `.skin` files, fonts, or `.wav` audio — without editing `data.pack` manually.

## 1. Exploring Vanilla Resources

Before creating a mod, inspect the exact paths inside `data.pack`:

```powershell
# Unpack data.pack into <GameDir>/data/ (read-only reference copy)
.\modloader_dt.exe --unpack
```

Common resource folders inside `data.pack`:
- `machines/` — vehicle configs and meshes (for example `machines/dozer.toml`, `machines/truck.toml`, `machines/excavator.toml`)
- `ui/` — interface configuration files (for example `ui/start.toml`)

> [!NOTE]
> Every non-manifest file in a resource-override mod must match an **existing** relative path inside `data.pack`. Adding brand-new archive entries is not supported.

## 2. Quickest Way to Start (`--create-mod`)

ModLoader can scaffold a ready-to-edit mod folder by extracting a vanilla file straight from `data.pack`:

```powershell
.\modloader_dt.exe --create-mod BetterTruck --resource machines/truck.toml
```

This creates:

```text
mods/
  BetterTruck/
    mod.toml
    machines/
      truck.toml
```

Edit `mods/BetterTruck/machines/truck.toml`, then validate your changes.

## 3. Manifest Reference (`mod.toml`)

Copy [`../templates/mod.toml`](../templates/mod.toml) into your mod folder. All fields under `[mod]` are optional, but filling them in makes your mod clear in `--check-mods` and the in-game **MODS** panel:

```toml
[mod]
id = "better-truck"           # Stable identifier (defaults to folder name)
name = "Better Truck"         # Display name shown in the MODS panel
version = "1.0.0"             # Semantic version string
author = "John Doe"           # Creator name
description = "Improves truck torque and suspension."
enabled = true                # Default enabled state (overridden by config.toml)
priority = 10                 # Default priority (higher wins; overridden by config.toml)
```

## 4. Load Order & Conflicts

When two active mods override the same relative path (for example `machines/dozer.toml`), only the higher-priority mod's file is served:

- Players control final load order in `modloader/config.toml`, via `--set-order ModA ModB`, or in the in-game **MODS → Load Order** tab (top `#1` wins conflicts).
- If you only want to tweak a few TOML parameters and stay compatible with other mods editing the same vehicle, use a **Lua 5.4 script mod** instead — see [`LUA_SCRIPTING.md`](LUA_SCRIPTING.md).

## 5. Validation & Testing

Always validate before launching the game:

```powershell
# Verify paths, TOML syntax/types against vanilla data.pack, load order, and conflicts
.\modloader_dt.exe --check-mods

# Launch with full logging and automatic mod-report-latest.json
.\modloader_dt.exe --debug
```

Starting in **`v0.8.7`**, ModLoader includes a **data-driven preflight TOML validator** that compares every modded `.toml` override against its vanilla counterpart inside `data.pack`:
- **Blocking errors:** invalid UTF-8/TOML syntax, non-finite floats (`NaN` / `Inf`), and value type mismatches against vanilla (for example replacing a number with a string or mismatched color-vector element types).
- **Non-blocking warnings:** unknown keys with `did you mean '...'?` typo suggestions in overrides and `mod.toml`.

Inside the game (on the supported build with `dt_hook.dll`):
1. Open **MODS** (`Ctrl+F10` on the main menu).
2. Confirm your mod is listed as active. Enable **`[x] Expert`** in the header to inspect its expanded file list, priority rank, conflicts, and the **Diagnostics** tab.
3. Enter gameplay so the game actually loads the vehicle/resource, then inspect **Diagnostics** (or run `.\modloader_dt.exe --runtime-status` / `--mod-report`) to confirm `READ_OK` and zero parser errors.
4. Remember: `READ_OK` confirms the game read your modded bytes; always verify the actual in-game visual or gameplay effect.

> [!TIP]
> ModLoader does not live-reload cached resources. After editing a file inside `mods/`, restart the game through ModLoader (or click **Apply & Restart** in the **MODS** panel).

## 6. Packaging a Mod for Distribution

Package your mod as a ZIP archive with a single top-level mod folder:

```text
BetterTruck-v1.0.0.zip
  BetterTruck/
    mod.toml
    machines/
      truck.toml
```

Starting in **`v0.8.7`**, players can install your mod in **two** equally supported ways:
- **Drop directly into `mods/`:** place `BetterTruck-v1.0.0.zip` straight into `<GameDir>/mods/` without extracting (works in both Dynamic Overlay and Archive Mode).
- **Extract via CLI:**
  ```powershell
  .\modloader_dt.exe --install-mod BetterTruck-v1.0.0.zip
  ```

Rules checked automatically for both direct `.zip` mods and `--install-mod`:
- No path traversal (`..`), drive letters, symlinks, zip bombs, or unsafe filenames.
- Every `.toml` file must parse cleanly as valid UTF-8 TOML and pass preflight type validation against `data.pack`.
- Replacement targets must match the full path in the current `data.pack`.
- On launch, a missing replacement target skips the entire mod, including its Lua scripts. The log names the mod and missing path. `--check-mods` and `--install-mod` reject missing replacement targets.
- When wrapping root-level replacement files in a direct ZIP mod, include `mod.toml` inside the wrapper to identify it as a mod folder.
