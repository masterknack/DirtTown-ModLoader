# Player and Economy

The following APIs expose local player and credit data on Dirt Town Steam build 27140130. Relocation and session classification were added during the 0.8.11 development cycle. Check the matching capability before using each API.

| Capability | Function | Result |
| --- | --- | --- |
| player_api | dt.player.current() | A copied machine snapshot with a mode of on_foot or seated, or nil when the local player context is unavailable. The ID and transform refer to the walker or the occupied machine. Query dt.map.current() for the map ID. |
| player_teleport | dt.player.teleport({x, z}) | Relocates the on-foot local player on a valid gameplay tick. Returns true or false and a reason. |
| game_session | dt.game.session() | A copied session mode, local mutation indicator, and optional multiplayer role, or nil outside a classified gameplay session. |
| economy_api | dt.economy.balance() | Native credits as a number, or nil without a local gameplay snapshot. |
| economy_api | dt.economy.add(amount) | Adds positive credits and returns the balance. |
| economy_api | dt.economy.spend(amount) | Deducts positive credits and returns the balance. Spending more than the balance fails. |
| economy_api | dt.economy.set_balance(amount) | Sets a nonnegative balance and returns it. Zero is valid. |

Use the write functions inside a dt.events.on_tick callback. A successful write updates the native balance and its Lua snapshot in the same tick. The game can save changes through its usual save flow. Write functions accept finite numbers and support resulting balances up to one billion credits. Local gameplay is required.

Failures return nil and a reason.

| Reason | Meaning |
| --- | --- |
| invalid_amount | The amount must be a finite number and positive for add or spend. |
| unsupported_build | The required hooks are unavailable. |
| tick_required | The write needs a gameplay tick. |
| local_gameplay_required | No active eligible local simulation, for example during multiplayer or replay. |
| balance_unavailable | The native balance could not be read or written. |
| insufficient_funds | The balance would go below zero when spending. |
| balance_out_of_range | The resulting balance falls outside the supported range. |

Try the [Credit Manager example](../examples/lua_credit_manager/) in a separate local save to explore the balance and player snapshot.

## Local relocation and session mode

`dt.game.session()` reports `mode` as `local`, `multiplayer`, `replay`, or `editor`. Since v0.8.11-dev5, `role` is optionally `host` or `client` for recognized multiplayer sessions. It is absent outside multiplayer or when the role cannot be established, including after loss of the host. `local_mutations` indicates a local gameplay context and remains false for both multiplayer roles. Each write API checks its own prerequisites. Use the Trainer's **Player** tab to see the current session and role.

`dt.player.teleport({x = 70, z = 145})` uses world metres in `dt.events.on_tick`. The local player must be on foot in eligible local gameplay. The engine validates ground clearance and preserves heading while selecting height from the terrain. Calls can fail with `invalid_position`, `unsupported_build`, `tick_required`, `local_gameplay_required`, `on_foot_required`, `player_position_unavailable`, `position_outside_map`, `destination_blocked` or `tick_limit`. For `destination_blocked`, an optional third result gives the recognized native detail `map_edge`, `water`, `slope`, or `solid`. The detail can be absent. At most one native clearance attempt is allowed per simulation tick across callers. After a successful call, fresh snapshot data is available on a subsequent simulation tick. The Trainer retries up to four positions near a selected vehicle over separate ticks when a candidate is blocked or outside the map.

This standalone mod panel saves the current on-foot position and queues a return to it. Save the script under `scripts/` in a Lua mod with an ordinary `mod.toml`.

```lua
if not (dt.has("in_game_ui") and dt.has("tick_events") and dt.has("player_api")
    and dt.has("player_teleport") and dt.has("game_session")) then
    return
end

local saved, pending
local status = "Save an on-foot position."

dt.events.on("map_unloading", function()
    saved, pending = nil, nil
end)

dt.events.on_tick(function()
    if not pending then return end
    local target = pending
    pending = nil
    local ok, reason, detail = dt.player.teleport(target)
    status = ok and "Teleport applied." or ("Teleport rejected: " .. tostring(detail or reason))
end)

dt.ui.panel("return_position", "Return position", function(ui)
    local player = dt.player.current()
    local session = dt.game.session()
    if player and player.mode == "on_foot" and session and session.local_mutations then
        if ui.button("Save position") then
            saved = {x = player.pos.x, z = player.pos.z}
            status = "Position saved for this map."
        end
        if saved and ui.button("Return to position") then
            pending = {x = saved.x, z = saved.z}
            status = "Teleport queued."
        end
    end
    ui.text(status)
end, {open = true, auto_cursor = true, show_in = "gameplay"})
```

A successful request confirms the tick accepted the relocation. A later player snapshot reports the updated position.

## Player and vehicle field audit

This table describes fields exposed by the current SDK on build 27140130. Snapshots are copied from the simulation. Editing a returned table has no game effect.

| Surface | Fields and units | Access and lifetime |
| --- | --- | --- |
| Local player | `mode`, `id`, `slot`, `name`, `active` | Read-only via `player_api`. The ID refers to the walker or occupied machine in the loaded map. |
| Player and vehicle movement | `pos` in metres, `dir` unit vector, `yaw` in radians, `vel` and `speed` in m/s, `speed_kmh` in km/h | Read-only snapshots. `player_teleport` separately supports local on-foot relocation through the native engine. |
| Map identity | `id`, `name` from `dt.map.current()` | Read-only via `map_api`. Available while a map is loaded. |
| Active vehicle | `rpm`, `rpm_max` in RPM, configured `top_speed` in m/s, `range`, `range_count` | Optional snapshot fields. The drive range has a session-only setter where supported. |
| Active wheel-drive physics | Stock and effective torque, stock and effective RPM limits, idle RPM, gear ratio multiplier and optional drive force | See [Vehicles and Features](VEHICLES_AND_FEATURES.md) for setter bounds and release conditions. Stock values, idle RPM and sampled drive force are read-only. |
| Active traction drive | Stock and effective tractive force in newtons and power in watts | Session-only overrides via `vehicle_traction` on vehicles with a sampled native force limiter. |
| Economy | Balance in credits | Validated read/write on local simulation ticks. Successful changes can persist in saves. |
| Condition, fuel, cargo and attachment ownership | No public field-level contract in this build | Deferred until their build-specific layout, lifetime and supported engine operations are verified. The entity roster can enumerate machines and implements. |
