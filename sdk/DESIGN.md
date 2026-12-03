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
- **Planned capabilities**: `world_api`, `camera_api`, `map_api`, `native_hud_api`.
- **Reverse engineering targets**:
  - World/session time, camera transform/FOV/mode (`0x00C61690`, `0x002C3270`), and retail availability of editor command dispatch (`0x0030BD30`).
  - Map & minimap state (`player.map`, `player.minimap`, `player.grid`), terrain bounds/height query, and safe marker/waypoint rendering.
  - Native HUD widget entry points / ImGui window targets (vehicle speed/range HUD, mission note card, minimap, etc.) with fail-closed AOB.
- **Planned simple Lua API**:
  - `dt.world.time()`, `dt.world.height_at(x, z)`
  - `dt.camera.get()` (returns `{ pos, dir, fov, mode }`)
  - `dt.map.is_open()`, `dt.map.minimap_visible()`, `dt.map.bounds()`, `dt.map.set_marker(id, { x, z, label, color })`, `dt.map.remove_marker(id)`
  - `dt.hud.list()`, `dt.hud.set_visible(name, bool)`, `dt.hud.is_visible(name)`, `dt.hud.set_pos(name, opts)`, `dt.hud.extend(name, draw_fn)`, `dt.hud.replace(name, draw_fn)` — hide, reposition, extend, or replace native game HUD elements (e.g. `"vehicle_hud"`, `"mission_note"`, `"minimap"`) in 1 line of Lua.

### Phase 6 — v0.8.9: Vehicles & Jolt Physics SDK
- **Planned capabilities**: `vehicle_api`.
- **Reverse engineering targets**:
  - Machine class registry (`0x00A3AC50`) and safe `spawn` pipeline (`0x00A77150`) with lifecycle validation and rollback.
  - Safe read/write wrappers for active Jolt `VehicleController`, `Engine`, `Transmission`, speed, position, and attachments.
- **Planned simple Lua API**:
  - `dt.vehicle.list()` — active machines (`{ id, class, pos, speed, ... }`)
  - `dt.vehicle.active()` — player's current vehicle telemetry and safe runtime parameter tuning
  - `dt.vehicle.spawn(class_name, pos)` — validated spawn on the safe simulation thread point

### Phase 7 — v0.9.0: Contract Freeze & Full Modding SDK Release
- Freeze versioned API contract across all capabilities (`logging` through `vehicle_api`).
- Ship beginner-friendly "5-minute quickstart" docs, 10-line starter recipes, multi-mod examples (headless logic + HUD/Toolbar via `dt.storage` and `dt.events.emit`), complete LuaLS stubs, and E2E verification across `DirtTown-ModLoader-v0.9.0-win64.zip`, `DirtTown-ModLoader-SDK-v0.9.0.zip`, and `DirtTown-ModLoader-SDK-Examples-v0.9.0.zip`.

### Post-0.9.0 (`v0.9.x` / `v1.0+`): Native Plugin SDK & Long-Term Extensions
- **Native C/C++ Plugin DLLs (`v0.9.x`, opt-in)**: once the `v0.9.0` API surface stabilizes, expose a versioned C ABI header (`dt_plugin_api.h` — `dt_plugin_init(const DtPluginApiV1*)` / `dt_plugin_shutdown()`) so advanced mods can load external `.dll` plugins (`mods/<ModName>/plugins/*.dll`) for CPU-heavy work or hardware/network integrations. Disabled by default (`allow_native_plugins = false` in `modloader/config.toml`), flagged clearly as `[NATIVE DLL]` in CLI and **MODS**, SHA-256 verified, and wrapped in SEH fault isolation.
- **Long-term ideas (tracked in Trello *Ideas*)**: additive content addons beyond file overrides, offline `.save` inspection CLI, and ongoing AOB/IAT maintenance for future game patches and full release.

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
| `world_api` | `v0.8.8` (planned) | World time and terrain queries (`dt.world.*`) |
| `camera_api` | `v0.8.8` (planned) | Camera transform, FOV, and mode queries (`dt.camera.*`) |
| `map_api` | `v0.8.8` (planned) | Map/minimap state, bounds, and custom mod markers (`dt.map.*`) |
| `native_hud_api` | `v0.8.8` (planned) | Hide, reposition, extend, or replace native game HUD elements (`dt.hud.*`) |
| `vehicle_api` | `v0.8.9` (planned) | Runtime vehicle inspection, tuning, and safe spawning (`dt.vehicle.*`) |
