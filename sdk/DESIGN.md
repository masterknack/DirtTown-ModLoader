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
- **Implemented Lua API (`v0.8.8-dev2`)**:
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

### Phase 7 — v0.8.10: Additive Content Vertical Slice
- Verify whether the game registries support adding a new entry. Ship one end-to-end addon content type only if a real extensible registry is confirmed; otherwise record the blocker and mark the capability deferred.
- Connect ZIP addon install, manifest/ID/dependency/conflict validation, registration, in-game discoverability/use, and safe disable/removal. Test rollback and save compatibility. This is a bounded vertical slice, not a promise of arbitrary new machines or assets.

### Phase 8 — v0.8.11: Network API MVP (Gated on Game Support)
- Confirm transport, session lifecycle, peer identity/roles, host authority, protocol compatibility, and supported message path before designing `dt.net.*`.
- If supported, expose bounded, validated mod messages and session/peer lifecycle through Lua; gameplay mutations remain host-authoritative and allowlisted.
- Verify with a real host and client. If the game has no safe transport integration point, mark `net_api` unsupported/deferred; do not imply physics or object replication.

### Phase 9 — v0.8.12: SDK Stabilization & API Freeze Preparation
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
| `world_api` | `v0.8.8-dev1` | World time, weather, terrain queries (`dt.world.*`), and active map identity (`dt.map.current()`) |
| `camera_api` | `v0.8.8-dev1` | Camera transform, FOV, and mode queries (`dt.camera.*`) |
| `map_api` | `v0.8.8-dev1` | Map/minimap state, bounds, and custom mod markers (`dt.map.*`) |
| `native_hud_api` | `v0.8.8-dev1` | Hide, reposition, extend, or replace native game HUD elements (`dt.hud.*`) |
| `toml_doc` | `v0.8.8-dev2` | Zero-copy native TOML patching (`dt.on_toml` / `ctx.toml`) outside the 8 MiB Lua VM heap |
| `vehicle_api` | `v0.8.9` | Live vehicle snapshots and active-seat speed, engine RPM, and available drive-range telemetry (`dt.vehicle.*`). |
| `vehicle_tuning` | `v0.8.9` | Reversible local drive range selection with `dt.vehicle.set` on full Steam build `27140130`. |
| `vehicle_physics` | `v0.8.9` | Reversible local engine and gear-ratio tuning for supported wheel-driven vehicles on full Steam build `27140130`. |
| `vehicle_lifecycle` | `v0.8.9` | Native delivery and return of mod-owned vehicles in local sessions on full Steam build `27140130`. |
| `vehicle_placement` | `v0.8.9` | Native placement ahead of the player or at map coordinates, with exact-slot return on full Steam build `27140130`. |
| `entity_api` | `v0.8.9` | Read-only machine roster with invalidating entity IDs on full Steam build `27140130`. |
| `game_features` | `v0.8.9` | Allowlisted reversible session feature toggles (`dt.game.features / feature / set_feature_enabled / clear_feature`) |
| `weather_control` | `v0.8.9` | Reversible live session weather control (`dt.world.set_weather`, `dt.world.clear_weather`). Supported on Steam build `27140130`. |
| `env_control` | `v0.8.9` | Reversible live sky/sun/cloud/night environment control (`dt.world.env`, `dt.world.set_env`, `dt.world.clear_env`). Supported on Steam build `27140130`. |
