# DirtTown ModLoader SDK Architecture

This document defines the progressive SDK architecture from **v0.8.4** through **v0.9.0**.

## Design Principles

1. **Simple by default, powerful when needed (Progressive Disclosure)**: common mods should take 5–15 lines of clean, readable Lua with sensible defaults (e.g. `dt.toml.mul`, `dt.notify("Turbo ON!")`, `dt.storage.get/set`, anchored HUDs, `show_in = "gameplay"`), while optional tables and low-level hooks (`on_tick`, `dt.events.emit`, custom coordinates, vehicle/world APIs) unlock advanced mods without complicating basic scripts.
2. **Conflict-free composition**: multiple mods can patch different fields of the same game TOML file without replacing the whole file. Load order is deterministic: lower-priority mods run first and `#1` (highest priority) runs last so it always wins conflicts.
3. **Fail-closed safety & capability gating**: every game-engine hook checks either the exact executable hash or validated AOB byte signatures. Scripts query `dt.has("<capability>")` before using optional engine features so mods degrade cleanly across game updates.
4. **Error isolation & sandboxing**: Lua runs inside a restricted VM with no OS/filesystem/dynamic-library access, bounded memory (8 MiB), and per-call VM instruction limits. One broken mod cannot crash Dirt Town or prevent other mods from running.
5. **Zero external runtime dependencies**: Lua 5.4 and MinHook are statically linked into `dt_hook.dll`.

---

## Roadmap by Milestone

### Phase 1 — v0.8.4: Lua 5.4 Runtime & Resource Patching
- **Capabilities**: `resource_patch`, `toml_patch`, `logging`.
- **Execution point**: DIGP resource open hook (`dt_hook.dll`, Dynamic Overlay mode).
- **Mod layout**:
  ```text
  mods/MyMod/
    mod.toml
    scripts/
      init.lua
  ```
- **API surface**:
  - `dt.api_version`, `dt.overlay_mode`, `dt.mod = { id, name }`
  - `dt.has(capability) -> boolean`
  - `dt.log(msg)`, `dt.warn(msg)`, `dt.error(msg)`
  - `dt.on_resource(pattern, callback)` — exact path (`"machines/truck.toml"`) or wildcard (`"machines/*.toml"`).
  - `dt.toml.get(text, key)`, `dt.toml.set(text, key, value)`, `dt.toml.mul(text, key, factor)`, `dt.toml.add(text, key, delta)` — comment-preserving TOML patching for top-level and dotted `[section].key` paths (scalars and flat arrays such as colors/vectors).
- **Security**:
  - Active scripts are hashed (`SHA-256`) by the launcher before Steam starts, written to `modloader/.runtime/active-mods.tsv` (`SCRIPT` rows), and re-verified inside `dt_hook.dll` before loading.
  - Blocked globals: `io`, `os`, `package`, `debug`, `dofile`, `loadfile`, `load`.

### Phase 2 — v0.8.5: Pattern Scanning & In-Game UI / Frame Hooks
- **Capabilities**: `in_game_ui`, `frame_events`.
- **Resilience across game builds**:
  - PE64 `.text` AOB byte-pattern scanning (fail-closed unless exactly 1 unique match) + PE64 Import Address Table (IAT) resolution for `malloc`/`free`, in both `dt_hook.dll` and the Python pre-launch probe (`src/loader/pe_scan.py`).
  - Independent degradation: Dynamic Overlay + Lua 5.4 remain active on compatible AOB builds even if custom UI signatures change.
- **Render loop hook**:
  - Hooks `ImGui::Render()` (located via unique AOB signature) so Lua callbacks and panels execute once per frame in both menus and gameplay across D3D12/Vulkan/OpenGL.
- **API**:
  - `dt.ui.panel(id, title, draw_fn, opts)` — declarative native-styled panels & HUD widgets (`ui.header`, `ui.text`, `ui.button`, `ui.checkbox`, `ui.slider`, `ui.progress`, `ui.separator`, `ui.same_line`, `ui.spacer`), toggled globally via `Ctrl+F11` or **MODS → Diagnostics**.
  - `dt.ui.set_open(id, open)`, `dt.ui.is_open(id)`, `dt.ui.is_visible()`, `dt.ui.set_visible(bool)`.
  - `dt.events.on_frame(fn)` — per-frame callback receiving `{ dt, frame, width, height, in_menu }` with a 250k instruction cap and 3-error automatic circuit breaker.

