# Example Lua World, Map & HUD

Copy this folder into `mods/` and start Dirt Town through ModLoader in Dynamic Overlay. Load a site to open **World & HUD** with the gameplay cursor enabled. To reopen the panel after closing it, press `Ctrl+F12` to enable the cursor and click **WORLD** in the Mod Toolbar.

- The panel shows the world clock, weather, camera, terrain, and map visibility when the game provides them. Snow is displayed in mm/h after converting the API's `snow_m_h` value from m/h.
- On a supported local session, use the temperature, rain, or snow buttons to request a weather override, then use **Restore weather**. Each request replaces this example's previous weather rule. The example uses `rain_mm_h = 20` for 20 mm/h of rain and `snow_m_h = 0.01` for 10 mm/h of snow. The weather cycle pauses automatically when setting these values. The actual simulated and visual effects remain dependent on the game.
- Add a marker at the position of the occupied vehicle or camera. **Remove marker** clears it.
- The panel lists the native elements drawn in the last frame. Use the individual **Hide** and **Show** buttons for the numbered tool belt, balance, and debug dump panel.
- Use **Select slot** to try other installed HUD controls. **Restore selected HUD slot** clears the example's changes to that slot.

See the [world, camera, map, and native HUD guide](../../docs/WORLD_MAP_HUD.md) for capability checks and API details.
