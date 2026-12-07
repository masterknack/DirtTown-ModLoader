# Circle Minimap (`circle-minimap`)

Standalone circular HUD minimap mod rendered inside a frameless overlay (`dt.ui.panel(..., { hud = true, frameless = true })`) using `ui.map_circle(...)` and live native texture capture.

## Features

- **Native Site Map & Live Minimap Textures:** Automatically prefers the topographic `site_map` texture (captured when opening ESC once per map session) and falls back seamlessly to the live `minimap` GPU texture from frame 1, or a radar grid when in menu.
- **Heading-Up or North-Up Rotation:** Rotate the circular map to follow the camera or active vehicle/player, or lock North (`N`) to the top.
- **Replaces Native Rectangular Minimap:** Automatically hides the stock `"minimap"` HUD slot via `dt.hud.set_visible("minimap", false)` while active, restoring it if disabled.
- **Live Overlays:** Displays the player directional chevron, nearby vehicles from `dt.vehicle.list()`, custom waypoints from `dt.map.markers()`, and a rim North badge.
- **In-Game Settings (Gear Button):** Open **MODS** (or **ESC -> MODS**) and click the gear icon next to **Circle Minimap** to adjust radius, zoom span (60-420 m), screen corner anchor, opacity, rotation mode, texture source, and overlays in real time.

## Install

Drop `DirtTown-CircleMinimap-1.0.0.zip` (or this folder) into `<Dirt Town>/mods/` and launch with **DirtTown ModLoader**.