### Phase 3 — v0.8.6: Simulation Tick, Input Layer, Lifecycle Events & Cursor/Hotkeys
- **Capabilities**: `tick_events`, `input_api` (plus in-game UI cursor mode, per-panel hotkeys/scoping, lifecycle events, timers, and standalone hotkeys).
- **Reverse-engineered engine contracts (fail-closed AOB + RIP-relative decoding)**:
  - **Fixed-timestep simulation loop**: hooks `Sim::step(Sim*)` (`0x00BA9A70`), cross-checked against its interactive gameplay callsite (`0x00268E85`) and live `g_sim_dt` (`0x0147E170`, 1/60 s). Return-address filtering restricts `on_tick` strictly to live gameplay ticks (excluding backdrop pre-sim, main menu, pause, and replay seek). Runs synchronously on the main thread with mutex-serialized Lua VM access.
  - **Native input & action layer**: hooks the per-frame `InputSnapshot` check (`0x0029AC30` at gameplay callsite `0x00267E49`), decodes the 84-entry static `ActionDesc` table (`0x014A1C20`) via RIP-relative displacement, and evaluates live bindings (`bindings.toml` / `key_layouts.toml` / `pad_layouts.toml`) across keyboard, mouse, gamepad, and sticks via `eval_binding_slot` (`0x00293290`). Automatically mutes input when unfocused, in menus/pause, when **MODS** is open, or when Dear ImGui captures keyboard/text input (`ImGuiIO +0xCA/+0xCB`).
  - **In-game UI cursor mode (`Ctrl+F12`) & per-panel hotkeys**: hooks Dirt Town's `SDL_GetWindowFlags` thunk (`0x00D3E3A0`) gated strictly by the return address of the gameplay mouse-grab focus check (`0x002702F3` → `0x002674E0`). When toggled on via `Ctrl+F12`, `dt.ui.set_cursor_mode(true)`, or a panel's `auto_cursor = true` option, clearing `SDL_WINDOW_INPUT_FOCUS` at that single callsite causes the engine itself to disable relative mouse mode, pause mouse camera-look, show the Windows cursor, and clear `ImGuiConfigFlags_NoMouse` so Lua panels are directly clickable without pausing via `Esc`.
- **API**:
  - `dt.events.on_tick(fn)` — fixed-timestep gameplay hook receiving `(dt_seconds, tick_number)` with a 250k instruction cap and 3-error automatic circuit breaker.
  - `dt.events.on(event, fn)`, `dt.events.off(id)`, `dt.events.state()` — lifecycle events (`"menu_enter"`, `"game_enter"`, `"pause_enter"`, `"pause_exit"`, `"state_change"`, `"focus_lost"`, `"focus_gained"`) and dynamic mod-isolated handle unsubscription.
  - `dt.events.after(sec, fn, opts)`, `dt.events.every(sec, fn, opts)`, `dt.time.now()`, `dt.time.sim()` — real-time and simulation-time timers and clocks.
  - `dt.input.is_down(action)`, `dt.input.just_pressed(action)`, `dt.input.axis(action)`, `dt.input.is_captured()`, `dt.input.on_hotkey(combo, fn, opts)`, `dt.input.off_hotkey(id)`.
  - `dt.ui.is_cursor_mode()`, `dt.ui.set_cursor_mode(enabled)` — read/toggle in-game UI cursor mode.
  - `dt.ui.panel(..., { show_in = "gameplay"|"menu"|"all", hotkey = "F9", auto_cursor = true })` — context-scoped panels (default `"gameplay"` so Main Menu stays clean), per-panel toggle shortcuts, and automatic cursor lock/unlock lifecycle.

### Phase 4 — v0.8.7: Mod Ecosystem, Persistence, Simple HUD & Preflight Validation
- **Capabilities**: `storage`, `hud_api`.
- **Goal**: give both beginner and advanced mod authors a rock-solid application layer with zero risky new engine hooks:
  - **Sandboxed per-mod persistence (`dt.storage`)**: `dt.storage.get(key, default)`, `dt.storage.set(key, value)`, `dt.storage.delete(key)`, `dt.storage.clear()`, and `dt.storage.save()` (auto-saved with 0.5s debounce + shutdown flush to `modloader/mod-data/<mod_id>.json`, 64 KiB cap, max depth 8, safe JSON types only) so settings survive restarts.
  - **Inter-mod Custom Event Bus (`dt.events.emit`)**: decoupled messaging (`dt.events.emit("mymod:event", payload)` + `dt.events.on("mymod:event", fn)`) separating headless logic mods from optional UI panels/toolbars, with deep-copied JSON-safe payloads and recursion cap (8).
  - **Simple HUD API & Notifications (`dt.notify`, `anchor`)**:
    - Screen-edge anchoring (`anchor = "top_left" | "top_center" | "top_right" | "bottom_left" | "bottom_center" | "bottom_right"` with optional `offset_x`/`offset_y`) so HUD widgets work cleanly on every resolution and UI scale without pixel math.
    - One-line native-styled toast notifications: `dt.notify(text [, kind, seconds])` / `dt.ui.notify(...)` with queue (max 6) and per-mod rate limiting (usable by headless mods too).
  - **Opt-in Mod Toolbar**: a compact bottom-center in-game toolbar that stays **completely hidden when empty**, allowing mods to explicitly register a button entry via `toolbar = true | "LABEL" | { label = "LABEL" }` on `dt.ui.panel(...)` or standalone `dt.ui.toolbar_button(...)` / `dt.ui.remove_toolbar_button(...)`.
  - **Data-driven preflight TOML validator (`src/loader/toml_validator.py`)**: compares mod `.toml` overrides against their vanilla counterparts in `data.pack`, blocking syntax errors, non-finite floats (`NaN`/`Inf`), and type mismatches before launch, and warning with `did you mean ...?` typo suggestions for unknown keys in overrides and `mod.toml`.
  - **Direct `.zip` mod loading**: players can drop mod `.zip` archives straight into `mods/` alongside folders, with Zip-Slip/symlink/zip-bomb validation and a verified runtime staging root under `modloader/.runtime/zip-mods/` (`@zip/` containment + SHA-256 verification in `dt_hook.dll`).

