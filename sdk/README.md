# DirtTown ModLoader SDK

Guides, starter templates, LuaLS type definitions, examples, and architecture reference for creating Dirt Town mods.

## Start Here

- **New to Dirt Town modding? (Resource overrides — `.toml`, `.mesh`, `.png`, `.wav`):**
  Read [`docs/RESOURCE_MODS.md`](docs/RESOURCE_MODS.md).
- **Want conflict-free Lua 5.4 script mods (`scripts/*.lua`)?**
  Read [`docs/LUA_SCRIPTING.md`](docs/LUA_SCRIPTING.md) and enable IDE autocomplete with [`lua/dt.lua`](lua/dt.lua).
- **Curious about upcoming SDK APIs (`v0.8.5` – `v0.9.0`)?**
  Read [`DESIGN.md`](DESIGN.md).

## Release Packages

Each release ships two SDK archives:

- **`DirtTown-ModLoader-SDK-vX.Y.Z.zip`** — guides (`sdk/docs/`), architecture spec (`DESIGN.md`), LuaLS stubs (`sdk/lua/`), and starter templates (`sdk/templates/`), without example mod folders.
- **`DirtTown-ModLoader-SDK-Examples-vX.Y.Z.zip`** — full SDK including runnable example mods under `sdk/examples/`.

## What is Available in `v0.8.4`

- **Resource overrides**: replace any file inside `data.pack` (TOML configs, meshes, textures, audio) by placing it at the matching path under `mods/<ModName>/`.
- **Sandboxed Lua 5.4 resource patching**: place scripts under `mods/<ModName>/scripts/*.lua` to patch TOML and text resources dynamically without replacing whole files:
  - `dt.on_resource(pattern, fn)` — exact path (`"machines/truck.toml"`) or wildcard (`"machines/*.toml"`).
  - `dt.toml.get / set / mul / add` — comment-preserving TOML scalar and flat-array (colors/vectors) patching.
  - `dt.has(capability)` — check optional engine features before using them.
  - `dt.log / warn / error` — structured mod-attributed logging.
- **IDE autocomplete**: add [`lua/dt.lua`](lua/dt.lua) to your Lua Language Server workspace library.
- **ZIP packaging**: distribute `<ModName>/mod.toml` + overrides and/or `scripts/*.lua` in a ZIP; players install it with `modloader_dt.exe --install-mod <file>.zip`.

## Directory Layout

- [`docs/RESOURCE_MODS.md`](docs/RESOURCE_MODS.md) — step-by-step guide to creating, testing, and packaging resource-override mods.
- [`docs/LUA_SCRIPTING.md`](docs/LUA_SCRIPTING.md) — full Lua 5.4 scripting guide, API reference, recipes, sandbox rules, and VS Code setup.
- [`DESIGN.md`](DESIGN.md) — SDK architecture specification and milestone roadmap (`v0.8.4` – `v0.9.0`).
- [`lua/dt.lua`](lua/dt.lua) — LuaLS / EmmyLua type definitions.
- [`templates/mod.toml`](templates/mod.toml) — starter mod manifest template.
- [`templates/init.lua`](templates/init.lua) — starter Lua 5.4 script template.
- [`examples/basic_override/`](examples/basic_override/) — minimal full-file resource override example *(in `SDK-Examples` ZIP)*.
- [`examples/lua_patch/`](examples/lua_patch/) — conflict-free Lua 5.4 TOML patch example *(in `SDK-Examples` ZIP)*.

---

Author: MasterKnack
