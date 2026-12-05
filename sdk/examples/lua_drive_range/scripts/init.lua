if not dt.has("in_game_ui") or not (dt.has("vehicle_tuning") or dt.has("vehicle_physics")) then return end

local last_error

local function request(id, property, value)
    local accepted, reason = dt.vehicle.set(id, property, value)
    last_error = not accepted and (reason or "Tuning request failed") or nil
end

dt.ui.panel("drive_range", "Drive Range", function(ui)
    local vehicle = dt.vehicle.active()
    if not vehicle then
        ui.text("Take the controls of a vehicle.")
        return
    end

    ui.text(vehicle.name)
    if vehicle.range and vehicle.range_count and vehicle.range_count > 1 then
        ui.text(string.format("Range %d/%d", vehicle.range, vehicle.range_count))
        for i = 1, vehicle.range_count do
            if i > 1 then ui.same_line() end
            if ui.button(tostring(i), i == vehicle.range) then request(vehicle.id, "range", i) end
        end
        if ui.button("Use game setting") then request(vehicle.id, "range", nil) end
    end

    local physics = vehicle.physics
    if physics then
        ui.separator()
        ui.text(string.format("Torque %.0f Nm  |  Limit %.0f RPM", physics.engine_torque, physics.engine_max_rpm))
        if physics.gear_ratio_scale then ui.text(string.format("Gear ratios %.2fx", physics.gear_ratio_scale)) end
        if physics.drive_force then ui.text(string.format("Drive force %.0f N", physics.drive_force)) end
        if ui.button("Torque +20%") then request(vehicle.id, "engine_torque", physics.stock_engine_torque * 1.2) end
        if ui.button("RPM limit +10%") then request(vehicle.id, "engine_max_rpm", physics.stock_engine_max_rpm * 1.1) end
        if physics.gear_ratio_scale and ui.button("Gear ratios +10%") then
            request(vehicle.id, "gear_ratio_scale", 1.1)
        end
        if ui.button("Reset physics") then
            local properties = {"engine_torque", "engine_max_rpm"}
            if physics.gear_ratio_scale then properties[3] = "gear_ratio_scale" end
            for _, property in ipairs(properties) do
                request(vehicle.id, property, nil)
                if last_error then break end
            end
        end
    elseif dt.has("vehicle_physics") then
        ui.text("Engine tuning unavailable for this vehicle.", "muted")
    end
    if last_error then ui.text(last_error, "warn") end
end, { toolbar = "Range", anchor = "top_left", width = 365, open = false, show_in = "gameplay" })