### Phase 5 — v0.8.8: World, Camera, Map / Minimap & Native HUD Editing
- **Development capabilities**: `toml_doc`, `world_api`, `camera_api`, `map_api`, `native_hud_api`.
- Simulation snapshots come from the gameplay tick. Terrain reads are scoped to the live simulation thread. World time, weather, map identity/bounds, and native HUD drawing depend on a verified executable layout.
- **Reverse engineering completed**:
  - World/session time, weather, terrain heightmap, camera transform/FOV/mode, active site identity (`Sim + 0x3B70` correlated with `sites/<id>/<id>.toml` in `resource_open`), and native HUD / map hooks with fail-closed AOB.
  - Confirmed `0x0030BD30` (editor command dispatcher) is reachable only from the editor loop (`0x002EE220`) and not from live gameplay (`0x00264540`); `v0.8.9` feature toggles will target verified reversible `Sim` state directly.
  - Confirmed real networking transport exists in the binary (`SteamNetworkingSockets v012`, `SteamMatchmaking v009`, `0x005DF6E0`, `data/net.toml`); discovery-only in `v0.8.8` (no `dt.net.*` or physics-sync claims).
- **Implemented Lua API (`v0.8.8`)**:
  - `dt.on_toml(pattern, function(doc, path) ... end)` and lazy `ctx.text` + `ctx.toml` / `ctx.size` on `dt.on_resource` — zero-copy native TOML patching outside the 8 MiB Lua VM heap (handles >4 MiB site files cleanly) plus actionable OOM diagnostics.
  - `dt.world.time()`, `dt.world.weather()`, `dt.world.height_at(x, z)`
  - `dt.camera.get()` (returns `{ pos, dir, fov, yaw, pitch, roll, near, mode }`)
  - `dt.map.current()` (`{ id, name, resource?, bounds?, loaded }` or `nil`), `dt.map.is_open()`, `dt.map.minimap_visible()`, `dt.map.bounds()`, `dt.map.set_marker(id, { x, z, label, color })`, `dt.map.remove_marker(id)`, `dt.map.clear_markers()`, plus reserved lifecycle events `map_loaded`, `map_unloading`, `map_unloaded`.
  - `dt.hud.list()`, `dt.hud.set_visible(name, bool)`, `dt.hud.is_visible(name)`, `dt.hud.set_pos(name, opts)`, `dt.hud.extend(name, draw_fn)`, `dt.hud.replace(name, draw_fn)`, `dt.hud.clear(name?)`.
- See the [API guide](docs/WORLD_MAP_HUD.md) and [example mod](examples/lua_world_map_hud/) for contracts and gameplay entry points.

### Phase 6 — v0.8.9: Full Steam Port, Vehicles & Jolt Physics SDK
- **Release target**: full Dirt Town on Steam (Windows x64, App ID `5275590`, build `27140130`). Dynamic Overlay, ZIP and Lua mods, native MODS, simulation, map identity, minimap, and vehicle HUD are integrated on this build.
- **Vehicle inspection**: `dt.vehicle.list()`, `active()`, `get(id)`, and `count()` report the current machine snapshots and active-seat telemetry.
- **Full Steam build `27140130`**: `dt.vehicle.set(id, "range", value)` changes the local drive range until the seat changes or the override clears. The native action sampler adds `input_api` support for this build.
- **Machine lifecycle**: `dt.vehicle.spawn(class_name, placement?)` and `dt.vehicle.remove(id)` queue native placement and returns. Results are available through `dt.vehicle.result(request)`. Placement can use the native delivery point, a point 6 m ahead of the player, or an X/Z location on the active site. Return validation checks mod ownership, the current slot, and attachments. Delivery also checks the engine's selection for the class.
- **Read-only shared roster**: `dt.entity.list()`, `get(id)`, and `count()` expose entities from the machine registry. Removal invalidates the entity ID and map unload clears the session roster.
- **Reversible features**: `dt.game.features()`, `feature(id)`, and `set_feature_enabled(id, enabled, scope)` expose an allowlist of session-scoped game mechanics. Their original state is restored when overrides clear.
- **Local engine and transmission tuning**: `dt.vehicle.set(id, property, value)` supports `engine_torque`, `engine_max_rpm` and `gear_ratio_scale` for active vehicles using the supported wheel-drive solver. That solver consumes per-step settings and supplies forces to Jolt. `dt.vehicle.active().physics` reports baseline and applied values.

