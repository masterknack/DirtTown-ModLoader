# DirtTown ModLoader SDK

Guides, starter templates, LuaLS type definitions, examples, and architecture reference for creating Dirt Town mods.

## Start Here

- **New to Dirt Town modding? (Resource overrides — `.toml`, `.mesh`, `.png`, `.wav`):**
  Read [`docs/RESOURCE_MODS.md`](docs/RESOURCE_MODS.md).
- **Want conflict-free Lua 5.4 script mods (`scripts/*.lua`)?**
  Read [`docs/LUA_SCRIPTING.md`](docs/LUA_SCRIPTING.md) and enable IDE autocomplete with [`lua/dt.lua`](lua/dt.lua).
- **Want native in-game UI panels, HUD overlays, and per-frame hooks (`dt.ui.*`, `dt.events.on_frame`)?**
  Read [`docs/IN_GAME_UI.md`](docs/IN_GAME_UI.md).
- **Want fixed-timestep simulation ticks and live action input (`dt.events.on_tick`, `dt.input.*`)?**
  Read [`docs/TICK_AND_INPUT.md`](docs/TICK_AND_INPUT.md).
- **Curious about upcoming SDK APIs (`v0.9.0`)?**
  Read [`DESIGN.md`](DESIGN.md).

## Release Packages

Each release ships two SDK archives:

- **`DirtTown-ModLoader-SDK-vX.Y.Z.zip`** — guides (`sdk/docs/`), architecture spec (`DESIGN.md`), LuaLS stubs (`sdk/lua/`), and starter templates (`sdk/templates/`), without example mod folders.
- **`DirtTown-ModLoader-SDK-Examples-vX.Y.Z.zip`** — full SDK including runnable example mods under `sdk/examples/`.

## What is Available in `v0.8.6`

- **Resource overrides**: replace any file inside `data.pack` (TOML configs, meshes, textures, audio) by placing it at the matching path under `mods/<ModName>/`.
- **Sandboxed Lua 5.4 resource patching (`v0.8.4+`)**: place scripts under `mods/<ModName>/scripts/*.lua` to patch TOML and text resources dynamically without replacing whole files:
  - `dt.on_resource(pattern, fn)` — exact path (`"machines/truck.toml"`) or wildcard (`"machines/*.toml"`).
  - `dt.toml.get / set / mul / add` — comment-preserving TOML scalar and flat-array (colors/vectors) patching.
  - `dt.has(capability)` — check optional engine features (`logging`, `resource_patch`, `toml_patch`, `in_game_ui`, `frame_events`, `tick_events`, `input_api`) before using them.
  - `dt.log / warn / error` — structured mod-attributed logging streamed live to the CLI console.
- **Native in-game UI, cursor mode & per-panel hotkeys (`v0.8.5+` / `v0.8.6`)**:
  - `dt.ui.panel(id, title, draw_fn, opts)` — draggable native-styled Dear ImGui panels and HUD overlays with context scoping (`show_in = "gameplay" | "menu" | "all"`, defaulting to `"gameplay"` so the Main Menu stays uncluttered), per-panel `hotkey` (e.g. `"F9"`, `"Ctrl+Shift+M"`), and `auto_cursor = true`.
  - `dt.ui.is_cursor_mode()` / `dt.ui.set_cursor_mode(bool)` + `Ctrl+F12` manual cursor toggle without pausing via `Esc`, and `Ctrl+F11` global visibility toggle.
  - `dt.events.on_frame(fn)` — per-frame render callback with automatic 3-error circuit breaker and per-frame instruction cap.
- **Fixed-timestep ticks, lifecycle events, timers & headless hotkeys (`v0.8.6`)**:
  - `dt.events.on_tick(fn)` — live 60 Hz gameplay simulation tick hook `(step_dt, tick)` (paused in menus/pause/replay seek).
  - `dt.events.on / off / state` — lifecycle events (`menu_enter`, `game_enter`, `pause_enter`, `pause_exit`, `state_change`, `focus_lost`, `focus_gained`) and handle-based unsubscription across hooks/timers/hotkeys.
  - `dt.events.after / every` & `dt.time.now / sim` — real-time and simulation-time timers and clocks.
  - `dt.input.is_down / just_pressed / axis / is_captured` + standalone `dt.input.on_hotkey / off_hotkey` for background mods without UI.
- **IDE autocomplete**: add [`lua/dt.lua`](lua/dt.lua) to your Lua Language Server workspace library.
- **ZIP packaging**: distribute `<ModName>/mod.toml` + overrides and/or `scripts/*.lua` in a ZIP; players install it with `modloader_dt.exe --install-mod <file>.zip`.

## Directory Layout

- [`docs/RESOURCE_MODS.md`](docs/RESOURCE_MODS.md) — step-by-step guide to creating, testing, and packaging resource-override mods.
- [`docs/LUA_SCRIPTING.md`](docs/LUA_SCRIPTING.md) — full Lua 5.4 scripting guide, API reference, recipes, sandbox rules, and VS Code setup.
- [`docs/IN_GAME_UI.md`](docs/IN_GAME_UI.md) — guide to building native-styled in-game UI panels, HUDs, and `on_frame` hooks.
- [`docs/TICK_AND_INPUT.md`](docs/TICK_AND_INPUT.md) — guide to fixed-timestep simulation hooks (`dt.events.on_tick`) and live action queries (`dt.input.*`).
- [`DESIGN.md`](DESIGN.md) — SDK architecture specification and milestone roadmap (`v0.8.4` – `v0.9.0`).
- [`lua/dt.lua`](lua/dt.lua) — LuaLS / EmmyLua type definitions.
- [`templates/mod.toml`](templates/mod.toml) — starter mod manifest template.
- [`templates/init.lua`](templates/init.lua) — starter Lua 5.4 script template.
- [`examples/basic_override/`](examples/basic_override/) — minimal full-file resource override example *(in `SDK-Examples` ZIP)*.
- [`examples/lua_patch/`](examples/lua_patch/) — conflict-free Lua 5.4 TOML patch example *(in `SDK-Examples` ZIP)*.
- [`examples/lua_ui_panel/`](examples/lua_ui_panel/) — live FPS telemetry HUD & interactive native UI panel example *(in `SDK-Examples` ZIP)*.
- [`examples/lua_tick_input/`](examples/lua_tick_input/) — fixed-step simulation tick & live input monitor HUD example *(in `SDK-Examples` ZIP)*.

---

Author: MasterKnack
