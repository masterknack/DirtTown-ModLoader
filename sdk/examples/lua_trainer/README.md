# Dirt Town Trainer

Drop the standalone ZIP or the `lua_trainer` folder into `Dirt Town/mods/`. Start through ModLoader in **Dynamic Overlay**, enable **Dirt Town Trainer** in **MODS**, and restart if you changed its enabled state. The panel opens when local gameplay begins. To reopen it during gameplay, press **Ctrl+Shift+J**. To use the **Trainer** button on the Mod Toolbar, first release the game cursor with **Ctrl+F12**. You can also reopen the panel from the Lua panel list in **MODS → Expert → Diagnostics**. The panel releases the cursor capture while open.

| Tab | What to try |
| --- | --- |
| **Player** | Check map, session mode, multiplayer role when available, and position. Save the current position as a map marker. Relocate on foot to the exact marker or first on-foot position. For a selected vehicle, the Trainer checks up to four nearby points using the game's clearance rules. |
| **Credits** | Use the amount stepper to set, add or spend credits. The panel reports the before and after balance when the next valid tick applies the operation. Zero is allowed only for a set operation. Use a separate test save because the native balance can persist. |
| **Weather** | Choose Dry, Rain or Snow, set rain and snow intensity separately in mm/h, adjust air temperature in °C, and set sun time with presets or the hour slider. Precipitation, temperature and sun time each have their own restore button. |
| **Vehicle** | Adjust the range, torque, RPM limit, gear ratios, tractive force or power where supported. Traction controls appear after a matching drive step. Leaving the seat clears live tuning. The same tab also contains **Model setup**, which adjusts model-wide configuration from 85% to 115% after restarting ModLoader. |
| **Delivery** | Choose a model that the game's catalogue makes available. Delivery uses the game's native rules. Placement supports 6 m ahead or explicit map coordinates. Use the return controls for individual Trainer vehicles or queue a return of all Trainer vehicles. Leave the driver's seat first. |
| **Paint** | Choose a model, part, and RGB color. For the six supported native palette models, **Apply color** changes the active session and **Apply and remember** updates the player profile. For Bandvagn, save or clear a part's model-wide color for the next ModLoader restart. The game's site configuration can override a native profile color on load. In-game rendering and profile reload verification are pending. |
| **HUD** | Hide the whole native HUD where supported, hide individual installed native slots, or select **Hide supported HUD**. **Restore HUD** releases the Trainer's overrides. The checkbox tracks the Trainer's own hide rule. Native conditions and other mods can also affect visibility. |

Panels and available options depend on game build and session. Closing the Trainer panel keeps the current settings. Disabling the mod and restarting releases its HUD, weather, sun time and vehicle overrides. Credit changes already saved in the game follow normal save behavior.

The Player tab saves positions for the current map. Teleport requests run on a simulation tick and require the local player to be on foot in eligible local gameplay. A marker targets its exact coordinates. A vehicle target tries up to four nearby positions over separate ticks, with the game's ground and collision checks for each position. The panel reports refusal details when available. It clears queued teleports and saved positions on map unload.

For **Bandvagn**, choose body, roof, stripe, or wheels in **Paint**, set the RGB values, and select **Save Bandvagn color for restart**. The Trainer stores these settings and patches the model configuration when the game reads it after restarting ModLoader. Changes apply to the model when the resource loads, including across world changes. Disable the Trainer and restart before joining multiplayer. Use **Clear Bandvagn color for restart** to remove a part's override. The wheel tint keeps the stock wheel selector. In-game rendering after restart still needs verification.

The HUD tab keeps track of hide requests made by the Trainer. Restore releases those requests individually and also releases the Trainer's whole-HUD feature request if it owns one. The game's own visibility rules and requests made by other mods continue to apply.

Model setup uses the game's machine TOML files through Dynamic Overlay. It covers 16 configurations on Steam build `27140130`. Pick-ups and tractors expose torque, traction-driven machines expose tractive force and power, the dirt bike and snowmobile expose thrust and power, and processing machines expose belt speed, travel speed and rated RPM. Select **Save setup for next restart** or **Restore model defaults after restart**. The panel reports when the resource callback runs and how many entries it changed or skipped. Other mods may also change the same configuration.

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
