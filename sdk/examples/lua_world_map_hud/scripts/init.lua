if not dt.has("in_game_ui") then return end

local has_world = dt.has("world_api")
local has_camera = dt.has("camera_api")
local has_map = dt.has("map_api")
local has_weather_control = dt.has("weather_control")
local has_env_control = dt.has("env_control")
local has_hud_windows = dt.has("native_hud_windows")
local slots = dt.has("native_hud_api") and dt.hud.list() or {}
local supported = {}
for _, name in ipairs(slots) do supported[name] = true end
local slot_index = 1
local terrain_height
local marker_active = false
local last_map_event = "none"
local weather_status

dt.events.on("map_loaded", function(map)
    last_map_event = "loaded " .. map.id
end)
dt.events.on("map_unloaded", function(map)
    last_map_event = "unloaded " .. map.id
    terrain_height = nil
    weather_status = nil
end)

if has_world and has_camera and dt.has("tick_events") then
    dt.events.on_tick(function()
        local camera = dt.camera.get()
        terrain_height = camera and dt.world.height_at(camera.pos.x, camera.pos.z)
    end)
    dt.events.on("menu_enter", function() terrain_height = nil end)
end

dt.ui.panel("world_map_hud", "World & HUD", function(ui)
    local current_map = has_map and dt.map.current()
    local world = has_world and dt.world.time()
    local weather = has_world and dt.world.weather()
    local camera = has_camera and dt.camera.get()
    if current_map then
        ui.text(string.format("Map: %s (%s)", current_map.name, current_map.id))
    else
        ui.text("Map: none (" .. last_map_event .. ")", "muted")
    end
    if world then ui.text(string.format("World tick %d  |  %.1f s", world.tick, world.seconds)) end
    if weather then
        ui.text(string.format("Temperature %.1f C  |  Rain %.1f mm/h  |  Snow %.1f mm/h",
            weather.temp_c, weather.rain_mm_h, weather.snow_m_h * 1000))
    end
    if weather and has_weather_control then
        local options
        if ui.button("Set temperature to 22 C") then options = {temp_c = 22} end
        if ui.button("Set rain to 20 mm/h") then options = {rain_mm_h = 20, snow_m_h = 0} end
        if ui.button("Set snow to 10 mm/h") then options = {rain_mm_h = 0, snow_m_h = 0.01} end
        if options then
            local ok, reason = dt.world.set_weather(options)
            weather_status = ok and "Weather override requested." or ("Weather rejected: " .. tostring(reason))
        end
        if ui.button("Restore weather") then
            dt.world.clear_weather()
            weather_status = "Weather override released."
        end
        if weather_status then ui.text(weather_status) end
    end
    local env = has_env_control and dt.world.env()
    if env then
        ui.text(string.format("Sun %.1fh  |  Clouds %.0f%%", env.sun_hour, env.cloud_coverage * 100))
        if ui.button("Set noon") then dt.world.set_env({sun_hour = 12.5, day_minutes = 0}) end
        if ui.button("Restore sky") then dt.world.clear_env() end
    end
    if camera then
        ui.text(string.format("%s camera  |  FOV %.1f", camera.mode, camera.fov))
        if has_world then
            ui.text(terrain_height and string.format("Terrain below camera %.2f m", terrain_height)
                or "Terrain height unavailable")
        end
    end
    if not world and not weather and not camera then ui.text("Waiting for simulation data", "muted") end

    if has_map then
        local active_veh = dt.has("vehicle_api") and dt.vehicle.active() or nil
        local marker_pos = active_veh and active_veh.pos or (camera and camera.pos or nil)
        local marker_label = active_veh and "Vehicle" or "Camera"
        ui.text(dt.map.is_open() and "Site map open" or (dt.map.minimap_visible() and "Minimap visible" or "Map hidden"))
        if marker_pos and ui.button("Mark " .. marker_label .. " position", marker_active) then
            marker_active = dt.map.set_marker("player_pin", { x = marker_pos.x, z = marker_pos.z, label = marker_label })
        end
        if ui.button("Remove marker") then
            dt.map.remove_marker("player_pin")
            marker_active = false
        end
    end

    if has_hud_windows then
        ui.separator()
        local drawn = dt.hud.windows()
        ui.text(#drawn > 0 and ("Native windows: " .. table.concat(drawn, ", "))
            or "No tracked native windows", "muted")
    end

    if #slots > 0 then
        ui.separator()
        for _, name in ipairs({"tool_belt", "balance", "debug_dump"}) do
            if supported[name] then
                local visible = dt.hud.is_visible(name)
                if ui.button((visible and "Hide " or "Show ") .. name) then
                    dt.hud.set_visible(name, not visible)
                end
            elseif has_hud_windows then
                ui.text(name .. " control unavailable", "muted")
            end
        end
        if ui.button("Select slot: " .. slots[slot_index]) then
            slot_index = slot_index % #slots + 1
        end
        local slot = slots[slot_index]
        if slot ~= "tool_belt" then
            if ui.button("Extend") then
                dt.hud.clear(slot)
                dt.hud.extend(slot, function(hud) hud.text("SDK example extension") end)
            end
            ui.same_line()
        end
        if ui.button("Replace") then
            dt.hud.clear(slot)
            dt.hud.replace(slot, function(hud) hud.text("SDK example replacement") end)
        end
        if slot ~= "tool_belt" then
            if ui.button("Move") then
                dt.hud.clear(slot)
                dt.hud.set_pos(slot, { anchor = "top_center", x = 0, y = 32 })
            end
            ui.same_line()
        end
        if ui.button("Hide") then dt.hud.set_visible(slot, false) end
        if ui.button("Restore selected HUD slot") then dt.hud.clear(slot) end
    end
end, { x = 24, y = 140, width = 320, open = true, toolbar = "WORLD", auto_cursor = true, show_in = "gameplay" })
