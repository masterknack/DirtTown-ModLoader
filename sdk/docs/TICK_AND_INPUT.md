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

---

## Lifecycle Events, Timers & Headless Hotkeys (`v0.8.6`)

Mods do **not** need a UI panel to react to game state changes, run periodic work, or bind keyboard shortcuts:

### Game Lifecycle Events (`dt.events.on`, `dt.events.off`, `dt.events.state`)

```lua
local tick_id = nil

dt.events.on("game_enter", function()
    dt.log("Entered gameplay (state=" .. dt.events.state() .. ")")
    tick_id = dt.events.on_tick(function(step_dt, tick)
        -- Only runs while in gameplay!
    end)
end)

dt.events.on("menu_enter", function()
    if tick_id then
        dt.events.off(tick_id)
        tick_id = nil
    end
end)

dt.events.on("loading_enter", function() dt.log("Loading screen shown") end)
dt.events.on("loading_exit", function() dt.log("Loading finished") end)
dt.events.on("pause_enter", function() dt.log("Paused") end)
dt.events.on("pause_exit", function() dt.log("Resumed") end)
dt.events.on("focus_lost", function() dt.log("Alt+Tab out") end)
dt.events.on("focus_gained", function() dt.log("Window focused") end)
dt.events.on("state_change", function(new_state, prev_state)
    -- new_state: "loading" | "menu" | "gameplay" | "pause"
end)
```

Every `dt.events.on_frame`, `dt.events.on_tick`, `dt.events.on`, `dt.events.after`, `dt.events.every`, and `dt.input.on_hotkey` call returns a handle ID that can be safely unsubscribed by its owning mod via `dt.events.off(id)` (cross-mod handle removal is blocked).

### Timers & Clocks (`dt.events.after`, `dt.events.every`, `dt.time`)

```lua
-- Real session time vs simulation time (pauses in menus and gameplay pause)
local real_sec = dt.time.now()
local sim_sec  = dt.time.sim()

dt.events.after(2.0, function()
    dt.log("2 seconds of gameplay elapsed!")
end, { sim = true })

local heartbeat = dt.events.every(1.0, function()
    dt.log("1 Hz simulation tick heartbeat")
end, { sim = true })
-- Later: dt.events.off(heartbeat)
```

### Standalone Hotkeys Without UI (`dt.input.on_hotkey`, `dt.input.off_hotkey`)

```lua
local hk = dt.input.on_hotkey("Alt+B", function()
    dt.log("Triggered headless shortcut during gameplay!")
end, { when = "gameplay" }) -- "gameplay" (default) | "menu" | "all"
-- Later: dt.input.off_hotkey(hk)
```

Uses the same safe key parser as panel hotkeys (`Ctrl+F11` and `Ctrl+F12` are reserved, and shortcuts are automatically muted while unfocused or typing in an ImGui text field).
