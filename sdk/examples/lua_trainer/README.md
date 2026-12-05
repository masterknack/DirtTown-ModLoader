# Dirt Town Trainer

Drop the standalone ZIP or the `lua_trainer` folder into `Dirt Town/mods/`. Start through ModLoader in **Dynamic Overlay**, enable **Dirt Town Trainer** in **MODS**, and restart if you changed its enabled state. The panel opens when local gameplay begins. To reopen it, use **Ctrl+Shift+J** or **Trainer** on the Mod Toolbar. The panel releases the cursor capture while open.

| Tab | What to try |
| --- | --- |
| **Player** | Check map and position on foot. Enter a vehicle and compare its speed and RPM. |
| **Credits** | Use the amount stepper to set, add or spend credits. The panel reports the before and after balance when the next valid tick applies the operation. Zero is allowed only for a set operation. Use a separate test save because the native balance can persist. |
| **Weather** | Choose Dry, Rain or Snow. Check live readings and select **Restore weather** to release this mod's override. |
| **Vehicle** | Select a drive range or adjust torque, RPM limit and gear ratios if the active vehicle supports them. Use the two restore buttons to release the corresponding settings. Leaving the driver's seat clears tuning through the native API. |
| **HUD** | Hide individual installed native slots or select **Hide supported HUD**. **Restore HUD** releases the Trainer's overrides. The checkbox tracks the Trainer's own hide rule. Native conditions and other mods can also affect visibility. |

Panels and available options depend on game build and session. Closing the Trainer panel keeps the current settings. Disabling the mod and restarting releases its HUD, weather and drivetrain overrides. Credit changes already saved in the game follow normal save behavior.

This example uses existing public Lua APIs. The developer build adds the Trainer as an SDK consumer. Teleport, spawn and multiplayer are outside this first milestone.
