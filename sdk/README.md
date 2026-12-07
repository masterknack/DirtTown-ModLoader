# DirtTown ModLoader SDK

<!-- sdk-meta-start -->
- **SDK / ModLoader Version:** `0.8.13`
- **Verified Steam Builds (App ID `5275590`):** `27140130`, `27184849`
<!-- sdk-meta-end -->

Guides, starter templates, LuaLS autocomplete definitions, and runnable example mods for **Dirt Town** on Steam (Windows x64).

> **Keep everything in sync:** Run `python scripts/sync_sdk.py --check` (also enforced in unit tests and release builds) to verify that SDK version markers, docs, templates, examples, and LuaLS stubs stay aligned with the current ModLoader release.

---

## Release Packages

Stable releases ship two SDK archives (built from Git-tracked files under `sdk/`):

- **`DirtTown-ModLoader-SDK-vX.Y.Z.zip`** — documentation (`sdk/docs/`), architecture spec (`sdk/DESIGN.md`), LuaLS types (`sdk/lua/dt.lua`), and starter templates (`sdk/templates/`), without example mods.
- **`DirtTown-ModLoader-SDK-Examples-vX.Y.Z.zip`** — complete SDK plus all runnable examples under `sdk/examples/` (including **Dirt Town Trainer**).

---

## Documentation (`docs/`)

Every guide is evergreen and updated in place with each ModLoader release:

| Guide | Topic |
| :--- | :--- |
| [`docs/CAPABILITIES_AND_COMPATIBILITY.md`](docs/CAPABILITIES_AND_COMPATIBILITY.md) | Complete capability matrix (`dt.has`), editable fields, deferred surfaces, and `mod.toml` `[compatibility]` contract. |
| [`docs/RESOURCE_MODS.md`](docs/RESOURCE_MODS.md) | Replacing `data.pack` files (`.toml`, `.mesh`, `.png`, `.wav`), `.zip` mods, load order, and `--check-mods`. |
| [`docs/LUA_SCRIPTING.md`](docs/LUA_SCRIPTING.md) | Sandboxed Lua 5.4 scripting, `dt.on_toml` / `dt.on_resource`, `dt.storage`, Event Bus, model paint, and VS Code setup. |
| [`docs/IN_GAME_UI.md`](docs/IN_GAME_UI.md) | Native panels (`dt.ui.panel`), 33+ `ui_widgets`, dynamic heightmap images, HUD anchors, toasts, toolbar, and `dt.config` gear settings. |
| [`docs/TICK_AND_INPUT.md`](docs/TICK_AND_INPUT.md) | Fixed-timestep 60 Hz ticks (`dt.events.on_tick`), lifecycle events, timers, and native action/hotkey queries (`dt.input.*`). |
| [`docs/WORLD_MAP_HUD.md`](docs/WORLD_MAP_HUD.md) | Active map identity, terrain height queries, camera pose, weather/sky overrides, map markers, and native HUD slots. |
| [`docs/PLAYER_AND_ECONOMY.md`](docs/PLAYER_AND_ECONOMY.md) | Session roles, player snapshots, on-foot & vehicle teleport, Fly / No Clip, and credits / economy stats. |
| [`docs/VEHICLES_AND_FEATURES.md`](docs/VEHICLES_AND_FEATURES.md) | Live vehicle telemetry, drivetrain/top-speed tuning, native vehicle delivery/placement/return, entities, and reversible game features. |
| [`docs/VEHICLE_TUNING_MATRIX.md`](docs/VEHICLE_TUNING_MATRIX.md) | Model-by-model live and restart-applied vehicle tuning availability across all 16 stock configurations. |
| [`DESIGN.md`](DESIGN.md) | Architecture specification, sandbox guarantees, and roadmap to `v0.9.0`. |

---

## Starter Templates & IDE Autocomplete

