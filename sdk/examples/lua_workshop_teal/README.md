# Workshop Teal

Experimental Lua addon that registers a teal swatch through `dt.paint.add` in Dynamic Overlay.

## Test on Steam build 27140130

1. Replace the previous Workshop Teal ZIP with the new one and run ModLoader `0.8.10-dev6` or newer in Dynamic Overlay. Confirm the mod is enabled in **MODS**.
2. Load a separate local test save. Open the **Forward Station → Paint Shop** for an existing vehicle. The custom teal should appear in a new row under the two black stock swatches.
3. Select a panel and the new swatch. Check that the preview updates. Press **Paint it**, verify the vehicle color and the normal charge, then save and reload.
4. Disable the addon, restart ModLoader and reload the test save. Verify the extra swatch disappears, the save still loads, and the vehicle can be repainted with a stock color.
