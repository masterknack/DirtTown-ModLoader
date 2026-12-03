# DirtTown ModLoader SDK Architecture

This document defines the progressive SDK architecture from **v0.8.4** through **v0.9.0**.

## Design Principles

1. **Modder-friendly ergonomics**: mods express intent through small, readable Lua 5.4 scripts (`dt.on_resource`, `dt.toml.*`, and later `dt.ui.*`, `dt.events.*`, `dt.vehicle.*`) instead of raw memory patches.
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

### Phase 3 — v0.8.6 (In Development — `0.8.6-dev5`): Simulation Tick, Input Layer, Lifecycle Events & Cursor/Hotkeys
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

### Phase 4 — v0.9.0: Gameplay, Vehicles & World SDK
- **Planned capabilities**: `vehicle_api`, `world_api`, `camera_api`.
- **Planned UI & Scripting enhancements (tracked in Trello *Ideas*)**:
  - **Opt-in Mod Toolbar**: a compact ModLoader toolbar that stays **completely hidden when empty**, allowing mods to explicitly register an icon/button entry (e.g. `dt.ui.toolbar_button(...)`) to open or toggle their panel/tool without forcing every panel to appear in it.
  - **Sandboxed Per-Mod Persistence (`dt.storage`)**: safe key/value persistence scoped strictly to `modloader/mod-data/<mod_id>.json` with size limits so mod settings survive restarts.
  - **Inter-Mod Custom Event Bus (`dt.events.emit`)**: decoupled mod-to-mod messaging (`dt.events.emit("mymod:...", payload)`) separating headless logic mods from optional UI panels/toolbars.
- **Reverse engineering targets**:
  - Machine class registry & safe spawn pipeline (validating lifecycle and rollback).
  - Read/write wrappers for active Jolt `VehicleController` / engine / transmission state.
  - Editor / mission / world command dispatcher contracts.
- **Planned API**:
  - `dt.vehicle.list()`, `dt.vehicle.active()`, `dt.vehicle.spawn(class_name, pos)`
  - `dt.world.time()`, `dt.world.camera()`, `dt.world.notify(text)`
  - Full versioned SDK release (`DirtTown-ModLoader-SDK-v0.9.0.zip`) with LuaLS type stubs and multi-mod examples.

---

## Capability Table

| Capability | Introduced | Description |
| :--- | :--- | :--- |
| `logging` | `v0.8.4` | `dt.log`, `dt.warn`, `dt.error` attributed to the calling mod |
| `resource_patch` | `v0.8.4` | `dt.on_resource(pattern, fn)` byte/text patching in Dynamic Overlay |
| `toml_patch` | `v0.8.4` | `dt.toml.get / set / mul / add` comment-preserving TOML patching |
| `in_game_ui` | `v0.8.5` | Native Dear ImGui panels and HUD widgets in menus and gameplay |
| `frame_events` | `v0.8.5` | `dt.events.on_frame(frame)` on the render thread |
| `tick_events` | `v0.8.6` | `dt.events.on_tick(dt, tick)` on live fixed-timestep gameplay ticks |
| `input_api` | `v0.8.6` | `dt.input.is_down / just_pressed / axis / is_captured` across all bound devices |
| `vehicle_api` | `v0.9.0` (planned) | Runtime vehicle inspection, tuning, and spawning |
| `world_api` | `v0.9.0` (planned) | World state, camera, and notifications |
