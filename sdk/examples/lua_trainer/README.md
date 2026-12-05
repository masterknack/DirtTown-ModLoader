# Dirt Town Trainer

Drop the standalone ZIP or the `lua_trainer` folder into `Dirt Town/mods/`. Start through ModLoader in **Dynamic Overlay**, enable **Dirt Town Trainer** in **MODS**, and restart if you changed its enabled state. The panel opens when local gameplay begins. To reopen it during gameplay, press **Ctrl+Shift+J**. To use the **Trainer** button on the Mod Toolbar, first release the game cursor with **Ctrl+F12**. You can also reopen the panel from the Lua panel list in **MODS → Expert → Diagnostics**. The panel releases the cursor capture while open.

| Tab | What to try |
| --- | --- |
| **Player** | Check map and position on foot. Enter a vehicle and compare its speed and RPM. |
| **Credits** | Use the amount stepper to set, add or spend credits. The panel reports the before and after balance when the next valid tick applies the operation. Zero is allowed only for a set operation. Use a separate test save because the native balance can persist. |
| **Weather** | Choose Dry, Rain or Snow. Check live readings and select **Restore weather** to release this mod's override. |
| **Vehicle** | Select a drive range or adjust torque, RPM limit and gear ratios if the active vehicle supports them. Use the two restore buttons to release the corresponding settings. Leaving the driver's seat clears tuning through the native API. Drive range, wheel-drive torque and RPM limit, and gear ratios are checked separately. Machines without a compatible wheel drive keep their available readouts and range control. |
| **Delivery** | In an open area on a separate local save, select a Dirt bike, Pick-up or Loader. **Deliver to site** uses the site's delivery area. **Spawn 6 m ahead** asks the engine to place it in front of the player or occupied vehicle. Only one Trainer vehicle can be tracked at a time. Select **Return Trainer vehicle** to remove that exact vehicle. The button stays visible while the Trainer owns the returned ID. Leave the seat before requesting the return. Vehicles already on the map or spawned by another mod cannot be returned here. |
| **HUD** | Hide the whole native HUD where supported, hide individual installed native slots, or select **Hide supported HUD**. **Restore HUD** releases the Trainer's overrides. The checkbox tracks the Trainer's own hide rule. Native conditions and other mods can also affect visibility. |

Panels and available options depend on game build and session. Closing the Trainer panel keeps the current settings. Disabling the mod and restarting releases its HUD, weather and drivetrain overrides. Credit changes already saved in the game follow normal save behavior.

This example uses public Lua APIs. The native placement checks can reject the terrain or proximity to a machine. Return vehicles before unloading the map if you wish to remove them through the Trainer. Ownership expires on unload even if a vehicle remains in your save.
