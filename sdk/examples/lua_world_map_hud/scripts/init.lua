if not dt.has("in_game_ui") then return end

local has_world = dt.has("world_api")
local has_camera = dt.has("camera_api")
local has_map = dt.has("map_api")
local has_vehicle_hud = false
local slot = "vehicle_hud"
local terrain_height
local marker_active = false
local last_map_event = "none"

dt.events.on("map_loaded", function(map)
    last_map_event = "loaded " .. map.id
end)
dt.events.on("map_unloaded", function(map)
    last_map_event = "unloaded " .. map.id
    terrain_height = nil
end)

if dt.has("native_hud_api") then
    for _, name in ipairs(dt.hud.list()) do
        if name == slot then has_vehicle_hud = true end
    end
end

if has_world and has_camera and dt.has("tick_events") then
    dt.events.on_tick(function()
        local camera = dt.camera.get()
        terrain_height = camera and dt.world.height_at(camera.pos.x, camera.pos.z)
    end)
    dt.events.on("menu_enter", function() terrain_height = nil end)
end

dt.ui.panel("world_map_hud", "World & HUD", function(ui)
    local current_map = has_world and dt.map.current()
    local world = has_world and dt.world.time()
    local weather = has_world and dt.world.weather()
    local camera = has_camera and dt.camera.get()
    if current_map then
        ui.text(string.format("Map: %s (%s)", current_map.name, current_map.id))
    else
        ui.text("Map: none (" .. last_map_event .. ")", "muted")
    end
    if world then ui.text(string.format("World tick %d  |  %.1f s", world.tick, world.seconds)) end
    if weather then ui.text(string.format("Temperature %.1f C  |  Rain %.1f mm/h", weather.temp_c, weather.rain_mm_h)) end
    if camera then
        ui.text(string.format("%s camera  |  FOV %.1f", camera.mode, camera.fov))
        if has_world then
            ui.text(terrain_height and string.format("Terrain below camera %.2f m", terrain_height)
                or "Terrain height unavailable")
        end
    end
    if not world and not weather and not camera then ui.text("Waiting for simulation data", "muted") end

    if has_map then
        ui.text(dt.map.is_open() and "Site map open" or (dt.map.minimap_visible() and "Minimap visible" or "Map hidden"))
        if camera and ui.button("Mark camera position", marker_active) then
            marker_active = dt.map.set_marker("camera", { x = camera.pos.x, z = camera.pos.z, label = "Camera" })
        end
        if ui.button("Remove marker") then
            dt.map.remove_marker("camera")
            marker_active = false
        end
    end

    if has_vehicle_hud then
        ui.separator()
        if ui.button("Extend") then
            dt.hud.clear(slot)
            dt.hud.extend(slot, function(hud) hud.text("SDK example extension") end)
        end
        ui.same_line()
        if ui.button("Replace") then
            dt.hud.clear(slot)
            dt.hud.replace(slot, function(hud) hud.text("SDK example replacement") end)
        end
        if ui.button("Move") then
            dt.hud.clear(slot)
            dt.hud.set_pos(slot, { anchor = "top_center", x = 0, y = 32 })
        end
        ui.same_line()
        if ui.button("Hide") then dt.hud.set_visible(slot, false) end
        if ui.button("Restore vehicle HUD") then dt.hud.clear(slot) end
    end
end, { x = 24, y = 140, width = 320, open = true, toolbar = "WORLD", auto_cursor = true, show_in = "gameplay" })
