# DirtTown ModLoader SDK

This directory contains templates, examples, and reference documentation for creating Dirt Town mods compatible with **DirtTown ModLoader**.

## Release packages

Each release ships two SDK archives:

- **`DirtTown-ModLoader-SDK-vX.Y.Z.zip`** — lean SDK containing documentation and starter templates (`sdk/templates/`), without example mod folders.
- **`DirtTown-ModLoader-SDK-Examples-vX.Y.Z.zip`** — full SDK containing documentation, starter templates, and runnable examples (`sdk/examples/`).

## Current capabilities (`v0.8.3`)

- **Resource overrides**: replace any file inside `data.pack` (TOML configs, meshes, textures, audio, etc.) by placing a file at the matching relative path under `mods/<ModName>/`.
- **Metadata (`mod.toml`)**: declare `id`, `name`, `version`, `author`, `description`, `enabled`, and `priority`. See [`templates/mod.toml`](templates/mod.toml).
- **Load order & profiles**: control conflict winners via `modloader/config.toml` or the in-game **MODS** panel.
- **ZIP packaging**: distribute your mod as a ZIP archive containing `<ModName>/mod.toml` and override files; players can install it directly with `modloader_dt.exe --install-mod <file>.zip`.

## Planned scripting SDK (`v0.8.4`–`v0.9.0`)

Upcoming releases add embedded **Lua 5.4** scripting inside `dt_hook.dll` so mods can patch TOML/table values dynamically instead of replacing entire files:

- Resource patch hooks (`scripts/*.lua`) invoked during DIGP resource loading.
- Conflict-free multi-mod edits on shared vehicle/economy TOML files.
- Structured Lua API definitions and LuaLS type stubs under `sdk/lua/`.

## Contents

- [`templates/mod.toml`](templates/mod.toml) — starter manifest template.
- [`examples/basic_override/`](examples/basic_override/) — minimal `mod.toml` and folder structure for a resource-override mod *(included in `DirtTown-ModLoader-SDK-Examples-vX.Y.Z.zip`)*.

---

Author: MasterKnack