## Full-Game API Coverage and Target

The target build for this assessment is the installed Steam executable `0.1.0-32f1c090b71d`, build `27140130`, App ID `5275590` (SHA-256 `2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee`). Its current `data.pack` contains 752 resources. Resource families include 104 machine files, 29 site/map files, 80 UI files, 71 terrain brushes, 35 avatar files, 11 props, 356 sounds, language data, and top-level controls, world, shop, race, achievements, loadout, and network configuration. These counts establish what data domains exist; they do not prove that every file is extensible or that a native runtime API exists for it.

| Game domain | Available to Lua in v0.8.9 | Coverage boundary |
| :--- | :--- | :--- |
| Mod loading and game resources | `dt.on_resource`, `dt.on_toml`, `dt.toml.*`, direct folder/ZIP mods | Replaces or transforms a resource when the game opens it. It is not hot reload, arbitrary asset registration, or proof that every edited field changes gameplay. |
| Runtime, events, and controls | `dt.events.*`, `dt.time.*`, `dt.input.*`, `dt.storage.*`, `dt.events.emit` | Fixed-step and frame callbacks, lifecycle, player-configured action reads, mod messaging, and isolated persistence. There is no general game-command injection API. |
| World and map | `dt.world.time/weather/height_at`, `dt.map.current/bounds/is_open/minimap_visible`, map markers | Current site identity and selected terrain/environment reads are exposed. Arbitrary terrain sculpting, water/material simulation control, and general world-object access are not. |
| Camera and native UI | `dt.camera.get`, `dt.ui.*`, `dt.hud.*`, `dt.notify` | Camera is read-only. Lua panels are separate mod UI. Native HUD editing is limited to resolved game slots; it is not a general menu/page/widget replacement API. |
| Weather, sky, and game switches | `dt.world.set_weather/clear_weather`, `dt.world.set_env/clear_env`, `dt.game.*` | Session-scoped, allowlisted, reversible changes only. This does not grant campaign unlocks, achievement edits, arbitrary editor commands, or permanent save changes. |
| Vehicles and machine roster | `dt.vehicle.*`, `dt.entity.*` | Snapshots, active-seat telemetry, allowlisted local drivetrain changes, native delivery/placement, and safe removal of mod-owned vehicles. The entity roster is machine-focused; it is not a universal entity/component API. Jolt is reached through the game's verified wheel-drive path, not exposed as raw physics objects. |
| Gameplay data domains | Resource overrides can edit supported data files such as machines, sites, controls, shop, race, and mission data | There are no general Lua APIs yet for player state/position, jobs/contracts/economy, cargo/materials, attachments, construction, or save-game mutation. Data presence alone does not establish a safe extension point. |
| Multiplayer | Game binary contains Steam matchmaking/network transport and network configuration | No `dt.net.*` API is implemented. No supported host/client mod-message contract, authority model, compatibility handshake, or replicated entity/physics API has been established. |

The product goal is to make the full game's meaningful systems observable and safely extendable from Lua, rather than exposing arbitrary pointers or unrestricted memory writes. A domain becomes an SDK feature only when its user-facing entry point, supported build, data contract, thread/lifecycle rules, failure behavior, rollback, `dt.has` capability, stubs, guide, example, and verification path are all defined. Read APIs should generally precede mutations; mutations should be validated, scoped, ownership-aware, and reversible wherever the game permits.

### Highest-Value API Gaps

1. **Player and session context:** a stable `dt.player` snapshot for on-foot position/orientation, current interaction/seat, and lifecycle transitions. The current entity snapshot can identify the walker as `kind = "player"` and expose its transform; what is missing is a dedicated player contract for movement mode, interaction target, and consistent on-foot versus seated state.
2. **World interaction:** audited terrain/material/water reads and then narrowly scoped actions for the game's core earthmoving loop. Terrain mutation needs explicit cell/material bounds, simulation-thread execution, save behavior, and rollback semantics before it is exposed.
3. **Machines and attachments:** classify entities and attachment relationships, expose supported machine state (cargo, damage/condition, fuel where present), and provide native actions through validated requests. Do not equate the current machine roster or vehicle spawner with a full ECS.
4. **Gameplay systems:** read-only mission/job, contract, shop, and progression context first. Any mutation must distinguish session sandbox changes from campaign/save changes and must not silently alter achievements or player progression.
5. **UI extension points:** extend the current mod panel and verified native HUD slots with stable game/menu lifecycle context. Native menu injection remains gated on discovering and testing the actual click/dispatch contract.
6. **Multiplayer:** investigate Steam session lifecycle and message dispatch, then define host/client roles, mod compatibility, size/rate limits, and authority. Ship only after a real two-process host/client test; never imply physics synchronization from transport presence alone.
7. **Additive content:** machine/site/asset registries may be data-driven, but arbitrary registration is unproven. Keep the v0.8.12 general addon-content experiment conditional on validated registries and end-to-end in-game consumers.

