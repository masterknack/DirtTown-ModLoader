# Realistic Vehicle HUD

A speedometer and tachometer HUD for Dirt Town. When the panel is open and the player is driving, it temporarily hides the native HUD and displays live vehicle speed with a scale based on the configured maximum speed. The native HUD returns when the player leaves the vehicle, closes the panel, hides Lua UI with `Ctrl+F11`, leaves the map, or unloads the mod.

## Controls

- `Ctrl+Shift+V` or the **VHUD** Mod Toolbar button toggles the instrument panel.
- **RESTORE ORIGINAL HUD** closes the panel and restores the game's HUD.
- `Ctrl+F11` hides or restores all Lua UI; the native HUD is restored while Lua UI is hidden.
- The **KM/H** and **MPH** buttons select the speed unit. The setting is saved when `dt.storage` is available.

## Telemetry

The panel displays vehicle speed and live engine RPM. Use the **KM/H** and **MPH** buttons to change units. The scale uses the vehicle's configured maximum speed when available. Live RPM and the optional gauge scale are available from ModLoader v0.8.9-dev5 on supported builds.

The mod requires a ModLoader build that exposes `in_game_ui`, `frame_events`, and `vehicle_api`. Native HUD hiding uses `game_features` when available and falls back to the reversible per-slot `native_hud_api`. On unsupported builds, it leaves the original HUD alone and reports unavailable APIs in the panel.

Copy the example folder into the game's `mods/` folder, or package its `mod.toml` and `scripts/` into `RealisticVehicleHUD.zip` and place that ZIP in `mods/`. Start the game through ModLoader in Dynamic Overlay mode.
