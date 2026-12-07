# Vehicles & Reversible Game Features

These Lua APIs are available in Dynamic Overlay where their respective runtime capabilities resolve. Check each capability before using the associated API. Optional vehicle, lifecycle, traction, placement and game-feature hooks can be available independently.

On full Steam builds `27140130` and `27184849`, the active seat provides the number of drive ranges and configured maximum speed when the game supplies them. `range` reflects the effective local selection when a sample is available. Both full builds expose `hide_native_hud`, `weather_cycle`, and `weather_precipitation`. Query `dt.game.feature(id)` for a specific feature before enabling its controls.

## Vehicle Inspection (`dt.vehicle.*`)

The loader captures vehicle snapshots on the gameplay simulation thread (`Sim::step`). Lua receives session-stable integer IDs. IDs expire on despawn and map unload.

```lua
if dt.has("vehicle_api") then
    local v = dt.vehicle.active()
    if v then
        dt.log(string.format("Driving %s at %.1f km/h (range %s/%s)",
            v.name, v.speed_kmh, tostring(v.range), tostring(v.range_count)))
    end
end
```

| Function | Returns |
| :--- | :--- |
| `dt.vehicle.list()` | Array of `DtVehicleSnapshot` tables for all live machines in the world (`{}` in menus/loading). |
| `dt.vehicle.active()` | `DtVehicleSnapshot` for the vehicle the player is currently seated in / driving, or `nil` on foot or in menus. |
| `dt.vehicle.get(id)` | `DtVehicleSnapshot` for a specific session `id`, or `nil` if despawned / not found. |
| `dt.vehicle.count()` | Number of live vehicles (`0` outside gameplay). |
| `dt.vehicle.teleport(id, dest [, yaw])` | Relocates a live non-walker vehicle (and seated player / connected attachments) during a gameplay tick (`vehicle_teleport` capability). |
| `dt.vehicle.enter(id [, seat, instant])` | Enters driver (`seat = 0`) or passenger (`seat >= 1`) seat of a drivable vehicle during local gameplay (`vehicle_seat` capability). Snaps camera instantaneously without glide by default (`instant = true`). |
| `dt.vehicle.exit()` | Exits the currently occupied vehicle back on foot (`vehicle_seat` capability). |

Each `DtVehicleSnapshot` contains:
- `id` (`integer`), `slot` (`integer`), `name` (`string`), `active` (`boolean`), `seats` (`integer`), `drivable` (`boolean`)
- `pos` (`{ x, y, z }` meters), `dir` (`{ x, y, z }` unit forward), `yaw` (`number`, radians)
- `vel` (`{ x, y, z }` m/s), `speed` (`number`, m/s), `speed_kmh` (`number`, km/h)
- On the active driven vehicle (when available): `top_speed` (`number`, effective m/s), `stock_top_speed` (`number`, configured m/s when `vehicle_top_speed` is active), `range` (`integer`, 1-based), `range_count` (`integer`).
- Full Steam builds (`27140130` and `27184849`) can report `rpm` (live engine revolutions per minute) and `rpm_max` (effective engine RPM limit) for the active vehicle. A stopped engine can report `0`. An unavailable value is `nil`.

### Local drive range tuning

Check `dt.has("vehicle_tuning")` before calling `dt.vehicle.set(id, "range", value)`. This capability is available on full Steam build `27140130`. Give a 1-based range for the vehicle you currently drive. Pass `nil` to restore control to the game's range selector. A successful call queues the request for the next local drive input update. The game's own selector and save data retain the player's original choice.

The first mod to set a range owns the override until it clears it, the player leaves or changes vehicle, the map changes, or the Lua host unloads. Calls return `false` with `unsupported_build`, `active_vehicle_required`, `range_out_of_bounds`, or `range_in_use` when the request cannot be applied. Incorrect argument types and unsupported property names raise a Lua error.

### Local engine and transmission tuning

On Steam build `27140130`, `dt.has("vehicle_physics")` indicates that the native wheel-drive integration is available. The active vehicle must also expose `physics`. It reports the configured and effective torque and RPM limit, the idle RPM, the optional ratio multiplier, and the drive force requested by the solver before traction limits.

