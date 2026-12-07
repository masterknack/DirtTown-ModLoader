# DirtTown ModLoader SDK

Guides, starter templates, LuaLS types, and runnable examples for Dirt Town on Steam. SDK `v0.8.12` supports the full Windows x64 game (App ID `5275590`) on verified builds `27140130` and `27184849` through Dynamic Overlay (plus `--diagnose-build` / `scripts/port_game_build.py` and fail-closed external `modloader/compat/<sha256>.json` profiles for new updates). Build `27184849` adds live per-vehicle top-speed tuning (`vehicle_top_speed`) and on-foot Fly / No Clip (`player_fly`), while `0.8.12` adds vehicle-aware teleport (`vehicle_teleport`), read-only `dt.economy.stats()`, declarative Mod Config (`mod_config`, `dt.config.*` with native gear button in MODS & ESC pause menu), optional `mod.toml` `[compatibility]` manifest validation, and the complete native `ui_widgets` suite (`ui.begin_tab_view`, searchable `ui.combobox`, multiline `ui.text_box`, retained C++ dynamic surfaces `dt.ui.create_image` + `:blit_heightmap` + `ui.image`, `ui.listbox`, `ui.multi_select`, `ui.table`, `ui.keybind`, `ui.plot_lines`/`plot_bars`, `ui.canvas`, and `ui.pixel_image`). See [`docs/SDK_0_8_12.md`](docs/SDK_0_8_12.md) for the full capability matrix and `v0.9.0` API-freeze preparation. Check optional capabilities with `dt.has(...)` before using them.

## Start Here

