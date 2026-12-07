# Dirt Town Trainer `1.0.1`

Repository: https://github.com/masterknack/DirtTown-Trainer · Nexus Mods: https://www.nexusmods.com/dirttown/mods/74

Drop `DirtTown-Trainer-1.0.1.zip` (or the `DirtTown-Trainer` folder) into `Dirt Town/mods/`. Start through ModLoader (`v0.8.12+`, `v0.8.13+` recommended for full `vehicle_hud` slot control) in **Dynamic Overlay**, enable **Dirt Town Trainer** in **MODS** (accessible from the Main Menu or in-game **ESC** pause menu), and restart if you changed its enabled state. You can also click the gear **`⚙ CONFIG`** button next to Dirt Town Trainer in **MODS** to adjust Trainer preferences (`dt.config`) at any time. The panel opens when local gameplay begins. To reopen it during gameplay, press **Ctrl+Shift+J**. To use the **Trainer** button on the Mod Toolbar, first release the game cursor with **Ctrl+F12**. You can also reopen the panel from the Lua panel list in **MODS → Expert → Diagnostics**. The panel releases the cursor capture while open.

| Tab | What to try |
| --- | --- |
| **Player** | Organized in framed cards (`ui.begin_card`) inside a top-level **TabView** (`ui.begin_tab_view`, live `FLY` / `LIVE` / count badges). View 2-column telemetry & session stats. Open the **Dynamic site map & radar** (`dt.ui.create_image` + C++ hillshaded `:blit_heightmap` + `ui.image` vector overlays) and click anywhere on the terrain to teleport (with occupied vehicle when seated). Toggle on-foot **Fly / No Clip** (`player_fly`, speed `2–120 m/s`, custom keybind), label persistent waypoint slots via `ui.combobox` + `ui.text_box`, and jump to or summon any machine from the searchable target ComboBox or **Vehicle roster** (`ui.table`). |
| **Credits** | View site economy KPIs in 2-column cards (`starting_balance`, `total_sales`, `recovery_paid`, `net_change`), bar chart (`ui.plot_bars`), segmented step picker (`ui.segmented`), and 3-column Set / Add / Spend actions. |
| **Weather** | Framed Weather & Sun cards with `ui.segmented` (`Dry | Rain | Snow`), rain/snow & temperature sliders, and `ui.presets` for daylight hours. |
| **Vehicle** | Segmented mode switcher (`Live | Model setup | Delivery`), live speed sparkline (`ui.plot_lines`), live drivetrain tuning (`range`, `top_speed` 50–150%, torque, RPM, gears, rimpull, power, bulk reset), and searchable `ui.combobox` for 16 restart-applied model setups. |
| **Delivery** | Delivered fleet `ui.combobox` + return controls, searchable `ui.combobox` quick pick & scrollable **Vehicle catalogue** (`ui.listbox`), and 2-column `ui.drag_number` Spawn X/Z coordinates. |
| **Paint** | Searchable model `ui.combobox`, `ui.text_box` part filter, scrollable `ui.listbox` for all 43 parts, `ui.color_picker`, and 2-column live / profile / Bandvagn-restart actions. |
| **HUD** | Framed Compact Telemetry HUD card + Native Game HUD card with scrollable `ui.multi_select` ListBox for all 9 native HUD slots. |

Panels and available options depend on game build and session. Closing the Trainer panel keeps the current settings. Disabling the mod and restarting releases its HUD, weather, sun time and vehicle overrides. Credit changes already saved in the game follow normal save behavior.

The Player tab saves positions for the current site. Teleport requests run on a simulation tick and require the local player to be on foot in eligible local gameplay. **Teleport options** exposes exact X/Z coordinates and three persistent waypoint slots per site. The game checks every destination against its terrain and collision rules. A marker targets its exact coordinates. A vehicle target tries up to four nearby positions over separate ticks, with the game's ground and collision checks for each position. The panel reports refusal details when available. **Undo last teleport** returns to the previous position after a successful move. A refusal preserves the undo entry, and map unload clears the undo history and pending requests. The optional undo shortcut defaults to Off and respects input capture. Waypoint slots remain available across restarts.

Bandvagn has separate body, roof, stripe and wheel settings under **Paint**. Save or clear a part and restart ModLoader. These settings patch the model configuration for all Bandvagn vehicles when the resource loads. They apply across world changes. Disable the Trainer and restart before joining multiplayer.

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
