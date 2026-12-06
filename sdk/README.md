# DirtTown ModLoader SDK

Guides, starter templates, LuaLS types, and runnable examples for Dirt Town on Steam. SDK `v0.8.11-dev8` targets the full Windows x64 game (App ID `5275590`, build `27140130`) through Dynamic Overlay. Check optional capabilities with `dt.has(...)` after a game update.

## Start Here

- **New to Dirt Town modding? (Resource overrides — `.toml`, `.mesh`, `.png`, `.wav`):**
  Read [`docs/RESOURCE_MODS.md`](docs/RESOURCE_MODS.md).
- **Want conflict-free Lua 5.4 script mods (`scripts/*.lua`)?**
  Read [`docs/LUA_SCRIPTING.md`](docs/LUA_SCRIPTING.md) and enable IDE autocomplete with [`lua/dt.lua`](lua/dt.lua).
- **Want native in-game UI panels, HUD overlays, and per-frame hooks (`dt.ui.*`, `dt.events.on_frame`)?**
  Read [`docs/IN_GAME_UI.md`](docs/IN_GAME_UI.md).
- **Want fixed-timestep simulation ticks and live action input (`dt.events.on_tick`, `dt.input.*`)?**
  Read [`docs/TICK_AND_INPUT.md`](docs/TICK_AND_INPUT.md).
- **Want the current map, camera, weather, or native HUD?**
  Read [`docs/WORLD_MAP_HUD.md`](docs/WORLD_MAP_HUD.md).
- **Want vehicle telemetry, live drivetrain tuning, or reversible game features?**
  Read [`docs/VEHICLES_AND_FEATURES.md`](docs/VEHICLES_AND_FEATURES.md).
- **Curious about upcoming SDK APIs (`v0.9.0`)?**
  Read [`DESIGN.md`](DESIGN.md).

## Release Packages

Each release ships two SDK archives:

- **`DirtTown-ModLoader-SDK-vX.Y.Z.zip`** — guides (`sdk/docs/`), architecture spec (`DESIGN.md`), LuaLS stubs (`sdk/lua/`), and starter templates (`sdk/templates/`), without example mod folders.
- **`DirtTown-ModLoader-SDK-Examples-vX.Y.Z.zip`** — full SDK including runnable example mods under `sdk/examples/`.

## What is Available in `v0.8.11-dev8`

