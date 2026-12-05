if not dt.has("in_game_ui") then
    dt.warn("Dirt Town Trainer needs the in-game UI capability.")
    return
end

local pages = {"Player", "Credits", "Weather", "Vehicle", "Delivery", "HUD"}
local has_setup = dt.has("toml_doc") and dt.has("storage")
if has_setup then pages[#pages + 1] = "Vehicle setup" end
local page = pages[1]
local status, status_color
local amount, amount_step = 100, 100
local pending_credits
local delivery_request, delivered_vehicle
local delivery_class, delivery_page = 1, 1
local delivery_classes = {
    {id = "dirtbike", label = "Dirt bike"},
    {id = "truck", label = "Pick-up"},
    {id = "large_loader", label = "Loader"},
    {id = "medium_loader", label = "Medium loader"},
    {id = "excavator", label = "Excavator"},
    {id = "dozer", label = "Dozer"},
    {id = "compactor", label = "Compactor"},
    {id = "hauler", label = "Hauler"},
    {id = "hooklift", label = "Hooklift"},
    {id = "tractor", label = "Tractor"},
    {id = "bandvagn", label = "Bandvagn"},
    {id = "snowmobile", label = "Snowmobile"},
}
local delivery_available = dt.has("vehicle_lifecycle") and dt.has("vehicle_api")
local native_hud_feature = "hide_native_hud"
local slots = dt.has("native_hud_api") and dt.hud.list() or {}
local hidden = {}
local has_credits = dt.has("economy_api") and dt.has("tick_events")
local amount_steps = {0.01, 1, 100, 1000}
local weather_presets = {
    {label = "Dry", options = {temp_c = 20, rain_mm_h = 0, snow_m_h = 0}},
    {label = "Rain", options = {temp_c = 12, rain_mm_h = 5, snow_m_h = 0}},
    {label = "Snow", options = {temp_c = -5, rain_mm_h = 0, snow_m_h = 0.005}},
}
local daylight_presets = {
    {label = "Morning", hour = 8}, {label = "Noon", hour = 12},
    {label = "Afternoon", hour = 16}, {label = "Midnight", hour = 0},
}
local sun_hour

local rpm = {label = "RPM limit", key = "drive.engine_max_rpm", floor = "drive.engine_min_rpm"}
local wheel = {{label = "Torque", key = "drive.engine_torque"},
    {label = "Speed limit", key = "drive.max_speed"}, rpm}
local traction = {{label = "Tractive force", key = "drive.rimpull"},
    {label = "Power", key = "drive.power"}, {label = "Speed limit", key = "drive.top_speed"}, rpm}
local processing = {{label = "Belt speed", key = "run.belt_speed"},
    {label = "Travel speed", key = "run.walk_mps"},
    {label = "Rated RPM", key = "engine.rated_rpm", floor = "engine.stall_rpm"}}
local setups = {
    {id = "truck", label = "Pick-up", fields = wheel},
    {id = "hooklift", label = "Hooklift", fields = wheel},
    {id = "tractor", label = "Tractor", fields = wheel},
    {id = "tractor_terror", label = "Tractor Terror", fields = {wheel[1], wheel[2]}},
    {id = "hauler", label = "Hauler", fields = traction},
    {id = "large_loader", label = "Large loader", fields = traction},
    {id = "medium_loader", label = "Medium loader", fields = traction},
    {id = "compactor", label = "Compactor", fields = traction},
    {id = "bandvagn", label = "Bandvagn", fields = traction},
    {id = "dozer", label = "Dozer", fields = traction},
    {id = "excavator", label = "Excavator", fields = traction},
    {id = "feeder", label = "Feeder", fields = traction},
    {id = "dirtbike", label = "Dirt bike", fields = {
        {label = "Thrust", key = "dirtbike.thrust"}, {label = "Power", key = "dirtbike.power"}, rpm}},
    {id = "snowmobile", label = "Snowmobile", fields = {
        {label = "Thrust", key = "snowmobile.thrust"}, {label = "Power", key = "snowmobile.power"},
        {label = "Speed limit", key = "snowmobile.top_speed"}, rpm}},
    {id = "screener", label = "Screener", fields = processing},
    {id = "wheeled_crusher", label = "Wheeled crusher", fields = processing},
}
local setup_index = 1
local min_percent, max_percent = 85, 115

local function safe_percent(value)
    if type(value) == "number" and value >= min_percent and value <= max_percent then
        return value
    end
    return 100
end

if has_setup then
    for _, setup in ipairs(setups) do
        setup.storage_key = "vehicle_setup_" .. setup.id
        local saved = dt.storage.get(setup.storage_key)
        local startup = {}
        setup.draft = {}
        local has_changes = false
        for _, field in ipairs(setup.fields) do
            local percent = safe_percent(type(saved) == "table" and saved[field.key])
            startup[field.key], setup.draft[field.key] = percent, percent
            has_changes = has_changes or percent ~= 100
        end
        if has_changes then
            setup.feedback = "Saved setup is waiting for the game to read this model."
            dt.on_toml("machines/" .. setup.id .. ".toml", function(doc)
                local applied, skipped = 0, 0
                for _, field in ipairs(setup.fields) do
                    local percent = startup[field.key]
                    if percent ~= 100 then
                        local base = doc:get(field.key)
                        local floor = field.floor and doc:get(field.floor)
                        local tuned = type(base) == "number" and base * (percent / 100)
                        if tuned and tuned > 0 and tuned < math.huge
                            and (not field.floor or (type(floor) == "number" and tuned > floor)) then
                            doc:set(field.key, tuned)
                            applied = applied + 1
                        else
                            skipped = skipped + 1
                        end
                    end
                end
                setup.feedback = string.format("Resource read: %d fields tuned, %d skipped.", applied, skipped)
                dt.log(setup.label .. " setup: " .. setup.feedback)
            end)
        end
    end
end
local hud_names = {
    balance = "Balance", brief = "Brief", debug_dump = "Debug dump", minimap = "Minimap",
    mission_note = "Mission note", site_map = "Site map", stick_card = "Stick card",
    tool_belt = "Tool belt", track_card = "Track card", truck_card = "Truck card",
    vehicle_hud = "Vehicle HUD",
}

local function report(text, ok)
    status, status_color = text, ok and "ok" or "warn"
end

local function local_player()
    return dt.has("player_api") and dt.player.current() or nil
end

local function clear_session()
    pending_credits, status = nil, nil
    sun_hour = nil
    if #slots > 0 then dt.hud.clear() end
    if dt.has("game_features") and dt.game.feature(native_hud_feature) then
        dt.game.clear_feature(native_hud_feature)
    end
    hidden = {}
    if dt.has("weather_control") then dt.world.clear_weather() end
    if dt.has("env_control") then dt.world.clear_env() end
end

dt.events.on("map_unloading", clear_session)
dt.events.on("menu_enter", clear_session)
dt.events.on("loading_enter", clear_session)

if has_credits then
    dt.events.on_tick(function()
        if not pending_credits then return end
        local request = pending_credits
        pending_credits = nil
        local before = dt.economy.balance()
        if before == nil then
            report("Credit change cancelled. Local balance unavailable.", false)
            return
        end
        local after, reason = request.apply(request.amount)
        if after == nil then
            report(reason == "insufficient_funds" and "Not enough credits."
                or "Credit change rejected: " .. tostring(reason), false)
        else
            report(string.format("Balance: %.2f to %.2f credits", before, after), true)
        end
    end)
end

local function draw_player(ui)
    local map = dt.has("map_api") and dt.map.current()
    if map then
        ui.text(string.format("Map: %s (%s)", map.name, map.id))
    else
        ui.text("Current map unavailable.", "muted")
    end
    local player = local_player()
    if not player then
        ui.text("Local player snapshot unavailable.", "muted")
        return
    end
    ui.text(player.mode == "seated" and ("Driving " .. player.name) or "On foot")
    ui.text(string.format("Position (m): X %.1f  Y %.1f  Z %.1f", player.pos.x, player.pos.y, player.pos.z))
    ui.text(string.format("Speed: %.1f km/h  |  Heading: %.0f deg",
        player.speed_kmh, math.deg(player.yaw) % 360))
    ui.text(string.format("Velocity (m/s): X %.1f  Y %.1f  Z %.1f", player.vel.x, player.vel.y, player.vel.z))
    if player.mode == "seated" then
        ui.text(player.rpm and string.format("Engine: %.0f RPM", player.rpm) or "Engine RPM unavailable.")
    end
end

local function queue_credits(apply, allow_zero)
    if amount ~= amount or amount < 0 or amount > 1000000000 or (amount == 0 and not allow_zero) then
        report(allow_zero and "Enter an amount from 0 to 1,000,000,000."
            or "Enter a positive amount up to 1,000,000,000.", false)
        return
    end
    pending_credits = {apply = apply, amount = amount}
    report("Credit change queued for the next gameplay tick.", true)
end

local function draw_credits(ui)
    local balance = has_credits and dt.economy.balance() or nil
    if balance == nil then
        ui.text("Credit controls require a supported local game.", "muted")
        return
    end
    ui.text(string.format("Balance: %.2f credits", balance))
    ui.text("Credit changes can persist in your save.", "muted")
    for i, step in ipairs(amount_steps) do
        if i > 1 then ui.same_line() end
        if ui.button("Step " .. step, step == amount_step) then amount_step = step end
    end
    amount = ui.slider("Amount", amount, 0, 1000000000, amount_step)
    if ui.button("Use current balance") then
        amount = balance
        if balance % 1 ~= 0 then amount_step = 0.01 end
    end
    ui.same_line()
    if ui.button("Zero amount") then amount = 0 end
    if pending_credits then return end
    if ui.button("Set balance") then queue_credits(dt.economy.set_balance, true) end
    ui.same_line()
    if ui.button("Add credits") then queue_credits(dt.economy.add, false) end
    ui.same_line()
    if ui.button("Spend credits") then queue_credits(dt.economy.spend, false) end
end

local function draw_time_of_day(ui)
    local env = dt.has("env_control") and dt.world.env()
    if not (env and local_player()) then return end
    ui.separator()
    local minutes = math.floor(env.sun_hour * 60) % 1440
    ui.text(string.format("Sun time: %02d:%02d", minutes // 60, minutes % 60))
    for i, preset in ipairs(daylight_presets) do
        if i > 1 then ui.same_line() end
        if ui.button(preset.label) then
            sun_hour = preset.hour
            local ok, reason = dt.world.set_env({sun_hour = sun_hour})
            report(ok and ("Sun time requested: " .. preset.label) or tostring(reason), ok)
        end
    end
    sun_hour = ui.slider("Sun hour", sun_hour or env.sun_hour % 24, 0, 23.75, 0.25)
    if ui.button("Set sun time") then
        local ok, reason = dt.world.set_env({sun_hour = sun_hour})
        report(ok and "Sun time requested." or tostring(reason), ok)
    end
    ui.same_line()
    if ui.button("Restore sun time") then
        dt.world.clear_env()
        sun_hour = nil
        report("Trainer sun override released.", true)
    end
end

local function draw_weather(ui)
    local weather = dt.has("world_api") and dt.world.weather()
    if weather then
        ui.text(string.format("%.1f C  |  Rain %.1f mm/h  |  Snow %.1f mm/h",
            weather.temp_c, weather.rain_mm_h, weather.snow_m_h * 1000))
    end
    if not (dt.has("weather_control") and weather and local_player()) then
        ui.text("Weather controls require a supported local game.", "muted")
    else
        for i, preset in ipairs(weather_presets) do
            if i > 1 then ui.same_line() end
            if ui.button(preset.label) then
                local ok, reason = dt.world.set_weather(preset.options)
                report(ok and ("Weather requested: " .. preset.label) or tostring(reason), ok)
            end
        end
        if ui.button("Restore weather") then
            dt.world.clear_weather()
            report("Trainer weather override released.", true)
        end
    end
    draw_time_of_day(ui)
end

local function draw_setup(ui)
    ui.text("Model-wide setup for local play. Changes apply after restarting ModLoader.", "muted")
    if not local_player() then
        ui.text("Open a supported local game to edit a setup.", "muted")
        return
    end
    if ui.button("Previous model") then setup_index = (setup_index - 2) % #setups + 1 end
    ui.same_line()
    if ui.button("Next model") then setup_index = setup_index % #setups + 1 end
    local setup = setups[setup_index]
    ui.text(string.format("%s (%d / %d)", setup.label, setup_index, #setups))
    ui.text("100% leaves the current configuration unchanged.", "muted")
    for _, field in ipairs(setup.fields) do
        setup.draft[field.key] = ui.slider(field.label .. " (%)", setup.draft[field.key],
            min_percent, max_percent, 5)
    end
    local save = ui.button("Save setup for next restart")
    local reset = ui.button("Restore model defaults after restart")
    if reset or save then
        local values
        if save and not reset then values = setup.draft end
        if dt.storage.set(setup.storage_key, values) then
            if reset then
                for _, field in ipairs(setup.fields) do setup.draft[field.key] = 100 end
            end
            local ok = dt.storage.save()
            report(ok and "Setup saved. Restart ModLoader to apply." or "Could not write setup to disk.", ok)
        else
            report("Could not save this vehicle setup.", false)
        end
    end
    if setup.feedback then ui.text(setup.feedback, "muted") end
end

local function set_vehicle(vehicle, property, value)
    local ok, reason = dt.vehicle.set(vehicle.id, property, value)
    report(ok and "Vehicle setting accepted." or ("Vehicle setting rejected: " .. tostring(reason)), ok)
    return ok
end

local function draw_vehicle(ui)
    local vehicle = dt.has("vehicle_api") and dt.vehicle.active()
    if not vehicle then
        ui.text("Take the controls of a vehicle.", "muted")
        return
    end
    ui.text(string.format("%s  |  %.1f km/h", vehicle.name, vehicle.speed_kmh))
    if vehicle.rpm then ui.text(string.format("Engine: %.0f RPM", vehicle.rpm)) end
    if vehicle.top_speed then
        ui.text(string.format("Configured speed: %.1f km/h", vehicle.top_speed * 3.6))
    end
    if not local_player() then
        ui.text("Vehicle tuning requires local gameplay.", "muted")
        return
    end
    local has_range = dt.has("vehicle_tuning") and vehicle.range and vehicle.range >= 1
        and vehicle.range_count and vehicle.range_count > 1
    if has_range then
        local range, changed = ui.slider("Drive range", vehicle.range, 1, math.min(vehicle.range_count, 32), 1)
        if changed then set_vehicle(vehicle, "range", range) end
        if ui.button("Restore drive range") then set_vehicle(vehicle, "range", nil) end
    else
        ui.text("Drive range tuning unavailable for this machine.", "muted")
    end
    local physics = dt.has("vehicle_physics") and vehicle.physics
    if not physics then
        if vehicle.rpm_max then
            ui.text(string.format("Engine limit: %.0f RPM (read-only)", vehicle.rpm_max), "muted")
        end
        ui.text("Live torque and RPM-limit tuning requires a supported wheel drive.", "muted")
        if has_setup then ui.text("Use Vehicle setup for model-wide tuning.", "muted") end
        return
    end
    ui.text(string.format("Torque %.0f Nm  |  Limit %.0f RPM", physics.engine_torque, physics.engine_max_rpm))
    if ui.button("Torque +20%") then set_vehicle(vehicle, "engine_torque", physics.stock_engine_torque * 1.2) end
    ui.same_line()
    if ui.button("RPM limit +10%") then set_vehicle(vehicle, "engine_max_rpm", physics.stock_engine_max_rpm * 1.1) end
    if physics.gear_ratio_scale then
        if ui.button("Gear ratios +10%") then set_vehicle(vehicle, "gear_ratio_scale", 1.1) end
    else
        ui.text("Gear ratio tuning unavailable for this machine.", "muted")
    end
    if ui.button("Restore engine tuning") then
        local ok_torque, torque_error = dt.vehicle.set(vehicle.id, "engine_torque", nil)
        local ok_rpm, rpm_error = dt.vehicle.set(vehicle.id, "engine_max_rpm", nil)
        local ok_gears, gears_error = true, nil
        if physics.gear_ratio_scale then
            ok_gears, gears_error = dt.vehicle.set(vehicle.id, "gear_ratio_scale", nil)
        end
        local restored = ok_torque and ok_rpm and ok_gears
        report(restored and "Engine tuning released." or
            ("Restore incomplete: " .. tostring(torque_error or rpm_error or gears_error)), restored)
    end
end

local function queue_delivery(action, id, reason)
    if id then
        delivery_request = {action = action, id = id}
        report("Waiting for the simulation.", true)
    else
        report("Vehicle request rejected: " .. tostring(reason), false)
    end
end

if delivery_available then
    dt.events.on("map_unloaded", function()
        delivery_request, delivered_vehicle = nil, nil
    end)
    dt.events.on_frame(function()
        if not delivery_request then return end
        local action = delivery_request.action
        local state, value = dt.vehicle.result(delivery_request.id)
        if state == "pending" then return end
        delivery_request = nil
        if state == "done" then
            delivered_vehicle = action == "spawn" and value or nil
            report(action == "spawn" and "Vehicle ready." or "Vehicle returned.", true)
        else
            if action == "remove" and (value == "vehicle_unavailable" or value == "vehicle_not_owned") then
                delivered_vehicle = nil
            end
            report("Vehicle request failed: " .. tostring(value or "request expired"), false)
        end
    end)
end

local function draw_delivery(ui)
    if not delivery_available then
        ui.text("Vehicle delivery unavailable on this build.", "muted")
        return
    end
    if delivery_request then
        ui.text("Waiting for the simulation.", "muted")
        return
    end
    if delivered_vehicle then
        local vehicle = dt.vehicle.get(delivered_vehicle)
        if vehicle then
            ui.text(string.format("%s at X %.1f  Z %.1f", vehicle.name, vehicle.pos.x, vehicle.pos.z))
            if vehicle.active then
                ui.text("Leave the driver's seat before returning the vehicle.", "muted")
            end
        else
            ui.text("Waiting for the vehicle readout.", "muted")
        end
        if ui.button("Return Trainer vehicle") then
            local player = local_player()
            if not player then
                report("Return requires an active local game.", false)
            elseif (vehicle and vehicle.active) or (player.mode == "seated" and player.id == delivered_vehicle) then
                report("Leave the driver's seat before returning the vehicle.", false)
            else
                local request, reason = dt.vehicle.remove(delivered_vehicle)
                if reason == "vehicle_not_owned" then delivered_vehicle = nil end
                queue_delivery("remove", request, reason)
            end
        end
        return
    end
    if not local_player() then
        ui.text("Vehicle delivery requires supported local gameplay.", "muted")
        return
    end
    ui.text("One Trainer vehicle at a time. Kept vehicles may be saved.", "muted")
    local page_count = math.ceil(#delivery_classes / 3)
    if ui.button("Previous vehicles") then delivery_page = (delivery_page - 2) % page_count + 1 end
    ui.same_line()
    if ui.button("Next vehicles") then delivery_page = delivery_page % page_count + 1 end
    local first = (delivery_page - 1) * 3 + 1
    for i = first, math.min(first + 2, #delivery_classes) do
        local class = delivery_classes[i]
        if i > first then ui.same_line() end
        if ui.button(class.label, i == delivery_class) then delivery_class = i end
    end
    local class = delivery_classes[delivery_class]
    ui.text("Selected: " .. class.label)
    if ui.button("Deliver to site") then
        queue_delivery("spawn", dt.vehicle.spawn(class.id))
        return
    end
    if dt.has("vehicle_placement") then
        ui.same_line()
        if ui.button("Spawn 6 m ahead") then
            queue_delivery("spawn", dt.vehicle.spawn(class.id, "in_front"))
        end
    end
end

local function set_hud_hidden(slot, hide)
    if dt.hud.set_visible(slot, not hide) then
        hidden[slot] = hide or nil
        return true
    end
    report("HUD control unavailable: " .. slot, false)
    return false
end

local function draw_hud(ui)
    local whole_hud = dt.has("game_features") and dt.game.feature(native_hud_feature)
    if whole_hud then
        if ui.button("Hide all native HUD") then
            local ok = dt.game.set_feature_enabled(native_hud_feature, true)
            report(ok and "All native HUD hide requested." or "Native HUD hide unavailable.", ok)
        end
    end
    if #slots == 0 and not whole_hud then
        ui.text("Native HUD controls unavailable on this build.", "muted")
        return
    end
    if #slots > 0 and ui.button("Hide supported HUD") then
        for _, slot in ipairs(slots) do set_hud_hidden(slot, true) end
    end
    if #slots > 0 then ui.same_line() end
    if ui.button("Restore HUD") then
        if #slots > 0 then dt.hud.clear() end
        if whole_hud then dt.game.clear_feature(native_hud_feature) end
        hidden = {}
        report("Trainer HUD overrides released.", true)
    end
    ui.text("Hide rules apply only to the listed native elements.", "muted")
    for _, slot in ipairs(slots) do
        local label = hud_names[slot] or slot
        local hide, changed = ui.checkbox("Hide " .. label, hidden[slot] == true)
        if changed then set_hud_hidden(slot, hide) end
    end
end

local draw = {Player = draw_player, Credits = draw_credits, Weather = draw_weather, Vehicle = draw_vehicle,
    Delivery = draw_delivery, HUD = draw_hud, ["Vehicle setup"] = draw_setup}
dt.ui.panel("trainer", "Dirt Town Trainer", function(ui)
    for i, name in ipairs(pages) do
        if i > 1 and i ~= 4 and i ~= 7 then ui.same_line() end
        if ui.button(name, name == page) and name ~= page then page, status = name, nil end
    end
    ui.separator()
    draw[page](ui)
    if status then ui.text(status, status_color) end
end, {open = true, auto_cursor = true, hotkey = "Ctrl+Shift+J", toolbar = "Trainer", width = 460, show_in = "gameplay"})
