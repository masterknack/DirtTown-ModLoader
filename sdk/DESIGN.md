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

### Phase 1 — v0.8.4 (Current): Lua 5.4 Runtime & Resource Patching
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
- **Planned capabilities**: `in_game_ui`, `frame_events`, `mod_config_ui`.
- **Reverse engineering targets**:
  - Replace static UI RVAs with AOB byte-pattern scanning + prologue validation.
  - Locate the in-game HUD / Dear ImGui frame hook (currently only the main menu row is hooked).
- **Planned API**:
  - `dt.ui.panel(id, title, draw_fn)` — declarative mod panels/settings widgets using Dirt Town's native Dear ImGui style.
  - `dt.events.on_frame(fn)` — per-frame UI callback on the render thread.

### Phase 3 — v0.8.6: Simulation Tick & Input Layer
- **Planned capabilities**: `tick_events`, `input_api`.
- **Reverse engineering targets**:
  - Map the main simulation update / fixed-tick function and confirm thread affinity.
  - Map input action queries (`key_layouts.toml` / `pad_layouts.toml` action state).
- **Planned API**:
  - `dt.events.on_tick(fn)` — fixed-timestep simulation hook receiving `(dt_seconds)`.
  - `dt.input.is_down(action)`, `dt.input.just_pressed(action)`.

### Phase 4 — v0.9.0: Gameplay, Vehicles & World SDK
- **Planned capabilities**: `vehicle_api`, `world_api`, `camera_api`.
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
| `in_game_ui` | `v0.8.5` (planned) | Native Dear ImGui panels and HUD widgets during gameplay |
| `tick_events` | `v0.8.6` (planned) | `dt.events.on_tick(dt)` on simulation thread |
| `input_api` | `v0.8.6` (planned) | Safe action/hotkey queries |
| `vehicle_api` | `v0.9.0` (planned) | Runtime vehicle inspection, tuning, and spawning |
| `world_api` | `v0.9.0` (planned) | World state, camera, and notifications |
