# Trainer vehicle tuning by model

This matrix covers the 16 models in **Vehicle → Model setup** in the [Dirt Town Trainer](../examples/lua_trainer/). The restart entries follow the Trainer and the stock machine TOML files. The live entries describe native controls the Trainer can offer on full Steam builds `27140130` and `27184849` when the required fields appear for the occupied vehicle in local gameplay. Live top-speed overrides require build `27184849` (`vehicle_top_speed`); build `27140130` reports `top_speed` as read-only. The matrix records static evidence. Check the active snapshot to determine which live controls are available for a particular instance. [Vehicle API details](VEHICLES_AND_FEATURES.md)

- **Live (wheel)** requires `dt.has("vehicle_physics")` and `dt.vehicle.active().physics`. Torque supports 50–150% of the configured value. The RPM limit supports 75–125% and must stay above idle. The gear ratio multiplier supports 0.75–1.25 when `physics.gear_ratio_scale` is present.
- **Live (traction)** requires `dt.has("vehicle_traction")` and an active `traction` snapshot. The table appears after a matching force calculation. Both tractive force (`rimpull`, N) and engine power (`engine_power`, W) support 75–125% of their configured values.
- **Live (top speed)** requires `dt.has("vehicle_top_speed")` (full Steam build `27184849`) and an active snapshot with `stock_top_speed > 0`. `dt.vehicle.set(id, "top_speed", value)` accepts 50–150% of `stock_top_speed` (m/s) for supported wheel and traction drives, or `nil` to restore the configured speed.
- **Live (range)** requires `dt.has("vehicle_tuning")` and a valid `range` and `range_count > 1` in the active snapshot. The selector uses 1-based indices. The counts in the matrix are the stock `drive.ranges` counts. A snapshot can report a single range as read-only.
- **Restart** saves a model setting and applies it to every instance of that model when the game reads `machines/<id>.toml` after ModLoader restarts. The Trainer scales existing valid fields by 85–115% in 5-point steps. A setting of 100% leaves the incoming value unchanged. Other enabled mods can also change the same configuration.
- **Read** means a value is read-only when the active snapshot supplies it. `rpm` is current engine RPM, including `0` for a stopped engine, and is read-only for every row. `rpm_max` is the optional effective limit. `top_speed` is the effective configured speed in m/s (with `stock_top_speed` reported when live top-speed tuning is supported). `speed_kmh` is the current movement speed. The Trainer shows the configured speed in km/h when available.
- **—** means no Trainer control backed by a verified contract for that model and parameter. Live overrides apply on a supported simulation step and expire when the player leaves or changes vehicle, changes maps, or the Lua host unloads. The game's saves retain their original settings.

| Model | RPM limit | Top speed | Torque | Power and tractive force | Gear ratios | Drive ranges |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `truck` Pick-up | Live (wheel), restart, read | Live (top speed, `27184849`), restart, read | Live (wheel), restart | — | Live (wheel) | — |
| `hooklift` Hooklift | Live (wheel), restart, read | Live (top speed, `27184849`), restart, read | Live (wheel), restart | — | Live (wheel) | Live (range), 3 |
| `tractor` Tractor | Live (wheel), restart, read | Live (top speed, `27184849`), restart, read | Live (wheel), restart | — | Live (wheel) | Live (range), 2 |
| `tractor_terror` Tractor Terror | Read | Restart, read | Restart | — | — | — |
| `hauler` Hauler | Restart, read | Live (top speed, `27184849`), restart, read | — | Live (traction), restart | — | Live (range), 4 |
| `large_loader` Large loader | Restart, read | Live (top speed, `27184849`), restart, read | — | Live (traction), restart | — | Live (range), 4 |
| `medium_loader` Medium loader | Restart, read | Live (top speed, `27184849`), restart, read | — | Live (traction), restart | — | Live (range), 4 |
| `compactor` Compactor | Restart, read | Live (top speed, `27184849`), restart, read | — | Live (traction), restart | — | Live (range), 5 |
| `bandvagn` Bandvagn | Restart, read | Live (top speed, `27184849`), restart, read | — | Live (traction), restart | — | — |
| `dozer` Dozer | Restart, read | Live (top speed, `27184849`), restart, read | — | Live (traction), restart | — | Live (range), 3 |
| `excavator` Excavator | Restart, read | Live (top speed, `27184849`), restart, read | — | Live (traction), restart | — | Live (range), 2 |
| `feeder` Feeder | Restart, read | Live (top speed, `27184849`), restart, read | — | Live (traction), restart | — | — |
| `dirtbike` Dirt bike | Restart, read | Read | — | Restart (power and thrust) | — | — |
| `snowmobile` Snowmobile | Restart, read | Restart, read | — | Restart (power and thrust) | — | — |
| `screener` Screener | Read | Read | — | — | — | — |
| `wheeled_crusher` Wheeled crusher | Read | Read | — | — | — | — |

The wheel model setup scales `drive.engine_torque`, `drive.max_speed`, and, where offered, `drive.engine_max_rpm`. The Tractor Terror's stock setup exposes torque and speed only. The traction model setup scales `drive.rimpull`, `drive.power`, `drive.top_speed`, and `drive.engine_max_rpm`. Gear ratios and drive ranges have no model-wide control in the Trainer.

The Dirt bike and Snowmobile model setups scale their own `thrust` and `power` fields and `drive.engine_max_rpm`. The Snowmobile also exposes `snowmobile.top_speed`. The Screener and Wheeled crusher expose `run.belt_speed`, `run.walk_mps` for travel speed, and `engine.rated_rpm` after restart. Rated RPM and travel speed are processing-machine settings distinct from the `rpm_max` and `top_speed` snapshot fields.