| Path | Purpose |
| :--- | :--- |
| [`templates/README.md`](templates/README.md) | Step-by-step quick start for turning the templates into a working mod. |
| [`templates/mod.toml`](templates/mod.toml) | Modern mod manifest template with `[mod]` and `[compatibility]`. |
| [`templates/init.lua`](templates/init.lua) | Modern Lua 5.4 starter script (`dt.has`, `dt.on_toml`, `dt.config`, and starter UI panel). |
| [`lua/dt.lua`](lua/dt.lua) | LuaLS / EmmyLua type definitions covering every native `dt.*` API and capability. |

---

## Runnable Examples (`examples/`)

Included in `DirtTown-ModLoader-SDK-Examples-vX.Y.Z.zip`. Copy any folder (or zip it) into `Dirt Town/mods/`:

| Example | Focus | Key Capabilities |
| :--- | :--- | :--- |
| [`examples/basic_override/`](examples/basic_override/) | Full-file resource override template | Resource overrides (Dynamic Overlay & Archive Mode) |
| [`examples/lua_patch/`](examples/lua_patch/) | Conflict-free TOML patching | `toml_patch` / `toml_doc` |
| [`examples/lua_ui_panel/`](examples/lua_ui_panel/) | Native UI panel, HUD, `ui_widgets`, and gear-icon `dt.config` settings | `in_game_ui`, `frame_events`, `mod_config`, `storage` |
| [`examples/lua_tick_input/`](examples/lua_tick_input/) | 60 Hz simulation ticks and native action/axis input monitor | `tick_events`, `input_api`, `in_game_ui` |
| [`examples/lua_world_map_hud/`](examples/lua_world_map_hud/) | World telemetry, weather/sky controls, map markers, and native HUD slots | `world_api`, `map_api`, `weather_control`, `native_hud_api` |
| [`examples/lua_circle_minimap/`](examples/lua_circle_minimap/) | Frameless circular HUD minimap using captured `site_map` / `minimap` textures and gear config | `site_minimap`, `in_game_ui`, `map_api`, `native_hud_api`, `mod_config` |
| [`examples/lua_quick_switch/`](examples/lua_quick_switch/) | Farming-Simulator-style `Tab` / `Shift+Tab` vehicle cycling and switch toast HUD | `vehicle_api`, `vehicle_seat`, `input_api`, `mod_config` |
| [`examples/lua_realistic_vehicle_hud/`](examples/lua_realistic_vehicle_hud/) | Live speedometer (KM/H & MPH) and tachometer HUD | `vehicle_api`, `in_game_ui`, `hud_api` |
| [`examples/lua_vehicle_dashboard/`](examples/lua_vehicle_dashboard/) | 3-dial analog instrument cluster (RPM, speedometer + odometer/engine hours, circular fuel gauge + refuel) | `in_game_ui`, `vehicle_api`, `frame_events`, `mod_config`, `storage` |
| [`examples/lua_drive_range/`](examples/lua_drive_range/) | Live drive-range, torque, RPM, and gear-ratio tuning | `vehicle_api`, `vehicle_tuning`, `vehicle_physics` |
| [`examples/lua_vehicle_lifecycle/`](examples/lua_vehicle_lifecycle/) | Native vehicle delivery, placement, return, and entity roster | `vehicle_lifecycle`, `vehicle_placement`, `entity_api` |
| [`examples/lua_credit_manager/`](examples/lua_credit_manager/) | Local player snapshot and native credit balance controls | `player_api`, `economy_api`, `tick_events` |
| [`examples/lua_workshop_teal/`](examples/lua_workshop_teal/) | Custom swatch registration in the forward-station paint shop | `paint_shop_api` |
| [`examples/lua_trainer/`](examples/lua_trainer/) | Full reference mod (**Dirt Town Trainer 1.0.1**): dynamic heightmap teleport, Fly/No Clip, vehicle tuning/delivery/paint, economy charts, compact HUD, live HUD list, and gear settings | `in_game_ui`, `ui_widgets`, `mod_config`, + optional gameplay APIs |

---

Author: MasterKnack · See [CHANGELOG.md](../CHANGELOG.md) for per-release history.