### Phase 7 — v0.8.10: SDK Coverage, Player Context, Economy & Conditional Additive Content
- `v0.8.10-dev1` adds `dt.player.current()` for the local walker or occupied machine and `dt.economy` for native credits. Balance writes run on the gameplay tick in local sessions and can persist through normal game saves. See [Player and Economy](docs/PLAYER_AND_ECONOMY.md).
- `v0.8.10-dev2` adds six native HUD control slots on the full Steam build and `dt.hud.windows()` to observe selected native windows that actually rendered in the last frame.
- `v0.8.10-dev3` adds the tool belt and debug dump HUD panel, per-slot hook diagnostics, and direct visibility controls for the belt, balance and debug panel in the World & HUD example.
- `v0.8.10-dev4` fixes installation of the balance slot. MinHook decodes only the instructions it relocates, then jumps back to the original AVX instruction.
- `v0.8.10-dev5` adds the experimental [Workshop Teal](examples/lua_workshop_teal/) resource-patching example. A live session confirmed the patch reached `paints.toml`. The forward station paint shop still displayed the same 24 stock swatches.
- `v0.8.10-dev6` adds a build-gated paint shop hook that extends the existing native swatch grid by one row. The updated Workshop Teal ZIP registers a color through `dt.paint.add` during initialization. Verify positioning, selection, paint purchase and persistence in the real shop before promoting the capability.
- `v0.8.10-dev6` adds the MODS issue preview and GitHub draft handoff, plus the opt-in GitHub Releases updater. Check both player-facing entry points in a packaged installation before the stable release.
- Before the stable release, verify player and balance behavior across save reloads, seat changes and map transitions. Interaction targets, shop transactions and mission APIs remain open.
- Verify whether game registries support adding an entry. Ship one end-to-end addon content type only if a real extensible registry is confirmed; otherwise record the blocker and defer it.
- On Steam build `27140130`, the forward station paint shop draws 24 RGB entries from a fixed executable table. Adding a `[[paint]]` record in `paints.toml` leaves that palette unchanged. A paint-shop addon needs a separately validated native extension point and a save/load test. ZIP resources outside the original archive still need their own registration path.
- Connect ZIP addon install, manifest/ID/dependency/conflict validation, registration, in-game discoverability/use, and safe disable/removal. Test rollback and save compatibility. This is a bounded vertical slice, not a promise of arbitrary new machines or assets.

