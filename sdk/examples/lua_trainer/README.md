# Dirt Town Trainer

Drop the standalone ZIP or the `lua_trainer` folder into `Dirt Town/mods/`. Start through ModLoader in **Dynamic Overlay**, enable **Dirt Town Trainer** in **MODS**, and restart if you changed its enabled state. The panel opens when local gameplay begins. To reopen it during gameplay, press **Ctrl+Shift+J**. To use the **Trainer** button on the Mod Toolbar, first release the game cursor with **Ctrl+F12**. You can also reopen the panel from the Lua panel list in **MODS → Expert → Diagnostics**. The panel releases the cursor capture while open.

| Tab | What to try |
| --- | --- |
| **Player** | Check map, session mode, multiplayer role when available, position, and read-only session stats (elapsed simulation time, distance traveled, and credit delta). Toggle on-foot **Fly / No Clip** (`player_fly`) with adjustable speed (2–120 m/s) and W/A/S/D + Space/Ctrl/Shift movement. Save the current position as a map marker. Relocate on foot or **together with your occupied vehicle** (`vehicle_teleport`) to the marker, start position, exact X/Z coordinates, or 3 persistent site waypoints (with live distance readouts). Browse the **Vehicle roster** with live distances to jump to or bring any vehicle near you. |
| **Credits** | View current balance plus read-only native site economy stats (`starting_balance`, `total_sales`, `recovery_paid`, `net_change`). Use the amount stepper to set, add or spend credits. The panel reports the before and after balance when the next valid tick applies the operation. Zero is allowed only for a set operation. Use a separate test save because the native balance can persist. |
| **Weather** | Choose Dry, Rain or Snow, set rain and snow intensity separately in mm/h, adjust air temperature in °C, and set sun time with presets or the hour slider. Precipitation, temperature and sun time each have their own restore button. |
| **Vehicle** | Adjust the range, live top speed (50% to 150% on verified builds with quick presets), torque, RPM limit, gear ratios, tractive force or power where supported, or reset everything at once with **Restore all live tuning**. Traction and top-speed controls appear after a matching drive step. Leaving the seat clears live tuning. Use **Model setup** for changes from 85% to 115% after restarting ModLoader. On builds without live top-speed support, **Live** shows the configured top speed as a read-only readout. **Open Delivery** jumps to the Delivery tab. |
| **Delivery** | Choose a model that the game's catalogue makes available. Delivery uses the game's native rules. Placement supports 6 m ahead or explicit map coordinates. Use the return controls for individual Trainer vehicles or queue a return of all Trainer vehicles. Leave the driver's seat first. |
| **Paint** | Choose a model, part, and RGB color. For the six supported native palette models, **Apply color** changes the active session and **Apply and remember** updates the player profile. The game's site configuration can override a native profile color on load. |
| **HUD** | Toggle and customize the compact telemetry HUD (position, speed, compass heading, engine RPM, session stats, and Fly/No Clip readout), hide the whole native HUD where supported, hide individual installed native slots in a scrollable list, or select **Hide supported HUD**. **Restore HUD** releases the Trainer's overrides. |

Panels and available options depend on game build and session. Closing the Trainer panel keeps the current settings. Disabling the mod and restarting releases its HUD, weather, sun time and vehicle overrides. Credit changes already saved in the game follow normal save behavior.

The Player tab saves positions for the current site. Teleport requests run on a simulation tick and require the local player to be on foot in eligible local gameplay. **Teleport options** exposes exact X/Z coordinates and three persistent waypoint slots per site. The game checks every destination against its terrain and collision rules. A marker targets its exact coordinates. A vehicle target tries up to four nearby positions over separate ticks, with the game's ground and collision checks for each position. The panel reports refusal details when available. **Undo last teleport** returns to the previous position after a successful move. A refusal preserves the undo entry, and map unload clears the undo history and pending requests. The optional undo shortcut defaults to Off and respects input capture. Waypoint slots remain available across restarts.

Bandvagn has separate body, roof, stripe and wheel settings under **Paint**. Save or clear a part and restart ModLoader. These settings patch the model configuration for all Bandvagn vehicles when the resource loads. They apply across world changes. Disable the Trainer and restart before joining multiplayer. In-game rendering after restart remains unverified.

The HUD tab can show a compact speed and position HUD while the Trainer menu is closed. It is off by default and stores its setting when mod storage is available. The HUD tab also keeps track of hide requests made by the Trainer. Restore releases those requests individually and also releases the Trainer's whole-HUD feature request if it owns one. The game's own visibility rules and requests made by other mods continue to apply.

Model setup uses the game's machine TOML files through Dynamic Overlay. It covers 16 configurations on Steam builds `27140130` and `27184849`. Pick-ups and tractors expose torque, traction-driven machines expose tractive force and power, the dirt bike and snowmobile expose thrust and power, and processing machines expose belt speed, travel speed and rated RPM. Select **Save setup for next restart** or **Restore model defaults after restart**. The panel reports when the resource callback runs and how many entries it changed or skipped. Other mods may also change the same configuration.

See the [vehicle tuning matrix](../../docs/VEHICLE_TUNING_MATRIX.md) for the controls available for each model and the required live snapshots.

## Paint API example

This minimal script discovers the pick-up hood, then queues one color change for the next gameplay tick when its button is pressed. It uses the session palette and reports any refusal. For other model and part keys, inspect the entries returned by `dt.paint.model_parts()`.

```lua
if not (dt.has("in_game_ui") and dt.has("tick_events")
    and dt.has("vehicle_model_paint") and type(dt.paint.model_parts) == "function") then
    return
end

local pending = false
local found
local status = "Choose Apply color in local gameplay."

dt.events.on_tick(function()
    if not pending then return end
    pending = false
    local ok, reason = dt.paint.set_model_part("truck", "hood", 0.1, 0.6, 0.8)
    status = ok and "Color applied to the active palette." or ("Paint rejected: " .. tostring(reason))
end)

dt.events.on("map_unloading", function() pending = false end)

dt.ui.panel("paint_example", "Paint example", function(ui)
    if found == nil then
        local models = dt.paint.model_parts()
        if #models > 0 then
            found = false
            for _, model in ipairs(models) do
                if model.model == "truck" then
                    for _, part in ipairs(model.parts) do
                        if part == "hood" then found = true end
                    end
                end
            end
        end
    end
    if found and ui.button("Apply color") then pending = true end
    ui.text(status)
end, {open = true, auto_cursor = true, show_in = "gameplay"})
```

To request profile persistence, check `dt.has("vehicle_model_paint_profile")` and pass `true` as the sixth argument to `set_model_part`. The game writes that profile during its normal save lifecycle and shares it across the player's worlds. A site's own color for the same part takes precedence on load. Verify save and reload behavior with the game build being used.

The base game catalogue omits Medium Loader, Tractor, Bandvagn and Snowmobile. The **Enable extra delivery models** option requests registration of these stock models through `ship.toml` on the next launch. Registration fills missing entries and preserves existing definitions. Use these settings for local play and disable the Trainer before joining multiplayer.

The Delivery tab reports the current session when delivery, placement, and return are unavailable. These actions require local gameplay. The native placement checks can reject the terrain or proximity to a machine. New placements receive a native local player owner for the game's save system. Return vehicles before unloading the map if you wish to remove them through the Trainer. The Trainer's authority to return a vehicle expires on unload.
