# Simulation Tick & Input Layer (`v0.8.6`)

DirtTown ModLoader **`v0.8.6`** introduces two fail-closed gameplay capabilities for sandboxed Lua 5.4 scripts:

- **`tick_events`** — fixed-timestep simulation callbacks via `dt.events.on_tick(fn)`.
- **`input_api`** — live action and axis queries across keyboard, mouse, gamepad, and dual-stick/wheel bindings via `dt.input.*`.

Always check capabilities with `dt.has(...)` before registering callbacks so your mod degrades cleanly on unsupported game builds:

```lua
if dt.has("tick_events") then
    dt.events.on_tick(function(step_dt, tick)
        -- Runs once per live gameplay simulation step (60 Hz, step_dt = 1/60 s).
    end)
end
```

---

## `dt.events.on_tick(callback)`

```lua
dt.events.on_tick(function(step_dt, tick)
    -- step_dt: fixed timestep in seconds (0.0166667 at 60 Hz)
    -- tick:    monotonic gameplay tick counter for the current session
end)
```

### Lifecycle & Safety Guarantees

- **Gameplay-only filtering**: fires only for live interactive simulation ticks inside the main gameplay loop. It does **not** fire during start-screen backdrop pre-simulation, main menu idle, pause, or replay seek.
- **Deterministic timing**: Dirt Town steps its physics/terrain simulation at a fixed timestep (`1/60 s` by default), decoupled from visual framerate (`on_frame`).
- **Thread safety**: Lua VM access is serialized between simulation and render callbacks.
- **Sandbox & circuit breaker**: each tick callback is capped at **250,000 VM instructions** and is automatically disabled after **3 consecutive runtime errors**, logging errors live to the CLI console and **MODS → Diagnostics**.
- **Limits**: up to 16 `on_tick` callbacks per mod.

---

## `dt.input.*` Action Queries

All `dt.input.*` functions query Dirt Town's live binding table (`bindings.toml`, `key_layouts.toml`, and `pad_layouts.toml`), automatically respecting custom player rebinds and controller layouts across keyboard, mouse, gamepad, and sticks.

| Function | Return | Description |
| :--- | :--- | :--- |
| `dt.input.is_down(action)` | `boolean` | `true` while the named action is held (or its axis deflection is $\ge 0.5$). |
| `dt.input.just_pressed(action)` | `boolean` | `true` on the rising edge when the action transitions from up to down. |
| `dt.input.axis(action)` | `number` | Live bipolar axis value in `[-1.0, 1.0]` (`1.0` for held buttons/triggers). |
| `dt.input.is_captured()` | `boolean` | `true` when gameplay input is currently muted (main menu, pause, unfocused window, MODS panel open, or ImGui keyboard/text capture). |

### Edge Semantics (`on_tick` vs `on_frame`)

- Inside **`dt.events.on_tick`**, `dt.input.just_pressed(action)` reads a **latched per-tick edge** that clears once consumed by a simulation step:
  - At high FPS (e.g. 120 FPS, 2 visual frames per 1 sim tick), a brief tap is **never missed** by `on_tick`.
  - At low FPS (e.g. 30 FPS, 2 sim ticks per 1 visual frame), a single press fires on **only the first tick** and never double-triggers.
- Inside **`dt.events.on_frame`** or **`dt.ui.panel`**, `dt.input.just_pressed(action)` reports the **per-frame rising edge**.

### Safety & Muting Rules

- **Unknown actions never crash**: calling `dt.input.is_down("unknown.action")` or `dt.input.just_pressed("unknown.action")` safely returns `false` (`0.0` for `axis`).
- **Case-insensitive lookup**: action names are matched case-insensitively (`"machines.brake"` == `"MACHINES.BRAKE"`).
- **Automatic menu/UI muting**: whenever the main menu is open, the game is paused/unfocused, the **MODS** panel is open, or Dear ImGui captures keyboard/text input, `dt.input.is_captured()` returns `true` and all `is_down` / `just_pressed` / `axis` calls return `false` / `0.0` (and latched edges are cleared so no keys get stuck).

---

## Common Action Names

Action names match Dirt Town's native `bindings.toml` / `key_layouts.toml` / `pad_layouts.toml` registry (84 total actions):

- **Machine travel**: `machines.drive`, `loader.drive`, `mounts.drive`, `machines.steer`, `machines.brake`, `machines.lean`, `machines.range`, `machines.range1`..`machines.range9`
- **Hydraulics & implements**: `machines.lift`, `machines.curl`, `machines.slew`, `machines.outlet`, `machines.winch`, `machines.front_end`, `machines.attachment`, `machines.warning_light`, `loader.lift`, `loader.curl`, `excavator.slew`, `excavator.stick`, `excavator.curl`, `excavator.thumb`
- **Dozer grade hold**: `dozer.hold_grade`, `dozer.hold_lock`, `dozer.hold_offset`
- **Camera & menus**: `player.camera`, `player.camera_behind`, `player.enter_exit`, `player.interact`, `player.map`, `player.minimap`, `player.jobs`, `player.grid`, `player.wheel`
- **On foot**: `player.walk_fwd`, `player.walk_side`, `player.jump`, `player.push`, `player.use`, `player.pull`, `player.talk`, `player.summon`, `player.respawn`, `player.belt`, `player.belt1`..`player.belt5`, `player.belt_cycle`

---

## Complete Example

See [`../examples/lua_tick_input/`](../examples/lua_tick_input/) for a ready-to-run mod combining `dt.events.on_tick`, `dt.input.*`, and a native HUD overlay.