| `dt.vehicle.set(id, property, value)` | Unit | Accepted range |
| :--- | :--- | :--- |
| `engine_torque` | N·m | 50–150% of the configured torque |
| `engine_max_rpm` | RPM | 75–125% of the configured limit, above idle RPM |
| `gear_ratio_scale` | multiplier | 0.75–1.25, when the vehicle exposes gear ratios |

```lua
local vehicle = dt.has("vehicle_api") and dt.vehicle.active()
if dt.has("vehicle_physics") and vehicle and vehicle.physics then
    local ok, reason = dt.vehicle.set(vehicle.id, "engine_torque", vehicle.physics.stock_engine_torque * 1.2)
    -- Pass nil as the value to release this override.
end
```

Changes apply on the next supported local simulation step. The wheel-drive solver reads an instance-local copy of the drive settings before submitting forces to the physics engine. The configured settings and game saves retain their original values. Changes expire when the player leaves the seat, changes maps, or unloads the Lua host. One mod owns the active physics overrides at a time. Calls can return `unsupported_build`, `active_physics_vehicle_required`, `gear_ratios_unavailable`, `physics_in_use`, or `physics_value_out_of_bounds`. The [Drive Range example](../examples/lua_drive_range/) shows the effective values and exposes a reset.

### Local tractive force and power

On Steam build `27140130`, check `dt.has("vehicle_traction")` and the active vehicle's optional `traction` table. It reports `stock_rimpull` and `rimpull` in newtons, `stock_engine_power` and `engine_power` in watts, and the optional `drive_force` in newtons. The traction table appears once the first matching drive step is sampled. At idle it retains the last applied settings until the next force calculation.

`dt.vehicle.set(id, "rimpull", value)` sets the force limit. `dt.vehicle.set(id, "engine_power", value)` sets the power used by the engine's force limiter. Both accept 75–125% of the vehicle's configured value, or `nil` to restore it. The override applies during matching native simulation steps and expires under the same seat, map and mod lifecycle rules as the wheel-drive controls. A different drive type can return `traction_unavailable`. Actual acceleration depends on load, available grip and force limits.

### Local top-speed limit (`vehicle_top_speed`)

On full Steam build `27184849`, check `dt.has("vehicle_top_speed")` and verify that `dt.vehicle.active().stock_top_speed` is present. `dt.vehicle.set(id, "top_speed", value)` scales the active vehicle's per-step drive speed limit within 50–150% of `stock_top_speed` (in m/s), or pass `nil` to restore the configured speed. The override uses an instance-local copy during matching wheel-drive and traction simulation steps without modifying shared model definitions or save files, and clears automatically on seat exit, map unload, or mod unload. Unverified builds (including `27140130`) fail closed and return `false, "unsupported_build"`.

### Model-wide vehicle setup

The [Trainer example](../examples/lua_trainer/) saves per-model tuning in `dt.storage` and applies selected values through `dt.on_toml` when the game next loads that configuration after restarting ModLoader. It scales existing numeric fields and skips absent or invalid entries. This path covers traction, thrust and processing configurations alongside wheel drive. A setup affects all instances of that model in the game process. Use it for local play. See the example for the supported models and reset steps.

### Vehicle delivery and return

On full Steam build `27140130`, check `dt.has("vehicle_lifecycle")`. `dt.vehicle.spawn(class)` requests a delivery through the native game rules. Check `dt.has("vehicle_placement")` before specifying an alternative location. `dt.vehicle.spawn(class, "in_front")` uses a point 6 m ahead of the local character or occupied vehicle at the simulation tick. `dt.vehicle.spawn(class, { x = 70, z = 145 })` uses map coordinates in metres and the game's terrain placement. Positions outside the map or close to a machine centre are rejected.

| Function | Contract |
| :--- | :--- |
| `dt.vehicle.spawn_options()` | With `vehicle_spawn_catalog`, returns an array with `class`, `delivery` and `placement` for each allowlisted class. Both modes depend on registration in the game's loaded `ship.toml`. Returns an empty array while the catalogue is unavailable. The engine still validates each request. |
| `dt.vehicle.spawn(class, placement?)` | Queues delivery or placement and returns a request ID, or `nil, reason` if rejected before queuing. |
| `dt.vehicle.remove(id)` | Queues native return of a vehicle spawned by this mod during the current map session. Positioned vehicles use their exact slot. Delivery returns also validate that the game's class lookup selects the same vehicle. |
| `dt.vehicle.result(request)` | Returns `"pending"`, `"done", vehicle_id`, or `"failed", reason`. A completed result is consumed on read. Unknown, evicted or expired requests return `nil`. |

