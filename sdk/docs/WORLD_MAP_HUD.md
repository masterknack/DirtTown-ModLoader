# World, Camera, Map, and Native HUD

These Lua APIs are available in Dynamic Overlay starting with `v0.8.8-dev1`. Check each capability with `dt.has()` before using it. A supported capability can still have no current simulation data, such as at the main menu.

On full Steam build `27140130`, snapshots include map identity, map bounds, terrain height, simulation time and camera. Map rendering integration covers the minimap. The native HUD slots reported by `dt.hud.list()` are the minimap and vehicle panel. This build also supports live weather and sky control.

```lua
if dt.has("camera_api") and dt.has("world_api") then
    dt.events.on_tick(function()
        local camera = dt.camera.get()
        local height = camera and dt.world.height_at(camera.pos.x, camera.pos.z)
        -- Use height when it is available.
    end)
end
```

| Capability | API | Result |
| --- | --- | --- |
| `world_api` | `dt.world.time()` | `{ tick, seconds, dt }` for the latest simulation snapshot, or `nil`. |
| `world_api` | `dt.world.weather()` | `{ temp_c, rain_mm_h, snow_m_h, raining, snowing, cycle, precipitation, overridden }`, or `nil`. |
| `weather_control` | `dt.world.set_weather(opts)`, `dt.world.clear_weather()` | Temporarily overrides live session weather (`temp_c`, `rain_mm_h`, `snow_m_h`, `cycle`, `precipitation`) with safe clamping and automatic rollback on clear or mod unload. |
| `env_control` | `dt.world.env()`, `dt.world.set_env(opts)`, `dt.world.clear_env()` | Reads and temporarily overrides live sky/sun/cloud/night settings (`sun_hour`, `sun_azimuth_deg`, `sun_latitude_deg`, `day_minutes`, `cloud_coverage`, `cloud_height`, `cloud_shadow`, `night_stars`, `night_cycle_minutes`) on the active `Look` state with automatic rollback. |
| `world_api` | `dt.world.height_at(x, z)` | Elevation in meters during a gameplay tick callback. The game terrain fallback applies outside the active heightmap. Returns `nil` outside the tick. Cache the value if a frame callback or panel needs it. |
| `camera_api` | `dt.camera.get()` | `{ pos, dir, fov, yaw, pitch, roll, near, mode }`, or `nil`. Vectors use `x`, `y`, `z`. FOV is in degrees, orientation angles are in radians. |
| `map_api` | `dt.map.bounds()` | `{ min_x, min_z, max_x, max_z, size_x, size_z, cell_size }` in meters, or `nil`. |
| `world_api` | `dt.map.current()` | `{ id, name, resource?, bounds?, loaded }` for the active loaded map, or `nil` in menus, loading screens, or unsupported builds. |
| `map_api` | `dt.map.is_open()`, `dt.map.minimap_visible()` | Whether the game drew the map or minimap for the current render frame. |

## Active map identity & lifecycle

`dt.map.current()` returns the active site's stable `id` (for example `"demo2"` from `sites/demo2/demo2.toml`), display `name` (for example `"Flower Hill"`), `resource` path when loaded from `data.pack`, `bounds`, and `loaded = true`. It returns `nil` at the main menu, during loading screens, or on unverified builds.

Mods can also subscribe to map lifecycle events via `dt.events.on(...)` (these names are reserved and cannot be spoofed with `dt.events.emit`):

- `map_loaded(map)` — fires once when a world simulation becomes active (`map.loaded == true`).
- `map_unloading(map)` — fires when leaving an active map for the main menu or switching maps (`map.loaded == false`).
- `map_unloaded(map)` — fires right after `map_unloading` once the previous map snapshot has been cleared (`map.loaded == false`).

Each listener receives a fresh deep copy of `{ id, name, resource?, bounds?, loaded }`.

## Map markers

`dt.map.set_marker(id, { x = ..., z = ..., label = ..., color = ... })` adds or updates a marker owned by the calling mod. Coordinates are in world meters. Use 1–64 ASCII letters, digits, or characters from `_.:-` for `id`. The label and color are optional. `dt.map.remove_marker(id)` returns whether it removed a marker. `dt.map.clear_markers()` returns the number removed. The game projects markers onto the map and minimap views that the verified build supports.

World time and weather use a verified simulation layout. On compatible builds with different executable hashes, terrain and camera probes can still activate independently. Camera mode can be `unknown` when its offset cannot be confirmed.

An explicit `dt.game.set_feature_enabled` override takes precedence for the `weather_cycle` and `weather_precipitation` flags. Clearing it returns control to the active weather override, or to the original game setting when there is no weather override.

## Native game HUD

`dt.hud.list()` gives the available slots. On the verified build these can include `vehicle_hud`, `mission_note`, `minimap`, `stick_card`, `brief`, and `site_map`.

- `dt.hud.set_visible(name, visible)` changes this mod's visibility override. Any active hide request hides the element. `dt.hud.is_visible(name)` reports the effective override for a supported slot. The game controls when it draws the element.
- `dt.hud.set_pos(name, { anchor = "top_right", x = -16, y = 16 })` moves an element by offsets from the chosen screen anchor (`offset_x` / `offset_y` are accepted as aliases for `x` / `y`). Pass `nil` to remove this mod's offset. The most recently registered position wins.
- `dt.hud.extend(name, function(ui) ... end)` appends content while the game draws the native element. `dt.hud.replace(name, function(ui) ... end)` substitutes a mod window. The last active replacement wins. Pass `nil` to remove this mod's replacement. Callback handles also work with `dt.events.off(handle)`.
- `dt.hud.clear(name)` removes this mod's visibility, position, and drawing overrides for a slot. Omit `name` to clear all its slots. Native content is restored when no other mod overrides it. `Ctrl+F11` temporarily disables mod HUD changes and markers.

Draw callbacks have the same limits as UI panel callbacks. Three consecutive errors disable the callback. A replacement that cannot draw falls back to the native element. See the [example mod](../examples/lua_world_map_hud/) for controls you can exercise in a loaded game.