- **Dirt Town Trainer** uses the public SDK for local player and vehicle snapshots, credits, weather and sun time, live drivetrain tuning, model-wide setup, vehicle delivery and native HUD visibility. [Dirt Town Trainer](examples/lua_trainer/)
- **Player and credits**: classify the game session and read the multiplayer role where available, inspect the local walker or occupied vehicle, relocate the local walker on foot, and use the native credit balance during gameplay. See [Player and Economy](docs/PLAYER_AND_ECONOMY.md) and the [Credit Manager](examples/lua_credit_manager/) example.
- **Experimental paint shop swatches**: [Workshop Teal](examples/lua_workshop_teal/) demonstrates [append-only native palette registration](docs/LUA_SCRIPTING.md#experimental-paint-shop-swatches) through `dt.paint.add`.

- **Current map, environment, and native HUD**: read the map identity, place minimap markers, or change supported native HUD slots with [World, Map & HUD](docs/WORLD_MAP_HUD.md).
- **Vehicle telemetry, delivery, and entity snapshots**: query the native delivery catalogue, read active-vehicle speed and RPM, tune supported wheel and traction drives, or spawn mod-owned vehicles at the delivery point, ahead of the player, or at map coordinates. See [Vehicles & Reversible Game Features](docs/VEHICLES_AND_FEATURES.md) and the [vehicle tuning matrix](docs/VEHICLE_TUNING_MATRIX.md).
- **Model paint**: discover supported stock parts and apply colors in local gameplay, with optional player profile persistence, as shown in the [Trainer](examples/lua_trainer/).
- **Resource overrides & direct `.zip` mods**: replace any file inside `data.pack` (TOML configs, meshes, textures, audio) by placing it at the matching path under `mods/<ModName>/`, or drop `mods/<ModName>.zip` straight into `mods/` without unpacking (preflight TOML validation catches syntax/type issues and typos before launch).
- **Sandboxed Lua 5.4 resource patching (`v0.8.4+`)**: place scripts under `mods/<ModName>/scripts/*.lua` to patch TOML and text resources dynamically without replacing whole files:
  - `dt.on_resource(pattern, fn)` — exact path (`"machines/truck.toml"`) or wildcard (`"machines/*.toml"`).
  - `dt.toml.get / set / mul / add` — comment-preserving TOML scalar and flat-array (colors/vectors) patching.
  - `dt.has(capability)` — check optional engine features (`logging`, `resource_patch`, `toml_patch`, `storage`, `in_game_ui`, `hud_api`, `frame_events`, `tick_events`, `input_api`) before using them.
  - `dt.log / warn / error` — structured mod-attributed logging streamed live to the CLI console.
- **Native in-game UI, Simple HUD, Mod Toolbar & cursor mode (`v0.8.5+` – `v0.8.7`)**:
  - `dt.ui.panel(id, title, draw_fn, opts)` — draggable native-styled Dear ImGui panels and HUD overlays with screen-edge anchoring (`anchor`, `offset_x`, `offset_y`), opt-in bottom-center Mod Toolbar (`toolbar = true | "LABEL"` + `dt.ui.toolbar_button`), context scoping (`show_in = "gameplay" | "menu" | "loading" | "all"`), per-panel `hotkey`, and `auto_cursor = true`.
  - `dt.notify(msg, kind, duration)` / `dt.ui.notify(...)` — native warm-paper toast notifications.
  - `dt.ui.is_cursor_mode()` / `dt.ui.set_cursor_mode(bool)` + `Ctrl+F12` manual cursor toggle without pausing via `Esc`, and `Ctrl+F11` global visibility toggle.
  - `dt.events.on_frame(fn)` — per-frame render callback with automatic 3-error circuit breaker and per-frame instruction cap.
- **Fixed-timestep ticks, lifecycle events, Custom Event Bus & persistence (`v0.8.6` – `v0.8.7`)**:
  - `dt.events.on_tick(fn)` — live 60 Hz gameplay simulation tick hook `(step_dt, tick)` (paused in menus/pause/replay seek).
  - `dt.events.on / off / emit / state` — lifecycle events (`loading_enter`, `loading_exit`, `menu_enter`, `game_enter`, `pause_enter`, `pause_exit`, `state_change`, `focus_lost`, `focus_gained`), custom cross-mod messaging (`dt.events.emit`), and handle-based unsubscription across hooks/timers/hotkeys.
  - `dt.storage.get / set / delete / clear / save` — sandboxed per-mod JSON persistence under `modloader/mod-data/<mod_id>.json`.
  - `dt.events.after / every` & `dt.time.now / sim` — real-time and simulation-time timers and clocks.
  - `dt.input.is_down / just_pressed / axis / is_captured` + standalone `dt.input.on_hotkey / off_hotkey` for background mods without UI. Game-action queries require `dt.has("input_api")`.
- **IDE autocomplete**: add [`lua/dt.lua`](lua/dt.lua) to your Lua Language Server workspace library.
- **ZIP packaging**: distribute `<ModName>/mod.toml` + overrides and/or `scripts/*.lua` in a ZIP; players can either drop the ZIP directly into `mods/` or install it with `modloader_dt.exe --install-mod <file>.zip`.

## Directory Layout

- [`docs/RESOURCE_MODS.md`](docs/RESOURCE_MODS.md) — step-by-step guide to creating, testing, and packaging resource-override mods.
- [`docs/LUA_SCRIPTING.md`](docs/LUA_SCRIPTING.md) — full Lua 5.4 scripting guide, API reference, recipes, sandbox rules, and VS Code setup.
- [`docs/IN_GAME_UI.md`](docs/IN_GAME_UI.md) — guide to building native-styled in-game UI panels, HUDs, and `on_frame` hooks.
- [`docs/TICK_AND_INPUT.md`](docs/TICK_AND_INPUT.md) — guide to fixed-timestep simulation hooks (`dt.events.on_tick`) and live action queries (`dt.input.*`).
- [`docs/WORLD_MAP_HUD.md`](docs/WORLD_MAP_HUD.md) — active-map identity, camera, weather, terrain, and supported HUD slots.
- [`docs/VEHICLES_AND_FEATURES.md`](docs/VEHICLES_AND_FEATURES.md) — vehicle telemetry, physics, placement, entity snapshots, and reversible feature controls.
- [`docs/VEHICLE_TUNING_MATRIX.md`](docs/VEHICLE_TUNING_MATRIX.md) — model-by-model tuning and readout availability.
- [`DESIGN.md`](DESIGN.md) — SDK architecture specification and milestone roadmap (`v0.8.4` – `v0.9.0`).
- [`lua/dt.lua`](lua/dt.lua) — LuaLS / EmmyLua type definitions.
- [`templates/mod.toml`](templates/mod.toml) — starter mod manifest template.
- [`templates/init.lua`](templates/init.lua) — starter Lua 5.4 script template.
- [`examples/basic_override/`](examples/basic_override/) — minimal full-file resource override example *(in `SDK-Examples` ZIP)*.
- [`examples/lua_patch/`](examples/lua_patch/) — conflict-free Lua 5.4 TOML patch example *(in `SDK-Examples` ZIP)*.
- [`examples/lua_ui_panel/`](examples/lua_ui_panel/) — live FPS telemetry HUD & interactive native UI panel example *(in `SDK-Examples` ZIP)*.
- [`examples/lua_tick_input/`](examples/lua_tick_input/) — fixed-step simulation tick & live input monitor HUD example *(in `SDK-Examples` ZIP)*.
- [`examples/lua_world_map_hud/`](examples/lua_world_map_hud/) — world data, map markers, and native vehicle HUD example *(in `SDK-Examples` ZIP)*.
- [`examples/lua_realistic_vehicle_hud/`](examples/lua_realistic_vehicle_hud/) — speedometer and tachometer *(in `SDK-Examples` ZIP)*.
- [`examples/lua_drive_range/`](examples/lua_drive_range/) — local drive range selector and engine/transmission tuning panel for the full Steam build *(in `SDK-Examples` ZIP)*.
- [`examples/lua_vehicle_lifecycle/`](examples/lua_vehicle_lifecycle/) — native vehicle delivery, terrain placement, return, and entity snapshots *(in `SDK-Examples` ZIP)*.

---

Author: MasterKnack
