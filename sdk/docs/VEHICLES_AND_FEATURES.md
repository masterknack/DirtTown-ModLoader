# Vehicles & Reversible Game Features (`v0.8.9`)

These Lua APIs are available in Dynamic Overlay starting with `v0.8.9-dev1` on verified builds. Always check `dt.has("vehicle_api")` and `dt.has("game_features")` before using them. On unverified builds both capabilities fail closed (`false`).

## Vehicle Inspection (`dt.vehicle.*`)

Vehicle snapshots are captured safely on the gameplay simulation thread (`Sim::step`). Lua never receives raw engine pointers; every vehicle is identified by a session-stable integer `id` that resets on map changes and returns `nil` once despawned.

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

Each `DtVehicleSnapshot` contains:
- `id` (`integer`), `slot` (`integer`), `name` (`string`), `active` (`boolean`)
- `pos` (`{ x, y, z }` meters), `dir` (`{ x, y, z }` unit forward), `yaw` (`number`, radians)
- `vel` (`{ x, y, z }` m/s), `speed` (`number`, m/s), `speed_kmh` (`number`, km/h)
- On the active driven vehicle (when available): `top_speed` (`number`, m/s), `range` (`integer`, 1-based), `range_count` (`integer`).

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

- **Session scope only:** passing a scope other than `"session"` (or omitting it) raises an error; save files are never modified.
- **Strict allowlist:** passing any unknown or non-allowlisted ID raises an error.
- **Automatic restoration:** the original engine state is captured before the first mod override and automatically restored when all mod overrides for that feature are cleared (`dt.game.clear_feature(id)` or `dt.game.set_feature_enabled(id, nil)`) or when mods unload.
