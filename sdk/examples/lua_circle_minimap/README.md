# Circle Minimap (`circle-minimap`)

Standalone circular HUD minimap mod rendered inside a frameless overlay (`dt.ui.panel(..., { hud = true, frameless = true })`) using `ui.map_circle(...)` and live native texture capture.

## Features

- **Frame-1 Native Map Texture:** Captures the live `minimap` texture from frame 1 of gameplay (even when the stock minimap is hidden), and seamlessly upgrades to the ESC `site_map` topographic texture if opened.
- **Exact Map-Bounds Clipping:** Clips rendered geometry accurately at map borders with zero UV stretching or lens distortion near edges or wide zoom spans, showing a configurable solid or transparent background outside bounds.
- **Heading-Up or North-Up Rotation + Compass Ring:** Outer 360-degree compass dial with radial ticks and `N`/`E`/`S`/`W` markers, plus an optional live in-game clock (`HH:MM`) pill at the top.
- **Replaces Native Rectangular Minimap:** Automatically hides the stock `"minimap"` HUD slot via `dt.hud.set_visible("minimap", false)` while active, restoring it if disabled.
- **Flexible Positioning & In-Game Settings:** Open **MODS** (or **ESC -> MODS**) and click the gear icon next to **Circle Minimap** to choose any of the 6 screen anchors plus fine horizontal/vertical pixel offsets or custom `(X, Y)` coordinates, radius (`64-160 px`), zoom span (`60-420 m`), edge style, compass dial, clock, and overlays.

## Install

Drop `DirtTown-CircleMinimap-1.0.0.zip` (or this folder) into `<Dirt Town>/mods/` and launch with **DirtTown ModLoader**.