- **What's new in `0.8.12` & complete capability matrix:**
  Read [`docs/SDK_0_8_12.md`](docs/SDK_0_8_12.md).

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
- **Want to list paintable parts and change vehicle colors during gameplay?**
  Read [the model palette API](docs/LUA_SCRIPTING.md#experimental-live-model-palette).
- **Want to relocate the local player or adjust credits?**
  Read [`docs/PLAYER_AND_ECONOMY.md`](docs/PLAYER_AND_ECONOMY.md).
- **Curious about upcoming SDK APIs (`v0.9.0`)?**
  Read [`DESIGN.md`](DESIGN.md).

## Release Packages

Stable releases ship two SDK archives:

- **`DirtTown-ModLoader-SDK-vX.Y.Z.zip`** — guides (`sdk/docs/`), architecture spec (`DESIGN.md`), LuaLS stubs (`sdk/lua/`), and starter templates (`sdk/templates/`), without example mod folders.
- **`DirtTown-ModLoader-SDK-Examples-vX.Y.Z.zip`** — full SDK including runnable example mods under `sdk/examples/`.

## What's new in 0.8.12

- **Steam build `27184849` & Game-Build Compatibility Layer**: verified AOB signatures, 105-entry action table, UI/HUD/paint/world/vehicle hook profiles for build `27184849` alongside `27140130`, plus `--diagnose-build`, `scripts/port_game_build.py`, external `modloader/compat/<sha256>.json` profiles, and automatic clean `data.pack` baseline refresh.
- **Declarative Mod Config (`mod_config`) & ESC Pause Menu MODS**: `dt.config.register`/`define`/`get`/`set`/`all`/`reset`/`on_change` with a native gear **`⚙ CONFIG`** button in **MODS** (accessible from both the Main Menu and the in-game **ESC** pause menu).
- **Complete Native UI Widget Library (`ui_widgets`, 33+ widgets)**: framed `ui.begin_tab_view` (with badges), searchable `ui.combobox`, multiline `ui.text_box`, retained C++ dynamic images (`dt.ui.create_image` + `:blit_heightmap` + clickable `ui.image`), `ui.listbox`, `ui.multi_select`, `ui.table`, `ui.keybind`, `ui.plot_lines`/`plot_bars`, `ui.canvas`, `ui.pixel_image`, `ui.color_picker`, `ui.tooltip`, and more. See [In-Game UI Guide](docs/IN_GAME_UI.md).
- **New Gameplay APIs**: live vehicle top speed (`vehicle_top_speed`, 50–150%), vehicle & seated teleport (`vehicle_teleport`), on-foot Fly / No Clip (`player_fly`), read-only `dt.economy.stats()`, and optional `mod.toml` `[compatibility]` validation.
- **[Dirt Town Trainer `1.0.0`](examples/lua_trainer/)**: rebuilt around the new UI and Mod Config APIs with an interactive click-to-teleport dynamic terrain heightmap, Fly/No Clip keybind, seated vehicle teleport & Bring Vehicle, live speed & economy charts, Bandvagn paint, compact HUD, and gear-icon settings. See the [0.8.12 SDK guide](docs/SDK_0_8_12.md).

## What is Available in `v0.8.12`

- **Dirt Town Trainer** demonstrates local gameplay controls for the player, credits, weather, the sun, vehicle tuning and setup, delivery, model paint, and the native HUD. [Dirt Town Trainer](examples/lua_trainer/)
- **Player and credits**: classify the game session and read the multiplayer role where available, inspect the local walker or occupied vehicle, relocate the local walker on foot, and use the native credit balance during gameplay. See [Player and Economy](docs/PLAYER_AND_ECONOMY.md) and the [Credit Manager](examples/lua_credit_manager/) example.
- **Experimental paint shop swatches**: [Workshop Teal](examples/lua_workshop_teal/) demonstrates [append-only native palette registration](docs/LUA_SCRIPTING.md#experimental-paint-shop-swatches) through `dt.paint.add`.
- **Current map, weather, and native HUD**: read the map identity, place minimap markers, override rain and snow or temperature, and change supported native HUD slots. [World, Map & HUD](docs/WORLD_MAP_HUD.md)
- **Vehicle telemetry, delivery, and entity snapshots**: query the native delivery catalogue, read active-vehicle speed and RPM, tune supported wheel and traction drives, or spawn mod-owned vehicles at the delivery point, ahead of the player, or at map coordinates. See [Vehicles & Reversible Game Features](docs/VEHICLES_AND_FEATURES.md) and the [vehicle tuning matrix](docs/VEHICLE_TUNING_MATRIX.md).
- **Experimental model paint**: discover 43 stock paint areas across six models, apply a local palette color on a gameplay tick, and opt into saving through the player profile shared across the player's worlds. Bandvagn painting is deferred to the next version. [Model paint API](docs/LUA_SCRIPTING.md#experimental-live-model-palette) · [Trainer](examples/lua_trainer/)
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
- [`docs/PLAYER_AND_ECONOMY.md`](docs/PLAYER_AND_ECONOMY.md) — session mode, player snapshots, on-foot relocation, and credits.
- [`docs/VEHICLES_AND_FEATURES.md`](docs/VEHICLES_AND_FEATURES.md) — vehicle telemetry, physics, placement, entity snapshots, and reversible feature controls.
- [`docs/VEHICLE_TUNING_MATRIX.md`](docs/VEHICLE_TUNING_MATRIX.md) — model-by-model tuning and readout availability.
- [`docs/SDK_0_8_11.md`](docs/SDK_0_8_11.md) — changes across the 0.8.11 development cycle and how to use them.
- [`DESIGN.md`](DESIGN.md) — SDK architecture specification and milestone roadmap (`v0.8.4` – `v0.9.0`).
- [`lua/dt.lua`](lua/dt.lua) — LuaLS / EmmyLua type definitions.
- [`templates/mod.toml`](templates/mod.toml) — starter mod manifest template.
- [`templates/init.lua`](templates/init.lua) — starter Lua 5.4 script template.
The examples below are included in the `SDK-Examples` ZIP.

- [`examples/basic_override/`](examples/basic_override/) — minimal full-file resource override example.
- [`examples/lua_patch/`](examples/lua_patch/) — conflict-free Lua 5.4 TOML patch example.
- [`examples/lua_ui_panel/`](examples/lua_ui_panel/) — live FPS telemetry HUD & interactive native UI panel example.
- [`examples/lua_tick_input/`](examples/lua_tick_input/) — fixed-step simulation tick & live input monitor HUD example.
- [`examples/lua_world_map_hud/`](examples/lua_world_map_hud/) — world data, weather requests, map markers, and native vehicle HUD.
- [`examples/lua_realistic_vehicle_hud/`](examples/lua_realistic_vehicle_hud/) — speedometer and tachometer.
- [`examples/lua_drive_range/`](examples/lua_drive_range/) — local drive range selector and engine/transmission tuning panel for the full Steam build.
- [`examples/lua_vehicle_lifecycle/`](examples/lua_vehicle_lifecycle/) — native vehicle delivery, terrain placement, return, and entity snapshots.
- [`examples/lua_credit_manager/`](examples/lua_credit_manager/) — native local credit balance and simulation-tick writes.
- [`examples/lua_workshop_teal/`](examples/lua_workshop_teal/) — custom swatch registration for the native paint shop.
- [`examples/lua_trainer/`](examples/lua_trainer/) — integrated local gameplay Trainer, including model paint and precipitation controls.

---

Author: MasterKnack