Requests run on the gameplay simulation thread in local sessions. Check the current `dt.game.session()` when `dt.has("game_session")` is available. If the snapshot reports `local_mutations = false`, the current session does not allow delivery, placement, or return. The queue handles one request per gameplay tick. Poll its result until it completes, keeping the request ID separate from the vehicle ID. The queue holds up to 64 requests across mods. When full, it evicts the oldest completed result, or rejects a new request with `queue_full` if every request is pending. A newly delivered vehicle appears in snapshots on the next simulation tick. Leave the seat before returning a vehicle.

The placement argument is optional, `"in_front"`, or a table with finite numeric `x` and `z`. Other forms raise a Lua argument error. The game's terrain placement chooses the vertical position. Queue acceptance only means that a request was queued. The completed result reports the native operation's outcome.

The game owns vehicle persistence. On supported local maps, newly placed machines are registered to the local player through the native ownership routine so normal saves can restore them with an owner. This applies when creating a vehicle. Existing saves retain their previous records. ModLoader request IDs and return ownership expire when the map or Lua host unloads, even if a vehicle remains in the world. After loading, use `dt.entity.list()` to inspect the current roster. A previous ID, model name, or position does not establish return ownership. Mods can use the [Vehicle Delivery example](../examples/lua_vehicle_lifecycle/) to see the complete request and result flow.

A missing catalogue entry returns `class_not_registered`. An unsupported class returns `unsupported_class`, while a placement-only prop can return `class_not_deliverable` for delivery. Native delivery failures can report `leave_seat_first`, `delivery_already_present`, `delivery_area_full`, `machine_roster_full`, `delivery_site_unavailable`, or `delivery_rejected`. Placement can report `position_outside_map`, `position_occupied`, or `placement_rejected`. Return failures include `vehicle_not_owned`, `vehicle_unavailable`, `native_selection_mismatch`, `attachment_changed`, `vehicle_occupied`, and `return_rejected`. The Trainer can opt in to adding four stock models omitted from the original catalogue at startup.

## Shared Entity Snapshots (`dt.entity.*`)

`dt.has("entity_api")` is available on full Steam build `27140130`. `dt.entity.list()`, `dt.entity.get(id)`, and `dt.entity.count()` expose the live machine roster, including vehicles, implements, the walker, and the forward station. Entities share IDs with `dt.vehicle` and add a `kind` field (`"player"`, `"station"`, or `"machine"`). IDs expire when the machine is removed or the map unloads. Terrain, vegetation, and other world registries are outside this API.

## Reversible Game Features (`dt.game.*`)

`dt.game.*` exposes a strict allowlist of reversible **session-scoped** game mechanics. Campaign progression, unlocks, achievements, and arbitrary editor/dispatcher commands are deliberately excluded.

```lua
if dt.has("game_features") then
    -- Pause dynamic weather transitions for this session:
    dt.game.set_feature_enabled("weather_cycle", false, "session")
    -- Later, restore the original state:
    dt.game.clear_feature("weather_cycle")
end
```

| Allowlisted Feature ID | Description |
| :--- | :--- |
| `"weather_cycle"` | Dynamic weather cycle (dry vs precipitation timer). |
| `"weather_precipitation"` | Current precipitation phase (`false` = dry weather, `true` = rain/snow). |
| `"open_edge_water"` | Open map edges for water outflow. |
| `"drive_right"` | Right-hand (`true`) vs left-hand (`false`) traffic side. |
| `"hide_native_hud"` | Hide all native game HUD widgets (photo mode). |

### Safety & Rollback Guarantees

- **Session scope only.** The scope defaults to `"session"`. Other scopes raise an error. The API leaves save files unchanged.
- **Strict allowlist:** passing any unknown or non-allowlisted ID raises an error.
- **Automatic restoration:** the original engine state is captured before the first mod override and automatically restored when all mod overrides for that feature are cleared (`dt.game.clear_feature(id)` or `dt.game.set_feature_enabled(id, nil)`) or when mods unload.
- **Clear this mod's overrides:** call `dt.game.clear_feature()` with no ID. It releases every feature override owned by the caller and returns whether it released anything.
