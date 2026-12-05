# Player and Economy

ModLoader v0.8.10-dev1 adds Lua access to the local player and the native credit balance on Dirt Town Steam build 27140130. Check the matching capability with the following keys before using each API.

| Capability | Function | Result |
| --- | --- | --- |
| player_api | dt.player.current() | A copied machine snapshot with a mode of on_foot or seated, or nil when the local player context is unavailable. The ID and transform refer to the walker or the occupied machine. Query dt.map.current() for the map ID. |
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

## Player and vehicle field audit

This table describes fields exposed by the current SDK on build 27140130. Snapshots are copied from the simulation. Editing a returned table has no game effect.

| Surface | Fields and units | Access and lifetime |
| --- | --- | --- |
| Local player | `mode`, `id`, `slot`, `name`, `active` | Read-only via `player_api`. The ID refers to the walker or occupied machine in the loaded map. |
| Player and vehicle movement | `pos` in metres, `dir` unit vector, `yaw` in radians, `vel` and `speed` in m/s, `speed_kmh` in km/h | Read-only via `player_api` or `vehicle_api`. The player transform refers to the occupied machine when seated. No teleport setter. |
| Map identity | `id`, `name` from `dt.map.current()` | Read-only via `map_api`. Available while a map is loaded. |
| Active vehicle | `rpm`, `rpm_max` in RPM, configured `top_speed` in m/s, `range`, `range_count` | Optional snapshot fields. The drive range has a session-only setter where supported. |
| Active wheel-drive physics | Stock and effective torque, stock and effective RPM limits, idle RPM, gear ratio multiplier and optional drive force | See [Vehicles and Features](VEHICLES_AND_FEATURES.md) for setter bounds and release conditions. Stock values, idle RPM and sampled drive force are read-only. |
| Economy | Balance in credits | Validated read/write on local simulation ticks. Successful changes can persist in saves. |
| Condition, fuel, cargo and attachment ownership | No public field-level contract in this build | Deferred until their build-specific layout, lifetime and supported engine operations are verified. The entity roster can enumerate machines and implements. |
