# World, Camera, Map, and Native HUD

These Lua APIs are available in Dynamic Overlay on Steam build `27140130`. Check each capability with `dt.has()` before using it. A supported capability can still have no current simulation data, such as at the main menu.

On full Steam build `27140130`, snapshots include map identity, map bounds, terrain height, simulation time and camera. Map rendering integration covers the minimap. This build also supports live weather and sky control.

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

`dt.map.current()` returns the active site's stable `id` (for example `"flower_hill"` from `sites/flower_hill/flower_hill.toml`), display `name` (for example `"Flower Hill"`), `resource` path when loaded from `data.pack`, `bounds`, and `loaded = true`. It returns `nil` at the main menu, during loading screens, or on unverified builds.

Mods can also subscribe to map lifecycle events via `dt.events.on(...)` (these names are reserved and cannot be spoofed with `dt.events.emit`):

- `map_loaded(map)` — fires once when a world simulation becomes active (`map.loaded == true`).
- `map_unloading(map)` — fires when leaving an active map for the main menu or switching maps (`map.loaded == false`).
- `map_unloaded(map)` — fires right after `map_unloading` once the previous map snapshot has been cleared (`map.loaded == false`).

Each listener receives a fresh deep copy of `{ id, name, resource?, bounds?, loaded }`.

## Map markers

`dt.map.set_marker(id, { x = ..., z = ..., label = ..., color = ... })` adds or updates a marker owned by the calling mod. Coordinates are in world meters. Use 1–64 ASCII letters, digits, or characters from `_.:-` for `id`. The label and color are optional. `dt.map.remove_marker(id)` returns whether it removed a marker. `dt.map.clear_markers()` returns the number removed. The game projects markers onto the map and minimap views that the verified build supports.

## Weather and environment

World time and weather use a verified simulation layout. On compatible builds with different executable hashes, terrain and camera probes can still activate independently. Camera mode can be `unknown` when its offset cannot be confirmed.

Each `dt.world.set_weather` call replaces the caller's weather rule. To release one weather field and retain another, submit the fields you still want. The next valid simulation tick restores fields with no remaining override to their captured game values. Other mods may still hold their own rules. A simulation wind control is currently unavailable.

Rain is specified in millimetres per hour (`rain_mm_h`, clamped to 0–200) and snow in metres per hour (`snow_m_h`, clamped to 0–5). For a UI showing snow in mm/h, divide by 1000 before passing it. Temperature is in degrees Celsius and is clamped to -50–60. Numeric values must be finite. Setting temperature or a precipitation rate pauses the weather cycle unless `cycle` is supplied explicitly. Setting a rate also derives the precipitation phase unless `precipitation` is supplied explicitly.

```lua
if dt.has("weather_control") then
    local ok, reason = dt.world.set_weather({
        temp_c = -2,
        rain_mm_h = 0,
        snow_m_h = 25 / 1000, -- 25 mm/h
    })
    if not ok then
        dt.warn("Weather update failed: " .. tostring(reason))
    end
end
```

Later, release temperature while retaining the two precipitation rates with `dt.world.set_weather({rain_mm_h = 0, snow_m_h = 25 / 1000})`. When the mod no longer needs its rule, call `dt.world.clear_weather()`.

`set_weather` returns `true` when the rule is accepted, or `false, reason` when the capability is unavailable. An empty table, a non-finite number, or an incorrect field type raises a Lua error. `clear_weather` returns whether the caller had a rule to clear. The [Trainer](../examples/lua_trainer/) demonstrates interactive controls and separate resets.

An explicit `dt.game.set_feature_enabled` override takes precedence for the `weather_cycle` and `weather_precipitation` flags. Clearing it returns control to the active weather override, or to the original game setting when there is no weather override.

## Native game HUD

`dt.hud.list()` gives the control slots whose hooks installed for the current session. The verified Steam build profiles (`27140130` and `27184849`) expose `vehicle_hud`, `minimap`, `mission_note`, `stick_card`, `brief`, `site_map`, `balance`, `truck_card`, `track_card`, `tool_belt`, and `debug_dump` (`11` slots on `27184849`; frame-1 `site_map` texture capture & `minimap` are exposed via `dt.map.textures()`, and `dt.map.markers()` reads active mod markers for custom circular HUDs such as `ui.map_circle`).

Use v0.8.10-dev4 or newer for `balance`. Earlier development builds could observe the balance window in `dt.hud.windows()` even when its control hook failed.

v0.8.10-dev3 adds `tool_belt` for the numbered tool icons and `debug_dump` for the panel showing the Debug dump button and F8 hint. You can hide or replace the tool belt. The game draws it directly, so `set_pos` returns false and `extend` returns nil for that slot. The debug dump control applies to the whole diagnostics panel when the game shows the dump button. Native keyboard bindings are handled separately.

Check `dt.has("native_hud_windows")` to use `dt.hud.windows()`. It returns the stable names of tracked native HUD elements drawn in the last rendered frame, including the tool belt. Duplicate draws appear once. The result can also include `station_board`, `pause_card`, `pause_menu`, `controls`, `keys`, `time_sheet`, `sell`, `notice`, `respawn`, and `recover`. Use `dt.hud.list()` before passing a name to a control function. A hidden or replaced original disappears from `dt.hud.windows()` when the next frame is sampled. The launcher logs each installed slot and any hook installation failures.

- `dt.hud.set_visible(name, false)` registers this mod's hide request. `dt.hud.set_visible(name, true)` releases this mod's hide request for that slot. Any other active hide request continues to hide it. `dt.hud.is_visible(name)` reports the effective mod override and returns false for an inactive slot. The game independently controls whether the element is drawn, so this value does not establish that it appeared on screen.
- `dt.hud.set_pos(name, { anchor = "top_right", x = -16, y = 16 })` moves an element by offsets from the chosen screen anchor (`offset_x` / `offset_y` are accepted as aliases for `x` / `y`). Pass `nil` to remove this mod's offset. The most recently registered position wins.
- `dt.hud.extend(name, function(ui) ... end)` appends content while the game draws the native element. `dt.hud.replace(name, function(ui) ... end)` substitutes a mod window. The last active replacement wins. Pass `nil` to remove this mod's replacement. Callback handles also work with `dt.events.off(handle)`.
- `dt.hud.clear(name)` removes this mod's visibility, position, and drawing overrides for a slot. Omit `name` to clear all its slots. Native content is restored when no other mod overrides it. `Ctrl+F11` temporarily disables mod HUD changes and markers.

The following pattern changes only the calling mod's visibility request. It leaves position and replacement callbacks for the slot intact.

```lua
if dt.has("native_hud_api") then
    for _, slot in ipairs(dt.hud.list()) do
        if slot == "minimap" then
            local accepted = dt.hud.set_visible(slot, false)
            if accepted then
                -- Later, release this mod's hide request.
                dt.hud.set_visible(slot, true)
            end
        end
    end
end
```

`dt.hud.clear(name)` removes the caller's position and drawing overrides as well as visibility, so use `set_visible(name, true)` when only the hide request should be released. The Trainer tracks its own hidden slots and releases them on **Restore HUD** or map unload. Game conditions and other mods can still keep an element hidden.

Draw callbacks have the same limits as UI panel callbacks. Three consecutive errors disable the callback. A replacement that cannot draw falls back to the native element. See the [example mod](../examples/lua_world_map_hud/) for controls you can exercise in a loaded game.
