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
