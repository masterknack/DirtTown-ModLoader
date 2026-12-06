if not dt.has("vehicle_lifecycle") or not dt.has("entity_api") or not dt.has("in_game_ui") then return end

local request, action, vehicle_id
local message = ""
local spawn_x, spawn_z
local placed = dt.has("vehicle_placement")
local selected = "dirtbike"

local function spawn(placement)
    action = "spawn"
    request, message = dt.vehicle.spawn(selected, placement)
end

dt.events.on("map_unloaded", function()
    request, action, vehicle_id, message = nil, nil, nil, ""
    spawn_x, spawn_z = nil, nil
end)

dt.events.on_frame(function()
    if not request then return end
    local status, value = dt.vehicle.result(request)
    if status == "pending" then return end
    request = nil
    if status == "done" then
        if action == "spawn" then
            vehicle_id = value
            message = "Vehicle spawned"
        else
            vehicle_id = nil
            message = "Vehicle sent back"
        end
    else
        if action == "remove" and (value == "vehicle_unavailable" or value == "vehicle_not_owned") then
            vehicle_id = nil
        end
        message = value or "Request expired"
    end
end)

dt.ui.panel("vehicle_delivery", "Vehicle Delivery", function(ui)
    ui.text(string.format("Machines on this map: %d", dt.entity.count()))
    ui.text("Vehicle tracking ends when the map unloads; the game controls saving.")
    if vehicle_id then
        local entity = dt.entity.get(vehicle_id)
        if entity then
            ui.text(string.format("%s at (%.1f, %.1f)", entity.name, entity.pos.x, entity.pos.z))
        end
    end
    local session = dt.has("game_session") and dt.game.session()
    if request then
        ui.text("Waiting for the simulation")
    elseif session and session.local_mutations == false then
        ui.text("Vehicle delivery and return require local gameplay.")
    elseif vehicle_id then
        if ui.button("Send vehicle back") then
            action = "remove"
            request, message = dt.vehicle.remove(vehicle_id)
            if not request and (message == "vehicle_not_owned" or message == "vehicle_unavailable") then
                vehicle_id = nil
            end
        end
    else
        if ui.button("Dirt bike", selected == "dirtbike") then selected = "dirtbike" end
        ui.same_line()
        if ui.button("Pick-up", selected == "truck") then selected = "truck" end
        ui.same_line()
        if ui.button("Loader", selected == "large_loader") then selected = "large_loader" end
        if ui.button("Deliver vehicle") then spawn(nil) end
        if placed and not request then
            if ui.button("Spawn in front") then spawn("in_front") end
            local map = dt.has("map_api") and dt.map.current()
            local bounds = map and map.bounds
            if bounds and not request then
                spawn_x = ui.slider("X", spawn_x or (bounds.min_x + bounds.max_x) / 2,
                                    bounds.min_x, bounds.max_x - bounds.cell_size, 1)
                spawn_z = ui.slider("Z", spawn_z or (bounds.min_z + bounds.max_z) / 2,
                                    bounds.min_z, bounds.max_z - bounds.cell_size, 1)
                if ui.button("Spawn at coordinates") then spawn({ x = spawn_x, z = spawn_z }) end
            end
        end
    end
    if message and message ~= "" then ui.text(message) end
end, { toolbar = "Delivery", anchor = "top_left", width = 300, open = false, auto_cursor = true,
        show_in = "gameplay" })