### Phase 8 — v0.8.11: Trainer, SDK Audit & Conditional Network API
See [Capabilities & Compatibility](docs/CAPABILITIES_AND_COMPATIBILITY.md) for the live capability matrix, editable-fields contract, and `[compatibility]` manifest rules.
- `v0.8.11-dev1` adds the [Dirt Town Trainer](examples/lua_trainer/) example. It combines the existing player, map, economy, weather, vehicle, and HUD APIs in one local gameplay panel. Optional controls follow the current build capabilities. This milestone adds no new native API.
- `v0.8.11-dev2` connects the existing vehicle lifecycle and native HUD feature APIs to the Trainer and documents the [current player and vehicle field contract](docs/PLAYER_AND_ECONOMY.md#player-and-vehicle-field-audit). In-game placement, return and HUD restoration require manual verification.
- `v0.8.11-dev3` adds Trainer controls for sun time, all 12 classes accepted by the delivery API, and model-wide configuration for 16 machines and variants using the existing TOML and storage APIs. The setup applies on restart. Live adjustments continue to use the verified native drive range and wheel-drive interfaces. In-game verification is pending.
- `v0.8.11-dev4` adds verified-build SDK interfaces for the native vehicle catalogue, local on-foot relocation, session mode and live tractive force and power. The Trainer combines tuning in **Vehicle** and uses the catalogue to show registered models. The launcher reports optional capabilities detected in the executable. In-game acceptance remains pending.
- `v0.8.11-dev5` exposes the optional host or client role in the read-only session snapshot and explains delivery availability in the Trainer.
- `v0.8.11-dev6` fixes native owner assignment for locally placed vehicles. Game saves can restore the vehicle. The mod's return authority stays scoped to the current map session.
- `v0.8.11-dev7` adds obstruction details to relocation, nearby safe-position retries in the Trainer, scoped HUD restoration, independent temperature control, and experimental pick-up hood painting.
- `v0.8.11-dev8` expands [model paint](docs/LUA_SCRIPTING.md#experimental-live-model-palette) to 43 stock areas with a discoverable catalogue and optional player-profile storage. The Trainer also exposes rain and snow intensity through the [existing weather API](docs/WORLD_MAP_HUD.md). In-game checks for the expanded palette, profile reload and intensity controls are pending.
- Audit discovered player and vehicle fields by units, bounds, thread, lifetime and save behavior. Expose writes through validated engine operations. Use the Trainer to verify the user-facing result and rollback where supported.
- The binary contains Steam transport and matchmaking, but that is not yet a mod API. Confirm transport and lobby lifecycle, peer identity/roles, host authority, protocol compatibility, and a message path before designing `dt.net.*`.
- If supported, expose bounded, validated mod messages and session/peer lifecycle through Lua; gameplay mutations remain host-authoritative and allowlisted.
- Verify with a real host and client. If there is no safe integration point or testable authority model, leave `net_api` deferred and do not imply physics or object replication.

#### Conditional experiment: general addon content
- Target the `v0.8.12` milestone, after the v0.8.11 network feasibility work and alongside SDK stabilization. The goal is to investigate a reusable way for addons to add new game content, not only override existing resources.
- Map the content types and game registries that can be extended (for example paints, vehicles/machines, attachments, tools, sites/maps, and shop/catalog entries). Determine which share a common registration/resource-loading path and which need separate support; do not promise every type before investigation.
- Trace a complete addon path from ZIP installation and manifest/dependency/conflict validation through asset loading, registration, in-game discovery and use, to safe disable/removal. Verify save compatibility and rollback. Treat the v0.8.10 paint-shop extension as a research lead, not proof that other registries are extensible.
- Use one minimal new content type as the vertical-slice proof (a new vehicle/machine is a candidate, not the entire scope). Check registry ownership and initialization, asset/config requirements, runtime behavior, save behavior, and cleanup. Keep hooks build-gated and fail-closed.
- Acceptance: document supported and unsupported content types and their contracts; demonstrate at least one genuinely additive addon end to end; ensure disabling/removing it does not corrupt saves or vanilla resources. If no reusable safe path exists, ship only clearly scoped per-type support or record the blocker and defer it rather than claiming arbitrary addon support.

### Phase 9 — v0.8.12: SDK Stabilization & API Freeze Preparation
- `v0.8.12-dev1` uses existing SDK capabilities to add Trainer teleport undo, site-scoped waypoint storage, a compact telemetry HUD, separate live/restart tuning views, and restart-applied Bandvagn paint.
- `v0.8.12-dev2` ports Dynamic Overlay, native MODS, and all verified SDK hooks to Steam public build `27184849` (App ID `5275590`, SHA-256 `7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140`) via per-build hook profiles while preserving fail-closed gating for build `27140130` (`2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee`) and unknown binaries.
- `v0.8.12-dev2` adds live per-vehicle top-speed tuning (`vehicle_top_speed` capability, `dt.vehicle.set(id, "top_speed", value)` within 50–150% of `stock_top_speed`) on verified build `27184849` for supported wheel and traction drives, using a per-step instance-local shadow copy without mutating shared model definitions, and integrates live top-speed control plus read-only session stats into [Dirt Town Trainer](examples/lua_trainer/).
- `v0.8.12-dev3` expands the native Dirt Town paper-style UI widget API (`ui_widgets` capability, `dt.ui.screen_size()`, draggable sliders, tabs, combo dropdowns, presets, toggles, key-value rows, badges, callout banners, collapsible sections, scrollable regions, color swatch & picker) across all verified builds and upgrades [Dirt Town Trainer](examples/lua_trainer/) to use these controls.
- `v0.8.12-dev4` fixes the Steam build `27184849` `site_name_off` (`0x5AB0`) map resolution offset and adds diagnostic `map_api` logs.
- `v0.8.12-dev5` fixes build `27184849` 2D machine relocation (`0x00ED9010`), adds vehicle and player-with-vehicle teleport (`vehicle_teleport`, `dt.vehicle.teleport`, `dt.player.teleport` seated support), adds verified on-foot Fly / No Clip (`player_fly`, `dt.player.fly` / `dt.player.set_fly` with automatic Jolt body restoration and safe ground snap), adds read-only `dt.economy.stats()` (`starting_balance`, `total_sales`, `recovery_paid`, `net_change`), adds `ui.tooltip` / `ui.is_hovered` under `ui_widgets`, and upgrades [Dirt Town Trainer](examples/lua_trainer/) with vehicle-aware teleport, Fly / No Clip, machine roster with distances, waypoint distances, bulk tuning reset, economy session stats, and customizable compact HUD.
- `v0.8.12-dev6` completes the native `ui_widgets` library across all verified builds with scrollable `ui.listbox`, `ui.multi_select`, auto-scrolling `ui.combo`, `ui.selectable`, `ui.segmented`, `ui.drag_number`, `ui.input_text`, `ui.keybind`, interactive `ui.table`, `ui.begin_card` / `ui.end_card`, multi-column `ui.begin_columns` / `ui.next_column` / `ui.end_columns`, dynamic `ui.plot_lines` / `ui.plot_bars` telemetry charts, interactive 2D `ui.canvas` vector drawing, and procedural `ui.pixel_image` heightmap/heatmap rendering; upgrades [Dirt Town Trainer](examples/lua_trainer/) (`0.9.0`) with an interactive click-to-teleport site radar + live terrain heightmap preview, live speed/RPM telemetry graph, ListBox selectors for Delivery/Paint/Vehicles, searchable paint parts, multi-select HUD slots, and Fly/Undo keybind pickers.
- `v0.8.12-dev7` completes pre-freeze SDK readiness: adds framed `ui.begin_tab_view` / `ui.end_tab_view` (with per-tab badges), searchable `ui.combobox`, single-line/multiline `ui.text_box`, and retained C++ RGBA32 dynamic images (`dt.ui.create_image` / `dt.ui.get_image`, `:clear`, `:set_pixel`, `:fill_rect`, `:draw_line`, `:draw_circle`, C++-accelerated `:blit_heightmap`, `:size`, `:destroy`, and interactive `ui.image` with vector overlays); rebuilds [Dirt Town Trainer](examples/lua_trainer/) (`1.0.0`) completely around the new UI API (TabView, cards, multi-column layouts, searchable ComboBoxes, waypoint notes, and live hillshaded click-to-teleport dynamic terrain map); and implements optional `mod.toml` `[compatibility]` manifest validation (`min_loader_version`, `max_loader_version`, `required_capabilities`, informational `tested_game_builds`) with legacy-safe non-blocking warnings.
- `v0.8.12-dev8` adds the game-build compatibility layer (`src/loader/compat.py`, `--diagnose-build`, `scripts/port_game_build.py`, fail-closed external `modloader/compat/<sha256>.json` UI profiles), refreshes clean `data.pack` baselines automatically on Steam game updates (without nagging warnings when no recovery artifacts exist), adds pre-launch automatic ModLoader updates with a live **Auto-Update** toggle in the MODS panel, introduces the declarative Mod Config SDK API (`mod_config`, `dt.config.register/get/set/all/reset/on_change`) with a native gear **config** button on compatible mod cards (wired into Dirt Town Trainer `1.0.0`), and injects a native **MODS** button into the in-game **ESC** pause menu (`esc card`).
- Additive content currently has a verified build-gated paint-shop registration path via `dt.paint.add`. Delivery catalogue entries can expose existing stock classes. New model, attachment, map and asset registries remain experimental until registration, discovery, save/load and disable behavior can be verified.
- Reconcile runtime capabilities, `dt.has(...)`, LuaLS stubs, docs, and examples; define errors, lifecycle, thread rules, permissions, and compatibility for each API.
- Verify unload/rollback, map transitions, malformed inputs, unknown builds, VM memory limits, and end-to-end examples. Freeze the contract only for implemented and verified capabilities.

### Phase 10 — v0.9.0: Contract Freeze & Full Modding SDK Release
- Freeze the versioned API contract after v0.8.12 stabilization. Mark unimplemented capabilities explicitly unsupported/deferred; API freeze does not imply feature readiness.
- Include map context, verified vehicle/entity APIs, reversible allowlisted feature toggles, and the additive-content vertical slice only to the extent they pass their acceptance criteria.
- Include `dt.net.*` only if transport and host/client behavior pass the gated E2E test; otherwise document it as unsupported/deferred and make no synchronization claims.
- Ship beginner-friendly "5-minute quickstart" docs, 10-line starter recipes, multi-mod examples (headless logic + HUD/Toolbar via `dt.storage` and `dt.events.emit`), complete LuaLS stubs, and E2E verification across `DirtTown-ModLoader-v0.9.0-win64.zip`, `DirtTown-ModLoader-SDK-v0.9.0.zip`, and `DirtTown-ModLoader-SDK-Examples-v0.9.0.zip`.

### Post-0.9.0 (`v0.9.x` / `v1.0+`): Native Plugin SDK & Long-Term Extensions
- **Native C/C++ Plugin DLLs (`v0.9.x`, opt-in)**: once the `v0.9.0` API surface stabilizes, expose a versioned C ABI header (`dt_plugin_api.h` — `dt_plugin_init(const DtPluginApiV1*)` / `dt_plugin_shutdown()`) so advanced mods can load external `.dll` plugins (`mods/<ModName>/plugins/*.dll`) for CPU-heavy work or hardware/network integrations. Disabled by default (`allow_native_plugins = false` in `modloader/config.toml`), flagged clearly as `[NATIVE DLL]` in CLI and **MODS**, SHA-256 verified, and wrapped in SEH fault isolation.
- **Long-term ideas (tracked in Trello *Ideas*)**: generalized content/addon support beyond the v0.8.10 slice, offline `.save` inspection CLI, and ongoing AOB/IAT maintenance for future game patches and full release.

---

## Capability Table

| Capability | Introduced | Description |
| :--- | :--- | :--- |
| `logging` | `v0.8.4` | `dt.log`, `dt.warn`, `dt.error` attributed to the calling mod |
| `resource_patch` | `v0.8.4` | `dt.on_resource(pattern, fn)` byte/text patching in Dynamic Overlay |
| `toml_patch` | `v0.8.4` | `dt.toml.get / set / mul / add` comment-preserving TOML patching |
| `in_game_ui` | `v0.8.5` | Native Dear ImGui panels, HUD widgets, hotkeys, `show_in`, and cursor mode |
| `frame_events` | `v0.8.5` | `dt.events.on_frame(frame)`, lifecycle events, timers, and `dt.time.*` |
| `tick_events` | `v0.8.6` | `dt.events.on_tick(dt, tick)` on live fixed-timestep gameplay ticks |
| `input_api` | `v0.8.6` | `dt.input.is_down / just_pressed / axis / is_captured` and standalone `on_hotkey` |
| `storage` | `v0.8.7` | Sandboxed per-mod JSON persistence (`dt.storage.get / set`) |
| `hud_api` | `v0.8.7` | Anchored HUD helpers, `dt.notify(...)` toasts, and opt-in Mod Toolbar |
| `world_api` | `v0.8.8` | World time, weather, terrain queries (`dt.world.*`), and active map identity (`dt.map.current()`) |
| `camera_api` | `v0.8.8` | Camera transform, FOV, and mode queries (`dt.camera.*`) |
| `map_api` | `v0.8.8` | Map/minimap state, bounds, and custom mod markers (`dt.map.*`) |
| `native_hud_api` | `v0.8.8` | Hide, reposition, extend, or replace resolved native game HUD elements (`dt.hud.*`) |
| `native_hud_windows` | `v0.8.10-dev2` | Report which tracked native windows were drawn in the last frame via `dt.hud.windows()`. |
| `toml_doc` | `v0.8.8` | Zero-copy native TOML patching (`dt.on_toml` / `ctx.toml`) outside the 8 MiB Lua VM heap |
| `vehicle_api` | `v0.8.9` | Live vehicle snapshots and active-seat speed, engine RPM, and available drive-range telemetry (`dt.vehicle.*`). |
| `vehicle_tuning` | `v0.8.9` | Reversible local drive range selection with `dt.vehicle.set` on full Steam build `27140130`. |
| `vehicle_physics` | `v0.8.9` | Reversible local engine and gear-ratio tuning for supported wheel-driven vehicles on full Steam build `27140130`. |
| `vehicle_traction` | `v0.8.11-dev4` | Reversible tractive force and power through the native force limiter on full Steam build `27140130`. |
| `vehicle_spawn_catalog` | `v0.8.11-dev4` | Read registered delivery and placement classes in the active local game. |
| `player_teleport` | `v0.8.11-dev4` | Native on-foot relocation with terrain validation on a local gameplay tick. |
| `game_session` | `v0.8.11-dev4` | Read-only gameplay session classification on full Steam build `27140130`. An optional multiplayer role is available from `v0.8.11-dev5`. |
| `vehicle_lifecycle` | `v0.8.9` | Native delivery and return of mod-owned vehicles in local sessions on full Steam build `27140130`. |
| `vehicle_placement` | `v0.8.9` | Native placement and exact-slot return on full Steam build `27140130`. Placements from dev6 onward register native local-player ownership for normal saves. |
| `entity_api` | `v0.8.9` | Read-only machine roster with invalidating entity IDs on full Steam build `27140130`. |
| `game_features` | `v0.8.9` | Allowlisted reversible session feature toggles (`dt.game.features / feature / set_feature_enabled / clear_feature`) |
| `weather_control` | `v0.8.9` | Reversible live session weather control (`dt.world.set_weather`, `dt.world.clear_weather`). Supported on Steam build `27140130`. |
| `env_control` | `v0.8.9` | Reversible live sky/sun/cloud/night environment control (`dt.world.env`, `dt.world.set_env`, `dt.world.clear_env`). Supported on Steam build `27140130`. |
| `player_api` | `v0.8.10-dev1` | Local walker or occupied machine snapshot through `dt.player.current`. |
| `economy_api` | `v0.8.10-dev1` | Read and change native credits in local gameplay through `dt.economy`. |
| `paint_shop_api` | `v0.8.10-dev6` | Register a swatch during script initialization on Steam build `27140130`. Colors appear in a shared extra row during local gameplay. |
| `vehicle_model_paint` | `v0.8.11-dev7` | Set colors in the active local model palette on Steam build `27140130`. Dev8 adds `dt.paint.model_parts()` and expands the stock catalogue. |
| `vehicle_model_paint_profile` | `v0.8.11-dev8` | Optionally update the local player profile shared across worlds. The game writes it during normal play. A site's own color takes precedence on load. |
| `net_api` | Deferred | No mod-facing network API; Steam transport discovery does not establish a safe message or replication contract. |
