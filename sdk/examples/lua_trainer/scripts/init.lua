if not dt.has("in_game_ui") then
    dt.warn("Dirt Town Trainer needs the in-game UI capability.")
    return
end

local pages = {"Player", "Credits", "Weather", "Vehicle", "Delivery", "Paint", "HUD"}
local has_setup = dt.has("toml_doc") and dt.has("storage")
local page = pages[1]
local status, status_color
local amount, amount_step = 100, 100
local pending_credits
local delivery_request
local delivered_vehicles, delivered_index = {}, 1
local returning_all = false
local placement_x, placement_z
local marker_position, start_position, pending_teleport, undo_position
local session_start_time, session_distance_m, session_last_pos, session_start_credits = nil, 0, nil, nil
local teleport_x, teleport_z
local waypoint_index = 1
local target_vehicle_index = 1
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
local delivery_catalog_ready = false
local delivery_labels = {
    feeder = "Feeder", screener = "Screener", wheeled_crusher = "Wheeled crusher", pipe = "Pipe",
}
for _, class in ipairs(delivery_classes) do delivery_labels[class.id] = class.label end
local function refresh_delivery_classes()
    if delivery_catalog_ready or type(dt.vehicle.spawn_options) ~= "function" then return end
    local options = dt.vehicle.spawn_options()
    if type(options) == "table" then
        local selected = delivery_classes[delivery_class]
        local available = {}
        for _, option in ipairs(options) do
            if type(option.class) == "string" and (option.delivery or option.placement) then
                available[#available + 1] = {
                    id = option.class,
                    label = delivery_labels[option.class] or option.class,
                    delivery = option.delivery,
                    placement = option.placement,
                }
            end
        end
        delivery_classes = available
        delivery_catalog_ready = #options > 0
        delivery_class = 1
        if selected then
            for i, class in ipairs(delivery_classes) do
                if class.id == selected.id then delivery_class = i; break end
            end
        end
        delivery_page = math.max(1, math.min(delivery_page, math.ceil(#delivery_classes / 3)))
    end
end
local delivery_available = dt.has("vehicle_lifecycle") and dt.has("vehicle_api")
local native_hud_feature = "hide_native_hud"
local slots = dt.has("native_hud_api") and dt.hud.list() or {}
local hidden = {}
local owns_whole_hud = false
local has_credits = dt.has("economy_api") and dt.has("tick_events")
local paint_models
local paint_model_index, paint_part_index = 1, 1
local has_model_paint = dt.has("vehicle_model_paint") and dt.has("tick_events")
    and type(dt.paint.model_parts) == "function"
local pending_paint
local paint_rgb = {64, 144, 192}
local bandvagn_parts = {"body", "roof", "stripe", "wheels"}
local bandvagn_paint_key = "bandvagn_paint_"
local has_bandvagn_paint = has_model_paint and has_setup and dt.has("resource_patch") and dt.has("toml_patch")
local bandvagn_paint_feedback
local amount_steps = {0.01, 1, 100, 1000}
local weather_presets = {
    {label = "Dry", options = {rain_mm_h = 0, snow_m_h = 0}},
    {label = "Rain", options = {rain_mm_h = 5, snow_m_h = 0}},
    {label = "Snow", options = {rain_mm_h = 0, snow_m_h = 0.005}},
}
local precipitation, rain_draft, snow_draft, temperature, temperature_draft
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
local selected_vehicle_id
local live_pending = {}
local extra_delivery_key = "enable_extra_delivery_classes"
local extra_delivery_enabled = has_setup and dt.storage.get(extra_delivery_key) == true
local extra_delivery_draft = extra_delivery_enabled

if extra_delivery_enabled then
    dt.on_toml("ship.toml", function(doc)
        local added = 0
        for _, name in ipairs({"medium_loader", "tractor", "bandvagn", "snowmobile"}) do
            local key = "items." .. name
            if doc:get(key) == nil then
                doc:set(key, {name})
                added = added + 1
            end
        end
        dt.log(string.format("Extra delivery classes: %d missing entries added.", added))
    end)
end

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
local function is_rgb(color)
    if type(color) ~= "table" or #color ~= 3 then return false end
    for i = 1, 3 do
        if type(color[i]) ~= "number" or not (color[i] >= 0 and color[i] <= 1) then return false end
    end
    return true
end

local function patch_bandvagn_wheel_tint(text, tint, color)
    if type(tint) ~= "string" then return nil end
    -- Preserve the stock wheel selector. The TOML SDK returns inline tables as raw text.
    local prefix, suffix = tint:match('^(%{[ \t]*tint[ \t]*=[ \t]*)%[[%d%.eE+%-, \t]+%]([ \t]*,[ \t]*under[ \t]*=[ \t]*"bv_w_"[ \t]*%})$')
    if not prefix then return nil end
    local rgb = string.format("[%.6f, %.6f, %.6f]", color[1], color[2], color[3])
    local section
    local count = 0
    local patched = text:gsub("[^\r\n]+", function(line)
        if line:match("^[ \t]*%[") then
            section = line:match("^[ \t]*%[([%w_]+)%]")
            return line
        end
        if section == "paint_tints" then
            local assignment, value = line:match("^([ \t]*wheels[ \t]*=[ \t]*)(.*)$")
            if assignment and value:sub(1, #tint) == tint then
                local tail = value:sub(#tint + 1)
                if tail:match("^[ \t]*$") or tail:match("^[ \t]*#") then
                    count = count + 1
                    return assignment .. prefix .. rgb .. suffix .. tail
                end
            end
        end
        return line
    end)
    if count == 1 then return patched end
end

if has_bandvagn_paint then
    local startup = {}
    for _, part in ipairs(bandvagn_parts) do
        local color = dt.storage.get(bandvagn_paint_key .. part)
        if is_rgb(color) then startup[part] = color end
    end
    if next(startup) then
        bandvagn_paint_feedback = "Saved paint is waiting for the game to read Bandvagn."
        dt.on_resource("machines/bandvagn.toml", function(ctx)
            local text = ctx.text
            local applied, skipped = 0, 0
            for _, part in ipairs(bandvagn_parts) do
                local color = startup[part]
                if color then
                    local base_key, tint_key = "paint." .. part, "paint_tints." .. part
                    local tint = dt.toml.get(text, tint_key)
                    local patched
                    if is_rgb(dt.toml.get(text, base_key)) then
                        if part == "wheels" then
                            patched = patch_bandvagn_wheel_tint(text, tint, color)
                        elseif is_rgb(tint) then
                            patched = dt.toml.set(text, tint_key, color)
                        end
                    end
                    if patched then
                        text = dt.toml.set(patched, base_key, color)
                        applied = applied + 1
                    else
                        skipped = skipped + 1
                    end
                end
            end
            bandvagn_paint_feedback = string.format("Bandvagn resource read: %d colors changed, %d skipped.",
                applied, skipped)
            dt.log(bandvagn_paint_feedback)
            if applied > 0 then return text end
        end)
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

local function release_hud()
    for slot in pairs(hidden) do
        if dt.hud.set_visible(slot, true) then hidden[slot] = nil end
    end
    local whole_hud = dt.has("game_features") and dt.game.feature(native_hud_feature)
    if dt.has("game_features") and (owns_whole_hud or (whole_hud and whole_hud.enabled == true)) then
        if dt.game.clear_feature(native_hud_feature) or dt.game.set_feature_enabled(native_hud_feature, false) then
            owns_whole_hud = false
        end
    end
    return next(hidden) == nil and not owns_whole_hud
end

local function clear_session()
    pending_credits, status = nil, nil
    sun_hour = nil
    selected_vehicle_id, live_pending = nil, {}
    placement_x, placement_z = nil, nil
    marker_position, start_position, pending_teleport, undo_position = nil, nil, nil, nil
    session_start_time, session_distance_m, session_last_pos, session_start_credits = nil, 0, nil, nil
    speed_history, speed_tick_accum = {}, 0
    heightmap_cache_site, heightmap_cache_pixels, heightmap_cache_range = nil, nil, nil
    site_map_site, site_map_range = nil, nil
    teleport_x, teleport_z, waypoint_index = nil, nil, 1
    pending_paint = nil
    target_vehicle_index = 1
    release_hud()
    precipitation, rain_draft, snow_draft, temperature, temperature_draft = nil, nil, nil, nil, nil
    if dt.has("weather_control") then dt.world.clear_weather() end
    if dt.has("env_control") then dt.world.clear_env() end
    if dt.has("map_api") then dt.map.clear_markers() end
end

dt.events.on("map_unloading", clear_session)
dt.events.on("menu_enter", clear_session)
dt.events.on("loading_enter", clear_session)

local has_teleport = dt.has("player_teleport") and dt.has("tick_events")
local has_vehicle_teleport = has_teleport and dt.has("vehicle_teleport")
local has_fly = dt.has("player_fly")
local fly_noclip = true
local fly_speed = 18
local fly_hotkey_key = "fly_toggle_hotkey"
local fly_hotkey_combo = ""
local fly_hotkey_handle = nil
local speed_history = {}
local speed_tick_accum = 0
local paint_part_filter = ""
local waypoint_note_draft = ""
local waypoint_note_slot = 0
local site_map_img = nil
local site_map_site = nil
local site_map_range = nil
local heightmap_cache_site = nil
local heightmap_cache_pixels = nil
local heightmap_cache_range = nil
local vehicle_teleport_offsets = {{4, 0}, {0, 4}, {0, -4}, {-4, 0}}

local function set_fly_hotkey(combo)
    if not (has_fly and dt.has("input_api")) then return false end
    local handle = nil
    if type(combo) == "string" and combo ~= "" then
        handle = dt.input.on_hotkey(combo, function()
            if dt.input.is_captured() then return end
            local st = dt.player.fly and dt.player.fly()
            local next_on = not (st and st.active)
            local ok, err = dt.player.set_fly(next_on, {noclip = fly_noclip, speed = fly_speed})
            report(ok and (next_on and (fly_noclip and "No Clip enabled." or "Fly enabled.")
                or "Fly / No Clip disabled.") or ("Fly rejected: " .. tostring(err)), ok)
        end, {when = "gameplay"})
        if not handle then return false end
    end
    if fly_hotkey_handle then dt.input.off_hotkey(fly_hotkey_handle) end
    fly_hotkey_handle = handle
    fly_hotkey_combo = combo or ""
    return true
end

if has_fly and dt.has("input_api") and dt.has("storage") then
    local saved_fly_hk = dt.storage.get(fly_hotkey_key)
    if type(saved_fly_hk) == "string" and saved_fly_hk ~= "" then
        set_fly_hotkey(saved_fly_hk)
    end
end
local teleport_messages = {
    map_edge = "the destination footprint crosses the map edge",
    water = "water at the destination",
    slope = "the ground is too steep",
    solid = "a solid object occupies the destination",
}

local function current_site()
    local map = dt.has("map_api") and dt.map.current()
    return map and map.loaded and map.id or nil
end

local function queue_teleport(request)
    if pending_teleport then
        report("A teleport is already queued.", false)
        return
    end
    local player = local_player()
    request.site = current_site()
    if request.with_vehicle == nil and player then
        request.with_vehicle = player.mode == "seated"
    end
    pending_teleport = request
    report(request.bring_vehicle and "Vehicle summon queued for the next gameplay tick."
        or "Teleport queued for the next gameplay tick.", true)
end

local function queue_undo()
    local site = current_site()
    local player = local_player()
    local session = dt.has("game_session") and dt.game.session()
    local mode_ok = player and (player.mode == "on_foot"
        or (has_vehicle_teleport and player.mode == "seated"))
    if not (has_teleport and undo_position and site and undo_position.site == site
        and mode_ok and session and session.local_mutations) then return end
    queue_teleport({
        x = undo_position.x,
        z = undo_position.z,
        yaw = undo_position.yaw,
        with_vehicle = player.mode == "seated",
        undo = true,
    })
end

local undo_hotkeys = {"Off", "Ctrl+Shift+U", "Alt+U"}
local undo_hotkey_key = "teleport_undo_hotkey"
local undo_hotkey_index, undo_hotkey_handle = 1, nil
local can_bind_undo = has_teleport and dt.has("input_api")
local function set_undo_hotkey(index)
    local handle
    if index ~= 1 then
        handle = dt.input.on_hotkey(undo_hotkeys[index], function()
            if not dt.input.is_captured() then queue_undo() end
        end, {when = "gameplay"})
        if not handle then return false end
    end
    if undo_hotkey_handle then dt.input.off_hotkey(undo_hotkey_handle) end
    undo_hotkey_handle, undo_hotkey_index = handle, index
    return true
end

if can_bind_undo and dt.has("storage") then
    local saved = dt.storage.get(undo_hotkey_key)
    if type(saved) == "number" and undo_hotkeys[saved] then set_undo_hotkey(saved) end
end

local function apply_pending_teleport(player)
    local request = pending_teleport
    pending_teleport = nil
    local site = current_site()
    if (request.site and site ~= request.site) or not player then
        report("Teleport cancelled. Stay on the same site.", false)
        return
    end
    if request.bring_vehicle then
        if not has_vehicle_teleport or not player.pos then
            report("Vehicle teleport unavailable on this build.", false)
            return
        end
        local fx = player.dir and player.dir.x or math.sin(player.yaw or 0)
        local fz = player.dir and player.dir.z or -math.cos(player.yaw or 0)
        local length = math.sqrt(fx * fx + fz * fz)
        if length < 0.01 then fx, fz = 0, -1 else fx, fz = fx / length, fz / length end
        local offset = vehicle_teleport_offsets[request.attempt or 1]
        local dest = {
            x = player.pos.x + fx * (offset[1] * 1.5) - fz * (offset[2] * 1.5),
            z = player.pos.z + fz * (offset[1] * 1.5) + fx * (offset[2] * 1.5),
        }
        local ok, reason, detail = dt.vehicle.teleport(request.bring_vehicle, dest)
        if not ok and (reason == "destination_blocked" or reason == "position_outside_map")
            and (request.attempt or 1) < #vehicle_teleport_offsets then
            request.attempt = (request.attempt or 1) + 1
            pending_teleport = request
            report("Checking another clear spot for the vehicle.", true)
            return
        end
        report(ok and "Vehicle brought to your location."
            or ("Vehicle teleport rejected: " .. (teleport_messages[detail] or tostring(reason)) .. "."), ok)
        return
    end
    local seated = player.mode == "seated"
    if seated and not (has_vehicle_teleport and request.with_vehicle) then
        report("Teleport cancelled. Stay on foot on the same site.", false)
        return
    end
    if not seated and request.with_vehicle then
        report("Teleport cancelled. Stay in the vehicle on the same site.", false)
        return
    end
    local before = {x = player.pos.x, z = player.pos.z, yaw = player.yaw, site = site, with_vehicle = seated}
    local destination = {
        x = request.x,
        z = request.z,
        yaw = request.yaw,
        with_vehicle = seated and has_vehicle_teleport or false,
    }
    if request.vehicle then
        local vehicle = dt.vehicle.get(request.vehicle)
        if not vehicle then
            report("Teleport cancelled. The target vehicle is unavailable.", false)
            return
        end
        local fx, fz = vehicle.dir.x, vehicle.dir.z
        local length = math.sqrt(fx * fx + fz * fz)
        if length < 0.01 then
            report("Teleport cancelled. The target vehicle heading is unavailable.", false)
            return
        end
        fx, fz = fx / length, fz / length
        local scale = seated and 2.25 or 1.0
        local offset = vehicle_teleport_offsets[request.attempt]
        destination.x = vehicle.pos.x + fx * offset[1] * scale - fz * offset[2] * scale
        destination.z = vehicle.pos.z + fz * offset[1] * scale + fx * offset[2] * scale
    end
    local ok, reason, detail = dt.player.teleport(destination)
    if request.vehicle and (reason == "destination_blocked" or reason == "position_outside_map")
        and request.attempt < #vehicle_teleport_offsets then
        request.attempt = request.attempt + 1
        pending_teleport = request
        report("Checking another spot next to the vehicle.", true)
        return
    end
    if ok then
        session_last_pos = {x = destination.x, y = player.pos.y or 0, z = destination.z}
        if request.undo then undo_position = nil
        elseif before.site then undo_position = before end
    end
    local success = request.undo and "Previous position restored."
        or (seated and "Vehicle teleport applied." or "Player teleport applied.")
    report(ok and success or ("Teleport rejected: " .. (teleport_messages[detail] or tostring(reason)) .. "."), ok)
end

if dt.has("tick_events") then
    dt.events.on_tick(function()
        local player = local_player()
        if player and player.pos then
            if type(dt.time) == "table" and type(dt.time.sim) == "function" then
                local now = dt.time.sim()
                if type(now) == "number" and now == now and session_start_time == nil then
                    session_start_time = now
                end
            end
            if session_last_pos then
                local dx = player.pos.x - session_last_pos.x
                local dy = (player.pos.y or 0) - (session_last_pos.y or 0)
                local dz = player.pos.z - session_last_pos.z
                local step = math.sqrt(dx * dx + dy * dy + dz * dz)
                if step > 0 and step < 50 then
                    session_distance_m = session_distance_m + step
                end
            end
            session_last_pos = {x = player.pos.x, y = player.pos.y or 0, z = player.pos.z}
            speed_tick_accum = speed_tick_accum + 1
            if speed_tick_accum >= 10 then
                speed_tick_accum = 0
                local spd = type(player.speed_kmh) == "number" and player.speed_kmh or 0
                speed_history[#speed_history + 1] = spd
                if #speed_history > 40 then table.remove(speed_history, 1) end
            end
        end
        if has_credits and session_start_credits == nil then
            local bal = dt.economy.balance()
            if type(bal) == "number" then session_start_credits = bal end
        end
        if has_teleport then
            if player and player.mode == "on_foot" and not start_position then
                start_position = {x = player.pos.x, z = player.pos.z}
            end
            if pending_teleport then apply_pending_teleport(player) end
        end
        if pending_paint then
            local request = pending_paint
            pending_paint = nil
            local ok, reason = dt.paint.set_model_part(request.model, request.part,
                request.r, request.g, request.b, request.remember)
            local success = request.remember and "Color applied. The game will save it with your profile."
                or "Color applied for this session."
            report(ok and success or ("Paint rejected: " .. tostring(reason)), ok)
        end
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

local show_teleport_options = false
local function draw_teleport_options(ui, map, player)
    if ui.button("Teleport options", show_teleport_options) then
        show_teleport_options = not show_teleport_options
    end
    if not show_teleport_options then return end
    local bounds = map and map.bounds
    if not bounds then
        ui.text("Map bounds are unavailable.", "muted")
    else
        teleport_x = ui.slider("Teleport X (m)", teleport_x or player.pos.x, bounds.min_x, bounds.max_x, 1)
        teleport_z = ui.slider("Teleport Z (m)", teleport_z or player.pos.z, bounds.min_z, bounds.max_z, 1)
        if ui.button("Teleport to coordinates") then queue_teleport({x = teleport_x, z = teleport_z}) end
        if dt.has("storage") and type(map.id) == "string" and #map.id <= 64
            and map.id:match("^[%w_%-]+$") then
            local slot_items = {}
            for s = 1, 3 do
                local sk = "teleport_waypoint_" .. map.id .. "_" .. s
                local sw = dt.storage.get(sk)
                local sv = type(sw) == "table" and type(sw.x) == "number" and type(sw.z) == "number"
                    and sw.x >= bounds.min_x and sw.x <= bounds.max_x
                    and sw.z >= bounds.min_z and sw.z <= bounds.max_z
                local lbl = (sv and type(sw.note) == "string" and sw.note ~= "")
                    and string.format("Slot %d: %s", s, sw.note)
                    or ("Slot " .. s)
                local rgt = sv and string.format("%.0f, %.0f", sw.x, sw.z) or "empty"
                slot_items[s] = {label = lbl, right = rgt}
            end
            if type(ui.combobox) == "function" then
                waypoint_index = ui.combobox("Waypoint slot", slot_items, waypoint_index, {max_height = 110})
            else
                if ui.button("Next waypoint slot") then waypoint_index = waypoint_index % 3 + 1 end
            end
            local key = "teleport_waypoint_" .. map.id .. "_" .. waypoint_index
            local waypoint = dt.storage.get(key)
            local valid = type(waypoint) == "table" and type(waypoint.x) == "number"
                and type(waypoint.z) == "number" and waypoint.x >= bounds.min_x and waypoint.x <= bounds.max_x
                and waypoint.z >= bounds.min_z and waypoint.z <= bounds.max_z
            if waypoint_note_slot ~= waypoint_index then
                waypoint_note_slot = waypoint_index
                waypoint_note_draft = (valid and type(waypoint.note) == "string") and waypoint.note or ""
            end
            if type(ui.text_box) == "function" then
                waypoint_note_draft = ui.text_box("Waypoint note", waypoint_note_draft, {
                    max_len = 36,
                    placeholder = "Optional label (e.g. Quarry)...",
                })
            end
            local dist_text = ""
            if valid and player and player.pos then
                local dx, dz = waypoint.x - player.pos.x, waypoint.z - player.pos.z
                dist_text = string.format(" (%.0f m)", math.sqrt(dx * dx + dz * dz))
            end
            ui.text(valid and string.format("Waypoint %d: X %.1f  Z %.1f m%s",
                waypoint_index, waypoint.x, waypoint.z, dist_text)
                or ("Waypoint " .. waypoint_index .. " is empty or outside this site's bounds."), "muted")
            local save = ui.button("Save current position to slot")
            local clear = false
            if valid then
                ui.same_line()
                clear = ui.button("Clear waypoint slot")
            end
            if save or clear then
                local note_val = (type(waypoint_note_draft) == "string" and waypoint_note_draft ~= "")
                    and waypoint_note_draft or nil
                local value = not clear and {x = player.pos.x, z = player.pos.z, note = note_val} or nil
                local ok = dt.storage.set(key, value) and dt.storage.save()
                if not ok then
                    dt.storage.set(key, waypoint)
                elseif clear then
                    waypoint_note_draft = ""
                end
                report(ok and (clear and "Waypoint cleared." or "Waypoint saved.") or "Could not save waypoint.", ok)
            elseif valid and ui.button("Teleport to waypoint slot") then
                queue_teleport({x = waypoint.x, z = waypoint.z})
            end
        end
    end
    if can_bind_undo then
        ui.text("Undo shortcut: " .. undo_hotkeys[undo_hotkey_index], "muted")
        if ui.button("Change undo shortcut") then
            local previous = undo_hotkey_index
            local index = previous % #undo_hotkeys + 1
            local ok = set_undo_hotkey(index)
            if ok and dt.has("storage") then
                ok = dt.storage.set(undo_hotkey_key, index) and dt.storage.save()
                if not ok then
                    set_undo_hotkey(previous)
                    dt.storage.set(undo_hotkey_key, previous)
                end
            end
            report(ok and "Undo shortcut updated." or "Could not set the undo shortcut.", ok)
        end
    end
end

local function format_session_stats()
    local parts = {}
    if session_start_time ~= nil and type(dt.time) == "table" and type(dt.time.sim) == "function" then
        local elapsed = math.max(0, math.floor(dt.time.sim() - session_start_time))
        local hours = elapsed // 3600
        local mins = (elapsed % 3600) // 60
        local secs = elapsed % 60
        parts[#parts + 1] = hours > 0
            and string.format("%d:%02d:%02d", hours, mins, secs)
            or string.format("%02d:%02d", mins, secs)
    end
    if session_distance_m >= 1000 then
        parts[#parts + 1] = string.format("%.2f km", session_distance_m / 1000)
    elseif session_last_pos ~= nil then
        parts[#parts + 1] = string.format("%.0f m", session_distance_m)
    end
    if has_credits and session_start_credits ~= nil then
        local bal = dt.economy.balance()
        if type(bal) == "number" then
            parts[#parts + 1] = string.format("Credits %+.2f", bal - session_start_credits)
        end
    end
    if #parts == 0 then return nil end
    return "Stats: " .. table.concat(parts, "  |  ")
end

local function ui_row(ui, label, value, color)
    if type(ui.row) == "function" then
        ui.row(label, value, color)
    else
        ui.text(label .. ": " .. value, color)
    end
end

local function ui_badge(ui, text, kind)
    if type(ui.badge) == "function" then ui.badge(text, kind) end
end

local function ui_banner(ui, msg, kind)
    if type(ui.banner) == "function" then
        ui.banner(msg, kind)
    else
        ui.text(msg, kind)
    end
end

local function ui_toggle(ui, label, value)
    if type(ui.toggle) == "function" then return ui.toggle(label, value) end
    return ui.checkbox(label, value)
end

local function ui_tooltip(ui, text)
    if type(ui.tooltip) == "function" then ui.tooltip(text) end
end

local function ui_begin_card(ui, title, subtitle, kind)
    if type(ui.begin_card) == "function" then
        ui.begin_card(title, subtitle, kind)
        return true
    end
    return false
end

local function ui_end_card(ui, opened)
    if opened and type(ui.end_card) == "function" then ui.end_card() end
end

local function ui_begin_cols(ui, count)
    if type(ui.begin_columns) == "function" then
        ui.begin_columns(count)
        return true
    end
    return false
end

local function ui_next_col(ui, opened)
    if opened and type(ui.next_column) == "function" then ui.next_column() end
end

local function ui_end_cols(ui, opened)
    if opened and type(ui.end_columns) == "function" then ui.end_columns() end
end

local function ui_combo(ui, label, items, index, prev_lbl, next_lbl, opts)
    if type(ui.combobox) == "function" then return ui.combobox(label, items, index, opts) end
    if type(ui.combo) == "function" then return ui.combo(label, items, index) end
    local next_idx, changed = index, false
    if ui.button(prev_lbl) then next_idx = (index - 2) % #items + 1; changed = true end
    ui.same_line()
    if ui.button(next_lbl) then next_idx = index % #items + 1; changed = true end
    local item_lbl = type(items[next_idx]) == "table" and items[next_idx].label or items[next_idx]
    ui.text(string.format("%s: %s (%d / %d)", label, tostring(item_lbl), next_idx, #items))
    return next_idx, changed
end

local function draw_dynamic_site_map(ui, map, player, session)
    local b = map and map.bounds
    if not b then return end
    local has_dyn_img = type(dt.ui.create_image) == "function" and type(ui.image) == "function"
    local has_canvas = type(ui.canvas) == "function"
    if not (has_dyn_img or has_canvas) then return end
    if type(ui.section) == "function" and not ui.section("Dynamic site map & radar", false) then return end

    local span_x = math.max(1, b.max_x - b.min_x)
    local span_z = math.max(1, b.max_z - b.min_z)
    local cw, ch = 412, 186
    local pad = 6
    local function to_px(wx, wz)
        return pad + ((wx - b.min_x) / span_x) * (cw - pad * 2),
               pad + ((wz - b.min_z) / span_z) * (ch - pad * 2)
    end

    local overlays = {
        {"border", 1, 1, cw - 2, ch - 2, {0.82, 0.76, 0.62, 0.72}, 1.5},
        {"line", cw * 0.5, 4, cw * 0.5, ch - 4, {0.95, 0.92, 0.84, 0.25}, 1},
        {"line", 4, ch * 0.5, cw - 4, ch * 0.5, {0.95, 0.92, 0.84, 0.25}, 1},
        {"text", cw * 0.5 - 4, 4, "N", {0.96, 0.92, 0.82, 0.9}},
    }
    if dt.has("vehicle_api") then
        for _, v in ipairs(dt.vehicle.list()) do
            if v.name ~= "walker" and v.pos then
                local vx, vy = to_px(v.pos.x, v.pos.z)
                overlays[#overlays + 1] = {"dot", vx, vy, v.active and 4.5 or 3.2,
                    v.active and {0.22, 0.92, 0.50, 1} or {0.96, 0.70, 0.22, 0.96}}
            end
        end
    end
    if marker_position then
        local mx, my = to_px(marker_position.x, marker_position.z)
        overlays[#overlays + 1] = {"dot", mx, my, 4.2, {0.96, 0.30, 0.28, 1}}
        overlays[#overlays + 1] = {"text", mx + 6, my - 6, "M", {1.0, 0.88, 0.86, 1}}
    end
    local px, py = to_px(player.pos.x, player.pos.z)
    local hy = player.yaw or 0
    overlays[#overlays + 1] = {"line", px, py, px + math.sin(hy) * 14, py - math.cos(hy) * 14, {0.32, 0.94, 1.0, 1}, 2.2}
    overlays[#overlays + 1] = {"dot", px, py, 4.4, {0.22, 0.82, 1.0, 1}}
    overlays[#overlays + 1] = {"text", 6, ch - 18, "Click terrain to teleport", {0.95, 0.93, 0.88, 0.92}}

    local clicked, rx, ry = false, 0, 0
    if has_dyn_img then
        if not site_map_img then
            site_map_img = dt.ui.create_image("trainer_site_map", 64, 64)
        end
        local need_refresh = (site_map_site ~= map.id)
        if not need_refresh and type(ui.small_button) == "function"
            and ui.small_button("Refresh terrain heightmap") then
            need_refresh = true
        end
        if need_refresh and site_map_img then
            local ok_hm, lo, hi = site_map_img:blit_heightmap(b.min_x, b.min_z, b.max_x, b.max_z, {
                contours = true, contour_step = 4.0,
            })
            if ok_hm then
                site_map_site = map.id
                site_map_range = string.format("Topography %.0f..%.0f m  |  %.0f x %.0f m", lo, hi, span_x, span_z)
            else
                site_map_img:clear({0.14, 0.17, 0.21, 1})
                site_map_site = map.id
                site_map_range = string.format("Site bounds  %.0f x %.0f m", span_x, span_z)
            end
        end
        clicked, rx, ry = ui.image(site_map_img, {
            label = site_map_range,
            width = cw,
            height = ch,
            overlays = overlays,
        })
        ui_tooltip(ui, "Live hillshaded terrain + contours. Cyan=player, Green=active, Amber=vehicles, Red=marker. Click to teleport.")
    else
        clicked, rx, ry = ui.canvas("site_radar", cw, ch, overlays)
        ui_tooltip(ui, "Cyan=player, Amber=vehicles, Red=marker. Click anywhere on the radar to teleport there.")
    end
    if clicked and has_teleport and (player.mode == "on_foot" or has_vehicle_teleport)
        and (not session or session.local_mutations) then
        local wx = b.min_x + math.max(0, math.min(1, (rx - pad) / (cw - pad * 2))) * span_x
        local wz = b.min_z + math.max(0, math.min(1, (ry - pad) / (ch - pad * 2))) * span_z
        queue_teleport({x = wx, z = wz})
    end
end

local function draw_player(ui)
    local map = dt.has("map_api") and dt.map.current()
    local session = dt.has("game_session") and dt.game.session()
    local player = local_player()
    local map_sub = map and string.format("%s (%s)", map.name, map.id) or "Map unavailable"
    local c1 = ui_begin_card(ui, "Telemetry", map_sub, "info")
    if map then
        ui_row(ui, "Map", string.format("%s (%s)", map.name, map.id))
    else
        ui.text("Current map unavailable.", "muted")
    end
    if session then
        local label = session.role and (session.mode .. " (" .. session.role .. ")") or session.mode
        ui_row(ui, "Session", label, session.local_mutations and "ok" or "warn")
    end
    if not player then
        ui.text("Local player snapshot unavailable.", "muted")
        ui_end_card(ui, c1)
        return
    end
    if type(ui.badge) == "function" then
        ui_badge(ui, player.mode == "seated" and ("SEATED: " .. player.name) or "ON FOOT",
            player.mode == "seated" and "live" or "info")
        if session then
            ui.same_line()
            ui_badge(ui, session.local_mutations and "LOCAL" or "READ-ONLY",
                session.local_mutations and "ok" or "warn")
        end
    else
        ui.text(player.mode == "seated" and ("Driving " .. player.name) or "On foot")
    end
    local cols = ui_begin_cols(ui, 2)
    ui_row(ui, "Position", string.format("%.1f, %.1f, %.1f", player.pos.x, player.pos.y, player.pos.z))
    ui_row(ui, "Speed", string.format("%.1f km/h  |  %.0f deg",
        player.speed_kmh, math.deg(player.yaw) % 360))
    ui_next_col(ui, cols)
    ui_row(ui, "Velocity", string.format("%.1f, %.1f, %.1f m/s", player.vel.x, player.vel.y, player.vel.z))
    if player.mode == "seated" then
        ui_row(ui, "Engine", player.rpm and string.format("%.0f RPM", player.rpm) or "Unavailable",
            player.rpm and nil or "muted")
    end
    ui_end_cols(ui, cols)
    local stats_line = format_session_stats()
    if stats_line then ui.text(stats_line, "muted") end
    if dt.has("map_api") then
        local mcols = ui_begin_cols(ui, 2)
        if ui.button("Mark current position") then
            local ok = dt.map.set_marker("trainer_position", {
                x = player.pos.x, z = player.pos.z, label = "Trainer position",
            })
            if ok then marker_position = {x = player.pos.x, z = player.pos.z} end
            report(ok and "Position marked on the map." or "Map marker unavailable.", ok)
        end
        if not mcols then ui.same_line() else ui_next_col(ui, mcols) end
        if ui.button("Remove position marker") then
            dt.map.remove_marker("trainer_position")
            marker_position = nil
            report("Trainer position marker removed.", true)
        end
        ui_end_cols(ui, mcols)
    end
    ui_end_card(ui, c1)

    draw_dynamic_site_map(ui, map, player, session)

    if has_fly then
        local fly_state = dt.player.fly and dt.player.fly() or nil
        local fly_active = fly_state and fly_state.active == true or false
        if fly_state then
            fly_noclip = fly_state.noclip
            fly_speed = fly_state.speed or fly_speed
        end
        local cfly = ui_begin_card(ui, "Fly & No Clip",
            fly_active and (fly_noclip and "Active (No Clip)" or "Active (Terrain Clamp)") or "On-foot free flight",
            fly_active and "ok" or "muted")
        if player.mode ~= "on_foot" then
            ui.text("Fly / No Clip requires being on foot.", "muted")
        elseif session and not session.local_mutations then
            ui.text("Fly / No Clip requires local gameplay.", "muted")
        else
            local next_fly, fly_changed = ui_toggle(ui, "Fly / No Clip", fly_active)
            ui_tooltip(ui, "W/A/S/D along camera, Space up, Ctrl/C down, Shift 2.5x boost. Auto-restores on vehicle entry or unload.")
            if fly_changed then
                local ok, err = dt.player.set_fly(next_fly, {noclip = fly_noclip, speed = fly_speed})
                report(ok and (next_fly and (fly_noclip and "No Clip enabled." or "Fly enabled.")
                    or "Fly / No Clip disabled.") or ("Fly rejected: " .. tostring(err)), ok)
            end
            ui.same_line()
            local next_noclip, nc_changed = ui_toggle(ui, "No Clip", fly_noclip)
            ui_tooltip(ui, "When OFF, Fly stays above terrain ground. When ON, collisions and terrain floor are disabled.")
            if nc_changed then
                fly_noclip = next_noclip
                if fly_active then
                    dt.player.set_fly(true, {noclip = fly_noclip, speed = fly_speed})
                end
            end
            local next_speed, sp_changed = ui.slider("Flight speed (m/s)", fly_speed, 2, 120, 2, "m/s")
            if sp_changed then
                fly_speed = next_speed
                if fly_active then
                    dt.player.set_fly(true, {noclip = fly_noclip, speed = fly_speed})
                end
            end
            if type(ui.presets) == "function" then
                local p_spd, p_changed = ui.presets(nil, {
                    {label = "10", value = 10}, {label = "20", value = 20},
                    {label = "45", value = 45}, {label = "90", value = 90},
                }, math.floor(fly_speed + 0.5))
                if p_changed then
                    fly_speed = p_spd
                    if fly_active then
                        dt.player.set_fly(true, {noclip = fly_noclip, speed = fly_speed})
                    end
                end
            end
            if fly_active then
                ui.text("Controls: W/A/S/D move, Space up, Ctrl/C down, Shift 2.5x", "muted")
            end
            if type(ui.keybind) == "function" and dt.has("input_api") then
                local next_hk, hk_ch = ui.keybind("Fly hotkey", fly_hotkey_combo)
                if hk_ch then
                    local prev_hk = fly_hotkey_combo
                    local ok = set_fly_hotkey(next_hk)
                    if ok and dt.has("storage") then
                        ok = dt.storage.set(fly_hotkey_key, next_hk ~= "" and next_hk or nil) and dt.storage.save()
                        if not ok then set_fly_hotkey(prev_hk) end
                    end
                    report(ok and (next_hk ~= "" and ("Fly hotkey: " .. next_hk) or "Fly hotkey cleared.")
                        or "Could not bind Fly hotkey.", ok)
                end
            end
        end
        ui_end_card(ui, cfly)
    end

    if has_teleport then
        local ctp = ui_begin_card(ui, "Teleport & Fleet",
            (player.mode == "seated" and has_vehicle_teleport) and "Seated mode moves your vehicle with you" or "Safe ground-snapped relocation",
            "info")
        local can_teleport_here = player.mode == "on_foot" or (has_vehicle_teleport and player.mode == "seated")
        if not can_teleport_here then
            ui.text("Leave the vehicle to teleport.", "muted")
        elseif session and not session.local_mutations then
            ui.text("Teleport requires local gameplay.", "muted")
        else
            if player.mode == "seated" and has_vehicle_teleport then
                ui.text("Seated teleport moves your current vehicle with you.", "muted")
            end
            if undo_position and map and undo_position.site == map.id and session and session.local_mutations
                and ui.button("Undo last teleport") then
                queue_undo()
            end
            draw_teleport_options(ui, map, player)
            if marker_position and ui.button("Teleport to marked position") then
                queue_teleport({x = marker_position.x, z = marker_position.z})
            end
            if start_position and ui.button("Teleport to first on-foot position") then
                queue_teleport({x = start_position.x, z = start_position.z})
            end
            if dt.has("vehicle_api") then
                local vehicles = dt.vehicle.list()
                local targets = {}
                for _, vehicle in ipairs(vehicles) do
                    if vehicle.name ~= "walker" and vehicle.id ~= player.id then
                        targets[#targets + 1] = vehicle
                    end
                end
                if #targets > 0 then
                    target_vehicle_index = math.min(target_vehicle_index, #targets)
                    local target_items = {}
                    for i, v in ipairs(targets) do
                        local dx = (v.pos and v.pos.x or 0) - player.pos.x
                        local dz = (v.pos and v.pos.z or 0) - player.pos.z
                        target_items[i] = {
                            label = delivery_labels[v.name] or v.name,
                            right = string.format("%.0f m", math.sqrt(dx * dx + dz * dz)),
                        }
                    end
                    target_vehicle_index = ui_combo(ui, "Target vehicle", target_items, target_vehicle_index,
                        "Previous teleport vehicle", "Next teleport vehicle",
                        {searchable = #targets > 5, max_height = 150})
                    local target = targets[target_vehicle_index]
                    local vcols = ui_begin_cols(ui, (has_vehicle_teleport and player.mode == "on_foot") and 2 or 1)
                    if ui.button("Teleport next to vehicle") then
                        queue_teleport({vehicle = target.id, attempt = 1})
                    end
                    if has_vehicle_teleport and player.mode == "on_foot" then
                        if not vcols then ui.same_line() else ui_next_col(ui, vcols) end
                        if ui.button("Bring vehicle here") then
                            queue_teleport({bring_vehicle = target.id, attempt = 1})
                        end
                        ui_tooltip(ui, "Relocates the selected vehicle to a clear spot near you.")
                    end
                    ui_end_cols(ui, vcols)
                    if type(ui.section) == "function"
                        and ui.section(string.format("Vehicle roster (%d)", #targets), false) then
                        if type(ui.table) == "function" then
                            local rows = {}
                            for _, v in ipairs(targets) do
                                local dx = (v.pos and v.pos.x or 0) - player.pos.x
                                local dz = (v.pos and v.pos.z or 0) - player.pos.z
                                local dist = math.sqrt(dx * dx + dz * dz)
                                rows[#rows + 1] = {
                                    v.name,
                                    string.format("%.0f m", dist),
                                    string.format("%.0f km/h", v.speed_kmh or 0),
                                }
                            end
                            local clicked_row = ui.table({"Machine", "Dist", "Speed"}, rows, {
                                height = math.min(165, #targets * 24 + 12),
                                widths = {2.2, 1.0, 1.1},
                                selected = target_vehicle_index,
                                id = "trainer_roster_tbl",
                            })
                            if clicked_row and targets[clicked_row] then
                                target_vehicle_index = clicked_row
                            end
                        elseif type(ui.begin_scroll) == "function" then
                            if ui.begin_scroll("trainer_roster", math.min(180, #targets * 30 + 16)) then
                                for idx, v in ipairs(targets) do
                                    local dx = (v.pos and v.pos.x or 0) - player.pos.x
                                    local dz = (v.pos and v.pos.z or 0) - player.pos.z
                                    local dist = math.sqrt(dx * dx + dz * dz)
                                    ui_row(ui, string.format("#%d %s", idx, v.name), string.format("%.0f m", dist))
                                    local go = (type(ui.small_button) == "function" and ui.small_button("Go##r" .. v.id))
                                        or ui.button("Go##r" .. v.id)
                                    if go then
                                        target_vehicle_index = idx
                                        queue_teleport({vehicle = v.id, attempt = 1})
                                    end
                                end
                            end
                            ui.end_scroll()
                        end
                    end
                end
            end
        end
        ui_end_card(ui, ctp)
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
    local c1 = ui_begin_card(ui, "Site Economy", string.format("Balance: %.2f credits", balance), "ok")
    ui.text(string.format("Balance: %.2f credits", balance))
    if type(dt.economy.stats) == "function" then
        local econ = dt.economy.stats()
        if econ then
            local cols = ui_begin_cols(ui, 2)
            ui_row(ui, "Starting balance", string.format("%.2f", econ.starting_balance), "muted")
            ui_row(ui, "Total sales", string.format("+%.2f", econ.total_sales), "ok")
            ui_next_col(ui, cols)
            ui_row(ui, "Recovery paid", string.format("-%.2f", econ.recovery_paid),
                econ.recovery_paid > 0 and "warn" or "muted")
            ui_row(ui, "Net change", string.format("%+.2f", econ.net_change),
                econ.net_change >= 0 and "ok" or "warn")
            ui_end_cols(ui, cols)
            if type(ui.plot_bars) == "function" then
                ui.plot_bars("Balance / Start / Sales / Recovery",
                    {econ.balance, econ.starting_balance, econ.total_sales, econ.recovery_paid},
                    {min = 0, height = 56, color = "info"})
            end
        end
    end
    ui_end_card(ui, c1)

    local c2 = ui_begin_card(ui, "Adjust Credits", "Credit changes can persist in your save.", "info")
    if type(ui.segmented) == "function" then
        local step_labels = {}
        local active_s = 1
        for i, step in ipairs(amount_steps) do
            step_labels[i] = tostring(step)
            if step == amount_step then active_s = i end
        end
        local next_s, s_ch = ui.segmented("Amount step", step_labels, active_s)
        if s_ch then amount_step = amount_steps[next_s] end
    else
        for i, step in ipairs(amount_steps) do
            if i > 1 then ui.same_line() end
            if ui.button("Step " .. step, step == amount_step) then amount_step = step end
        end
    end
    amount = ui.slider("Amount", amount, 0, 1000000000, amount_step)
    local qcols = ui_begin_cols(ui, 2)
    if ui.button("Use current balance") then
        amount = balance
        if balance % 1 ~= 0 then amount_step = 0.01 end
    end
    if not qcols then ui.same_line() else ui_next_col(ui, qcols) end
    if ui.button("Zero amount") then amount = 0 end
    ui_end_cols(ui, qcols)
    if not pending_credits then
        local acols = ui_begin_cols(ui, 3)
        if ui.button("Set balance") then queue_credits(dt.economy.set_balance, true) end
        if not acols then ui.same_line() else ui_next_col(ui, acols) end
        if ui.button("Add credits") then queue_credits(dt.economy.add, false) end
        if not acols then ui.same_line() else ui_next_col(ui, acols) end
        if ui.button("Spend credits") then queue_credits(dt.economy.spend, false) end
        ui_end_cols(ui, acols)
    end
    ui_end_card(ui, c2)
end

local function draw_time_of_day(ui)
    local env = dt.has("env_control") and dt.world.env()
    if not (env and local_player()) then return end
    local minutes = math.floor(env.sun_hour * 60) % 1440
    local csun = ui_begin_card(ui, "Sun & Sky",
        string.format("Current sun time: %02d:%02d", minutes // 60, minutes % 60), "warn")
    if type(ui.presets) == "function" then
        local preset_opts = {}
        for i, p in ipairs(daylight_presets) do preset_opts[i] = {label = p.label, value = p.hour} end
        local p_hr, p_ch = ui.presets(nil, preset_opts, math.floor((sun_hour or env.sun_hour % 24) + 0.5))
        if p_ch then
            sun_hour = p_hr
            local ok, reason = dt.world.set_env({sun_hour = sun_hour})
            report(ok and "Sun time requested." or tostring(reason), ok)
        end
    else
        for i, preset in ipairs(daylight_presets) do
            if i > 1 then ui.same_line() end
            if ui.button(preset.label) then
                sun_hour = preset.hour
                local ok, reason = dt.world.set_env({sun_hour = sun_hour})
                report(ok and ("Sun time requested: " .. preset.label) or tostring(reason), ok)
            end
        end
    end
    sun_hour = ui.slider("Sun hour", sun_hour or env.sun_hour % 24, 0, 23.75, 0.25)
    local scols = ui_begin_cols(ui, 2)
    if ui.button("Set sun time") then
        local ok, reason = dt.world.set_env({sun_hour = sun_hour})
        report(ok and "Sun time requested." or tostring(reason), ok)
    end
    if not scols then ui.same_line() else ui_next_col(ui, scols) end
    if ui.button("Restore sun time") then
        dt.world.clear_env()
        sun_hour = nil
        report("Trainer sun override released.", true)
    end
    ui_end_cols(ui, scols)
    ui_end_card(ui, csun)
end

local function apply_weather(amounts, temp)
    if not amounts and temp == nil then
        dt.world.clear_weather()
        return true
    end
    return dt.world.set_weather({
        rain_mm_h = amounts and amounts.rain_mm_h,
        snow_m_h = amounts and amounts.snow_m_h,
        temp_c = temp,
    })
end

local function draw_weather(ui)
    local weather = dt.has("world_api") and dt.world.weather()
    local w_sub = weather and string.format("%.1f C  |  Rain %.1f mm/h  |  Snow %.1f mm/h",
        weather.temp_c, weather.rain_mm_h, weather.snow_m_h * 1000) or "Live weather readout"
    local cw = ui_begin_card(ui, "Weather & Temperature", w_sub, "info")
    if weather then
        ui.text(string.format("%.1f °C  |  Rain %.1f mm/h  |  Snow %.1f mm/h",
            weather.temp_c, weather.rain_mm_h, weather.snow_m_h * 1000))
    end
    if not (dt.has("weather_control") and weather and local_player()) then
        ui.text("Weather controls require a supported local game.", "muted")
    else
        if type(ui.segmented) == "function" then
            local preset_names = {}
            local active_p = 1
            for i, preset in ipairs(weather_presets) do
                preset_names[i] = preset.label
                if precipitation and precipitation.rain_mm_h == preset.options.rain_mm_h
                    and precipitation.snow_m_h == preset.options.snow_m_h then
                    active_p = i
                end
            end
            local next_p, p_ch = ui.segmented("Weather preset", preset_names, active_p)
            if p_ch then
                local preset = weather_presets[next_p]
                local ok, reason = apply_weather(preset.options, temperature)
                if ok then
                    precipitation = preset.options
                    rain_draft, snow_draft = precipitation.rain_mm_h, precipitation.snow_m_h * 1000
                end
                report(ok and ("Precipitation requested: " .. preset.label) or tostring(reason), ok)
            end
        else
            for i, preset in ipairs(weather_presets) do
                if i > 1 then ui.same_line() end
                if ui.button(preset.label) then
                    local ok, reason = apply_weather(preset.options, temperature)
                    if ok then
                        precipitation = preset.options
                        rain_draft, snow_draft = precipitation.rain_mm_h, precipitation.snow_m_h * 1000
                    end
                    report(ok and ("Precipitation requested: " .. preset.label) or tostring(reason), ok)
                end
            end
        end
        rain_draft = ui.slider("Rain intensity (mm/h)", rain_draft or weather.rain_mm_h, 0, 200, 1)
        snow_draft = ui.slider("Snow intensity (mm/h)", snow_draft or weather.snow_m_h * 1000, 0, 200, 1)
        local pcols = ui_begin_cols(ui, 2)
        if ui.button("Set precipitation") then
            local amounts = {rain_mm_h = rain_draft, snow_m_h = snow_draft / 1000}
            local ok, reason = apply_weather(amounts, temperature)
            if ok then precipitation = amounts end
            report(ok and "Precipitation intensity requested." or tostring(reason), ok)
        end
        if not pcols then ui.same_line() else ui_next_col(ui, pcols) end
        if ui.button("Restore precipitation") then
            local ok, reason = apply_weather(nil, temperature)
            if ok then precipitation, rain_draft, snow_draft = nil, nil, nil end
            report(ok and "Trainer precipitation override released." or tostring(reason), ok)
        end
        ui_end_cols(ui, pcols)
        temperature_draft = ui.slider("Air temperature (°C)", temperature_draft or weather.temp_c, -50, 60, 1)
        local tcols = ui_begin_cols(ui, 2)
        if ui.button("Set temperature") then
            local ok, reason = apply_weather(precipitation, temperature_draft)
            if ok then temperature = temperature_draft end
            report(ok and "Temperature requested." or tostring(reason), ok)
        end
        if not tcols then ui.same_line() else ui_next_col(ui, tcols) end
        if ui.button("Restore temperature") then
            local ok, reason = apply_weather(precipitation, nil)
            if ok then temperature, temperature_draft = nil, nil end
            report(ok and "Trainer temperature override released." or tostring(reason), ok)
        end
        ui_end_cols(ui, tcols)
    end
    ui_end_card(ui, cw)
    draw_time_of_day(ui)
end

local setup_labels = {}
for i, s in ipairs(setups) do setup_labels[i] = s.label end

local function draw_setup(ui)
    local cs = ui_begin_card(ui, "Model Setup (Restart-Applied)", "Applies across all instances after restarting ModLoader.", "warn")
    ui_badge(ui, "RESTART", "restart")
    if not local_player() then
        ui.text("Open a supported local game to edit a setup.", "muted")
        ui_end_card(ui, cs)
        return
    end
    setup_index = ui_combo(ui, "Model", setup_labels, setup_index, "Previous model", "Next model",
        {searchable = true, max_height = 170})
    local setup = setups[setup_index]
    ui.text("100% leaves the current configuration unchanged.", "muted")
    for _, field in ipairs(setup.fields) do
        setup.draft[field.key] = ui.slider(field.label .. " (%)", setup.draft[field.key],
            min_percent, max_percent, 5, "%")
    end
    local cols = ui_begin_cols(ui, 2)
    local save = ui.button("Save setup for next restart")
    if cols then ui_next_col(ui, cols) end
    local reset = ui.button("Restore model defaults after restart")
    ui_end_cols(ui, cols)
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
    ui_end_card(ui, cs)
end

local function set_vehicle(vehicle, property, value)
    local ok, reason = dt.vehicle.set(vehicle.id, property, value)
    report(ok and "Vehicle setting queued for the next simulation step."
        or ("Vehicle setting rejected: " .. tostring(reason)), ok)
    return ok
end

local function live_slider(ui, vehicle, label, property, actual, stock, min, max)
    local pending = live_pending[property]
    if pending and math.abs(actual - pending.value) <= math.max(math.abs(stock) * 0.0001, 0.0001) then
        live_pending[property] = nil
        pending = nil
    end
    local percent = (pending and pending.value or actual) / stock * 100
    local next_percent, changed = ui.slider(label, percent, min, max, 1, "%")
    if changed then
        local target = stock * next_percent / 100
        if set_vehicle(vehicle, property, target) then
            live_pending[property] = {value = target}
        end
    end
end

local vehicle_section = "Live"

local function draw_vehicle(ui)
    if type(ui.segmented) == "function" then
        local seg_idx = vehicle_section == "Setup" and 2 or 1
        local next_seg, seg_ch = ui.segmented(nil, {"Live", "Model setup", "Delivery"}, seg_idx)
        if seg_ch then
            if next_seg == 3 then
                page, status = "Delivery", nil
                return
            end
            vehicle_section = next_seg == 2 and "Setup" or "Live"
        end
    else
        if ui.button("Live", vehicle_section == "Live") then vehicle_section = "Live" end
        ui.same_line()
        if ui.button("Model setup", vehicle_section == "Setup") then vehicle_section = "Setup" end
        ui.same_line()
        if ui.button("Open Delivery") then
            page, status = "Delivery", nil
            return
        end
    end
    if vehicle_section == "Setup" then
        if has_setup then
            draw_setup(ui)
        else
            ui.text("Model setup requires TOML patching and storage.", "muted")
        end
        return
    end
    local vehicle = dt.has("vehicle_api") and dt.vehicle.active()
    local id = vehicle and vehicle.id or nil
    if id ~= selected_vehicle_id then
        selected_vehicle_id, live_pending = id, {}
        if vehicle then
            for i, setup in ipairs(setups) do
                if setup.id == vehicle.name then
                    setup_index = i
                    break
                end
            end
        end
    end
    if not vehicle then
        ui.text("Take the controls of a vehicle for live settings.", "muted")
        return
    end
    local has_live_top_speed = dt.has("vehicle_top_speed") and vehicle.top_speed
        and vehicle.stock_top_speed and vehicle.stock_top_speed > 0
    local c1 = ui_begin_card(ui, delivery_labels[vehicle.name] or vehicle.name,
        string.format("%.1f km/h%s", vehicle.speed_kmh, vehicle.rpm and string.format("  |  %.0f RPM", vehicle.rpm) or ""),
        has_live_top_speed and "ok" or "info")
    if type(ui.badge) == "function" then
        ui_badge(ui, has_live_top_speed and "LIVE" or "READ-ONLY", has_live_top_speed and "live" or "muted")
    end
    if vehicle.top_speed then
        if has_live_top_speed then
            ui.text(string.format("Top speed: %.1f km/h (stock %.1f km/h)",
                vehicle.top_speed * 3.6, vehicle.stock_top_speed * 3.6))
        else
            ui.text(string.format("Configured speed: %.1f km/h (read-only)", vehicle.top_speed * 3.6))
        end
    end
    if type(ui.plot_lines) == "function" and #speed_history >= 2 then
        ui.plot_lines("Speed history", speed_history, {
            min = 0, height = 52, color = "ok",
            overlay = string.format("%.1f km/h", vehicle.speed_kmh or 0),
        })
    end
    ui_end_card(ui, c1)
    if not local_player() then
        ui.text("Vehicle tuning requires local gameplay.", "muted")
        return
    end
    local c2 = ui_begin_card(ui, "Live Drivetrain Tuning", "Session-only overrides; auto-restores on seat exit or unload.", "info")
    local has_range = dt.has("vehicle_tuning") and vehicle.range and vehicle.range >= 1
        and vehicle.range_count and vehicle.range_count > 1
    if has_range then
        local range, changed = ui.slider("Drive range", vehicle.range, 1, math.min(vehicle.range_count, 32), 1)
        if changed then set_vehicle(vehicle, "range", range) end
        if ui.button("Restore drive range") then set_vehicle(vehicle, "range", nil) end
    else
        ui.text("Drive range tuning unavailable for this machine.", "muted")
    end
    if has_live_top_speed then
        live_slider(ui, vehicle, "Live top speed (%)", "top_speed",
            vehicle.top_speed, vehicle.stock_top_speed, 50, 150)
        if type(ui.presets) == "function" then
            local cur_pct = math.floor(((live_pending.top_speed and live_pending.top_speed.value or vehicle.top_speed)
                / vehicle.stock_top_speed * 100) + 0.5)
            local preset_pct, p_changed = ui.presets(nil, {
                {label = "75%", value = 75}, {label = "100%", value = 100},
                {label = "125%", value = 125}, {label = "150%", value = 150},
            }, cur_pct)
            if p_changed then
                local target = vehicle.stock_top_speed * preset_pct / 100
                if set_vehicle(vehicle, "top_speed", target) then
                    live_pending.top_speed = {value = target}
                end
            end
        end
        if ui.button("Restore top speed") then
            local ok, err = dt.vehicle.set(vehicle.id, "top_speed", nil)
            if ok then live_pending.top_speed = {value = vehicle.stock_top_speed} end
            report(ok and "Top speed restore queued."
                or ("Restore rejected: " .. tostring(err)), ok)
        end
    end
    local physics = dt.has("vehicle_physics") and vehicle.physics
    local traction = dt.has("vehicle_traction") and vehicle.traction
    if not physics and not traction then
        if vehicle.rpm_max then
            ui.text(string.format("Engine limit: %.0f RPM (read-only)", vehicle.rpm_max), "muted")
        end
        if not has_live_top_speed then
            ui.text("Live torque and RPM-limit tuning requires a supported wheel drive.", "muted")
        end
    elseif physics then
        ui.text(string.format("Applied: %.0f Nm  |  Limit %.0f RPM",
            physics.engine_torque, physics.engine_max_rpm))
        live_slider(ui, vehicle, "Live torque (%)", "engine_torque",
            physics.engine_torque, physics.stock_engine_torque, 50, 150)
        local min_rpm = math.max(75, math.floor(physics.idle_rpm / physics.stock_engine_max_rpm * 100) + 1)
        if min_rpm <= 125 then
            live_slider(ui, vehicle, "Live RPM limit (%)", "engine_max_rpm",
                physics.engine_max_rpm, physics.stock_engine_max_rpm, min_rpm, 125)
        end
        if physics.gear_ratio_scale then
            live_slider(ui, vehicle, "Live gear ratios (%)", "gear_ratio_scale",
                physics.gear_ratio_scale, 1, 75, 125)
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
            if ok_torque then live_pending.engine_torque = {value = physics.stock_engine_torque} end
            if ok_rpm then live_pending.engine_max_rpm = {value = physics.stock_engine_max_rpm} end
            if ok_gears then live_pending.gear_ratio_scale = {value = 1} end
            local restored = ok_torque and ok_rpm and ok_gears
            report(restored and "Engine tuning release queued." or
                ("Restore incomplete: " .. tostring(torque_error or rpm_error or gears_error)), restored)
        end
    end
    if traction then
        ui.text(string.format("Applied: %.0f N  |  %.0f kW",
            traction.rimpull, traction.engine_power / 1000))
        live_slider(ui, vehicle, "Live tractive force (%)", "rimpull",
            traction.rimpull, traction.stock_rimpull, 75, 125)
        live_slider(ui, vehicle, "Live engine power (%)", "engine_power",
            traction.engine_power, traction.stock_engine_power, 75, 125)
        if ui.button("Restore traction tuning") then
            local ok_force, force_error = dt.vehicle.set(vehicle.id, "rimpull", nil)
            local ok_power, power_error = dt.vehicle.set(vehicle.id, "engine_power", nil)
            if ok_force then live_pending.rimpull = {value = traction.stock_rimpull} end
            if ok_power then live_pending.engine_power = {value = traction.stock_engine_power} end
            local restored = ok_force and ok_power
            report(restored and "Traction tuning release queued." or
                ("Restore incomplete: " .. tostring(force_error or power_error)), restored)
        end
    end
    if has_range or has_live_top_speed or physics or traction then
        ui.separator()
        if ui.button("Restore all live tuning") then
            local all_ok = true
            local first_err
            local function clear_prop(prop, stock_val)
                local ok, err = dt.vehicle.set(vehicle.id, prop, nil)
                if ok then
                    if stock_val ~= nil then live_pending[prop] = {value = stock_val} end
                else
                    all_ok = false
                    first_err = first_err or err
                end
            end
            if has_range then clear_prop("range", nil) end
            if has_live_top_speed then clear_prop("top_speed", vehicle.stock_top_speed) end
            if physics then
                clear_prop("engine_torque", physics.stock_engine_torque)
                clear_prop("engine_max_rpm", physics.stock_engine_max_rpm)
                if physics.gear_ratio_scale then clear_prop("gear_ratio_scale", 1) end
            end
            if traction then
                clear_prop("rimpull", traction.stock_rimpull)
                clear_prop("engine_power", traction.stock_engine_power)
            end
            report(all_ok and "All live vehicle tuning restored."
                or ("Restore incomplete: " .. tostring(first_err)), all_ok)
        end
        ui_tooltip(ui, "Releases drive range, live top speed, engine, and traction overrides for this vehicle.")
    end
    ui_end_card(ui, c2)
end

local delivery_errors = {
    class_not_registered = "This vehicle is missing from the delivery catalog.",
    class_not_placeable = "This vehicle cannot be placed at a position.",
    class_not_deliverable = "This vehicle cannot be delivered to the site.",
    delivery_site_unavailable = "This site has no available delivery area.",
    delivery_already_present = "This vehicle is already present at the site.",
    leave_seat_first = "Leave the driver's seat before returning the vehicle.",
    placement_rejected = "The game rejected this placement.",
    position_occupied = "The selected position is occupied.",
    position_outside_map = "The selected position is outside the map.",
}

local function delivery_error(reason)
    return delivery_errors[reason] or tostring(reason or "request expired")
end

local function queue_delivery(action, id, reason, vehicle_id)
    if id then
        delivery_request = {action = action, id = id, vehicle_id = vehicle_id}
        report("Waiting for the simulation.", true)
    else
        returning_all = false
        report("Vehicle request rejected: " .. delivery_error(reason), false)
    end
end

local function forget_delivery(id)
    for i, current in ipairs(delivered_vehicles) do
        if current == id then
            table.remove(delivered_vehicles, i)
            delivered_index = math.max(1, math.min(delivered_index, #delivered_vehicles))
            return
        end
    end
end

local function return_delivery(id)
    local vehicle = dt.vehicle.get(id)
    local player = local_player()
    if not player then
        returning_all = false
        report("Return requires an active local game.", false)
    elseif (vehicle and vehicle.active) or (player.mode == "seated" and player.id == id) then
        returning_all = false
        report("Leave the driver's seat before returning the vehicle.", false)
    else
        local request, reason = dt.vehicle.remove(id)
        if reason == "vehicle_not_owned" then forget_delivery(id) end
        queue_delivery("remove", request, reason, id)
    end
end

if delivery_available then
    dt.events.on("map_unloaded", function()
        delivery_request, delivered_vehicles, delivered_index, returning_all = nil, {}, 1, false
        delivery_catalog_ready = false
    end)
    dt.events.on_frame(function()
        if not delivery_request then return end
        local action, vehicle_id = delivery_request.action, delivery_request.vehicle_id
        local state, value = dt.vehicle.result(delivery_request.id)
        if state == "pending" then return end
        delivery_request = nil
        if state == "done" then
            if action == "spawn" then
                delivered_vehicles[#delivered_vehicles + 1] = value
                delivered_index = #delivered_vehicles
                report("Vehicle ready.", true)
            else
                forget_delivery(vehicle_id)
                report("Vehicle returned.", true)
                if returning_all and #delivered_vehicles > 0 then
                    return_delivery(delivered_vehicles[1])
                else
                    returning_all = false
                end
            end
        else
            if action == "remove" and (value == "vehicle_unavailable" or value == "vehicle_not_owned") then
                forget_delivery(vehicle_id)
            end
            returning_all = false
            report("Vehicle request failed: " .. delivery_error(value), false)
        end
    end)
end

local function draw_delivery(ui)
    if not delivery_available then
        ui.text("Vehicle delivery unavailable on this build.", "muted")
        return
    end
    local session = dt.has("game_session") and dt.game.session()
    if session and not session.local_mutations then
        ui.text("Delivery, placement and return require local gameplay. Current session: " .. session.mode .. ".", "muted")
        return
    end
    if delivery_request then
        ui.text("Waiting for the simulation.", "muted")
        return
    end
    refresh_delivery_classes()
    if #delivered_vehicles > 0 then
        local cdel = ui_begin_card(ui, "Delivered Fleet",
            string.format("%d Trainer vehicle(s) active this session", #delivered_vehicles), "ok")
        local del_items = {}
        for i, vid in ipairs(delivered_vehicles) do
            local v = dt.vehicle.get(vid)
            del_items[i] = {
                label = v and (delivery_labels[v.name] or v.name) or ("Vehicle #" .. i),
                right = v and string.format("%.0f, %.0f", v.pos.x, v.pos.z) or "pending",
            }
        end
        delivered_index = ui_combo(ui, "Trainer vehicle", del_items, delivered_index,
            "Previous Trainer vehicle", "Next Trainer vehicle", {max_height = 120})
        local delivered_vehicle = delivered_vehicles[delivered_index]
        local vehicle = dt.vehicle.get(delivered_vehicle)
        if vehicle and vehicle.active then
            ui.text("Leave the driver's seat before returning the vehicle.", "muted")
        end
        local rcols = ui_begin_cols(ui, #delivered_vehicles > 1 and 2 or 1)
        if ui.button("Return Trainer vehicle") then
            return_delivery(delivered_vehicle)
        end
        if #delivered_vehicles > 1 then
            if rcols then ui_next_col(ui, rcols) end
            if ui.button("Return all Trainer vehicles") then
                returning_all = true
                return_delivery(delivered_vehicles[1])
            end
        end
        ui_end_cols(ui, rcols)
        ui_end_card(ui, cdel)
    end
    local player = local_player()
    if not player then
        ui.text("Vehicle delivery requires supported local gameplay.", "muted")
        return
    end
    local ccat = ui_begin_card(ui, "Catalogue & Spawner", "The game handles saving. Return controls apply to this session.", "info")
    if has_setup then
        local changed
        extra_delivery_draft, changed = ui_toggle(ui, "Enable extra delivery models (restart)", extra_delivery_draft)
        ui_tooltip(ui, "Registers medium_loader, tractor, bandvagn, and snowmobile in ship.toml on next restart.")
        if changed then
            local ok = dt.storage.set(extra_delivery_key, extra_delivery_draft) and dt.storage.save()
            report(ok and "Extra model choice saved. Restart ModLoader to apply."
                or "Could not save extra model choice.", ok)
        end
    end
    if #delivery_classes == 0 then
        ui.text("No vehicle classes are available on this build.", "muted")
        ui_end_card(ui, ccat)
        return
    end
    local list_items = {}
    for i, c in ipairs(delivery_classes) do
        local tag = c.delivery ~= false and (c.placement ~= false and "Deliver / Place" or "Deliver")
            or "Place only"
        list_items[i] = {label = c.label, right = tag}
    end
    if type(ui.combobox) == "function" then
        delivery_class = ui.combobox("Quick pick", list_items, delivery_class, {searchable = true, max_height = 175})
    end
    if type(ui.listbox) == "function" then
        delivery_class = ui.listbox("Vehicle catalogue", list_items, delivery_class, 145)
    elseif type(ui.combobox) ~= "function" then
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
    end
    local class = delivery_classes[delivery_class]
    local scols = ui_begin_cols(ui, (class.delivery ~= false and dt.has("vehicle_placement") and class.placement ~= false) and 2 or 1)
    if class.delivery ~= false and ui.button("Deliver to site") then
        ui_end_cols(ui, scols)
        ui_end_card(ui, ccat)
        queue_delivery("spawn", dt.vehicle.spawn(class.id))
        return
    end
    if dt.has("vehicle_placement") and class.placement ~= false then
        if class.delivery ~= false then
            if not scols then ui.same_line() else ui_next_col(ui, scols) end
        end
        if ui.button("Spawn 6 m ahead") then
            ui_end_cols(ui, scols)
            ui_end_card(ui, ccat)
            queue_delivery("spawn", dt.vehicle.spawn(class.id, "in_front"))
            return
        end
        ui_end_cols(ui, scols)
        local bounds = dt.has("map_api") and dt.map.bounds()
        if bounds then
            placement_x = placement_x or player.pos.x
            placement_z = placement_z or player.pos.z
            local dcols = ui_begin_cols(ui, 2)
            if type(ui.drag_number) == "function" then
                placement_x = ui.drag_number("Spawn X", placement_x, 1, bounds.min_x, bounds.max_x, "m")
                if dcols then ui_next_col(ui, dcols) end
                placement_z = ui.drag_number("Spawn Z", placement_z, 1, bounds.min_z, bounds.max_z, "m")
            else
                placement_x = ui.slider("Spawn X (m)", placement_x, bounds.min_x, bounds.max_x, 1)
                if dcols then ui_next_col(ui, dcols) end
                placement_z = ui.slider("Spawn Z (m)", placement_z, bounds.min_z, bounds.max_z, 1)
            end
            ui_end_cols(ui, dcols)
            local pcols = ui_begin_cols(ui, 2)
            if ui.button("Use player position") then
                placement_x, placement_z = player.pos.x, player.pos.z
            end
            if not pcols then ui.same_line() else ui_next_col(ui, pcols) end
            if ui.button("Spawn at X / Z") then
                queue_delivery("spawn", dt.vehicle.spawn(class.id, {x = placement_x, z = placement_z}))
            end
            ui_end_cols(ui, pcols)
        end
    else
        ui_end_cols(ui, scols)
    end
    ui_end_card(ui, ccat)
end

local function set_hud_hidden(slot, hide)
    if dt.hud.set_visible(slot, not hide) then
        hidden[slot] = hide or nil
        return true
    end
    report("HUD control unavailable: " .. slot, false)
    return false
end

local compact_hud_id = "trainer_compact_hud"
local compact_hud_key = "compact_hud_enabled"
local compact_hud_opts_key = "compact_hud_opts"
local compact_hud_enabled = dt.has("storage") and dt.storage.get(compact_hud_key) == true
local compact_hud_opts = {heading = true, rpm = true, stats = false, fly = true}
if dt.has("storage") then
    local saved_opts = dt.storage.get(compact_hud_opts_key)
    if type(saved_opts) == "table" then
        for k in pairs(compact_hud_opts) do
            if type(saved_opts[k]) == "boolean" then compact_hud_opts[k] = saved_opts[k] end
        end
    end
end

local compass_dirs = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"}
local function format_compass(yaw)
    local deg = math.deg(yaw or 0) % 360
    local idx = math.floor((deg + 22.5) / 45) % 8 + 1
    return string.format("%.0f deg %s", deg, compass_dirs[idx])
end

local function draw_compact_hud(ui)
    local player = dt.has("player_api") and dt.player.current()
    if not player then
        ui.text("Player position unavailable.", "muted")
        return
    end
    if player.pos then
        ui.text(string.format("Position  %.1f, %.1f, %.1f m", player.pos.x, player.pos.y, player.pos.z))
    end
    local vehicle = dt.has("vehicle_api") and dt.vehicle.active()
    if vehicle and vehicle.speed_kmh then
        local line = string.format("%s  %.1f km/h", vehicle.name, vehicle.speed_kmh)
        if compact_hud_opts.rpm and vehicle.rpm then
            line = line .. string.format("  |  %.0f RPM", vehicle.rpm)
        end
        ui.text(line)
    elseif player.speed_kmh then
        ui.text(string.format("Speed  %.1f km/h", player.speed_kmh))
    end
    if compact_hud_opts.heading and player.yaw then
        ui.text("Heading  " .. format_compass(player.yaw), "muted")
    end
    if compact_hud_opts.fly and has_fly and type(dt.player.fly) == "function" then
        local fly_state = dt.player.fly()
        if fly_state and fly_state.active then
            ui.text(string.format("%s  %.0f m/s", fly_state.noclip and "NOCLIP" or "FLY", fly_state.speed or 0), "ok")
        end
    end
    if compact_hud_opts.stats then
        local s = format_session_stats()
        if s then ui.text(s, "muted") end
    end
end

local function toggle_compact_opt(key)
    local old = compact_hud_opts[key]
    compact_hud_opts[key] = not old
    if dt.has("storage") then
        if not (dt.storage.set(compact_hud_opts_key, compact_hud_opts) and dt.storage.save()) then
            compact_hud_opts[key] = old
            report("Could not save compact HUD option.", false)
        end
    end
end

local function draw_hud(ui)
    local ch1 = ui_begin_card(ui, "Compact Telemetry HUD", "Floating top-right speed, position, heading, and Fly status.", compact_hud_enabled and "ok" or "muted")
    local show_compact, changed = ui.checkbox("Show compact speed and position", compact_hud_enabled)
    if changed then
        if dt.ui.set_open(compact_hud_id, show_compact) then
            local old = compact_hud_enabled
            compact_hud_enabled = show_compact
            if dt.has("storage") and not (dt.storage.set(compact_hud_key, show_compact) and dt.storage.save()) then
                dt.storage.set(compact_hud_key, old)
                dt.ui.set_open(compact_hud_id, old)
                compact_hud_enabled = old
                report("Could not save compact HUD preference.", false)
            end
        else
            report("Compact HUD unavailable on this build.", false)
        end
    end
    if compact_hud_enabled then
        local _, h_ch = ui_toggle(ui, "Heading", compact_hud_opts.heading)
        if h_ch then toggle_compact_opt("heading") end
        ui.same_line()
        local _, r_ch = ui_toggle(ui, "RPM", compact_hud_opts.rpm)
        if r_ch then toggle_compact_opt("rpm") end
        ui.same_line()
        local _, s_ch = ui_toggle(ui, "Stats", compact_hud_opts.stats)
        if s_ch then toggle_compact_opt("stats") end
        if has_fly then
            ui.same_line()
            local _, f_ch = ui_toggle(ui, "Fly", compact_hud_opts.fly)
            if f_ch then toggle_compact_opt("fly") end
        end
    end
    if not dt.has("storage") then ui.text("Compact HUD preference lasts for this session.", "muted") end
    ui_end_card(ui, ch1)

    slots = dt.has("native_hud_api") and dt.hud.list() or {}
    local ch2 = ui_begin_card(ui, "Native Game HUD", "Hide or restore individual native HUD widgets.", "info")
    local whole_hud = dt.has("game_features") and dt.game.feature(native_hud_feature)
    local all_hidden = whole_hud and whole_hud.enabled == true
    if whole_hud then
        if all_hidden then
            if ui.button("Show all native HUD (Active)") then
                local ok = dt.game.clear_feature(native_hud_feature) or dt.game.set_feature_enabled(native_hud_feature, false)
                if ok then owns_whole_hud = false end
                report(ok and "Native HUD visibility restored." or "Could not restore native HUD.", ok)
            end
        else
            if ui.button("Hide all native HUD") then
                local ok = dt.game.set_feature_enabled(native_hud_feature, true)
                if ok then owns_whole_hud = true end
                report(ok and "All native HUD hide requested." or "Native HUD hide unavailable.", ok)
            end
        end
    end
    if #slots == 0 and not whole_hud then
        ui.text("Native HUD controls unavailable on this build.", "muted")
        ui_end_card(ui, ch2)
        return
    end
    local hcols = ui_begin_cols(ui, #slots > 0 and 2 or 1)
    if #slots > 0 and ui.button("Hide supported HUD") then
        for _, slot in ipairs(slots) do set_hud_hidden(slot, true) end
    end
    if #slots > 0 then
        if not hcols then ui.same_line() else ui_next_col(ui, hcols) end
    end
    if ui.button("Restore HUD") then
        local ok = release_hud()
        report(ok and "Trainer HUD overrides released." or "Some Trainer HUD overrides could not be released.", ok)
    end
    ui_end_cols(ui, hcols)
    local can_query_vis = type(dt.hud.is_visible) == "function"
    if type(ui.multi_select) == "function" and #slots > 0 then
        local hud_items = {}
        local hud_map = {}
        for i, slot in ipairs(slots) do
            local live_visible = can_query_vis and dt.hud.is_visible(slot) or (not hidden[slot])
            local by_trainer = hidden[slot] == true
            local by_other = (not live_visible) and (not by_trainer)
            local is_hidden = all_hidden or by_trainer or by_other
            local badge = all_hidden and "Hidden (All)" or (by_trainer and "Hidden" or (by_other and "Hidden (Mod)" or "Visible"))
            hud_items[i] = {key = slot, label = hud_names[slot] or slot, right = badge}
            hud_map[slot] = is_hidden
        end
        local changed_slot, any_ch = ui.multi_select("Hidden native HUD elements", hud_items, hud_map, 240)
        if any_ch and changed_slot then
            if all_hidden then
                if dt.game.clear_feature(native_hud_feature) or dt.game.set_feature_enabled(native_hud_feature, false) then
                    owns_whole_hud = false
                end
                for _, s in ipairs(slots) do
                    if s ~= changed_slot then set_hud_hidden(s, true) end
                end
                set_hud_hidden(changed_slot, false)
                report("Showing " .. (hud_names[changed_slot] or changed_slot) .. " (exited Hide All).", true)
            elseif can_query_vis and (not dt.hud.is_visible(changed_slot)) and (not hidden[changed_slot]) then
                report((hud_names[changed_slot] or changed_slot) .. " is hidden by another mod.", false)
            else
                set_hud_hidden(changed_slot, hud_map[changed_slot] == true)
            end
        end
    else
        local scrolled = type(ui.begin_scroll) == "function" and #slots > 5
        if scrolled then ui.begin_scroll("hud_slots", 240) end
        for _, slot in ipairs(slots) do
            local live_visible = can_query_vis and dt.hud.is_visible(slot) or (not hidden[slot])
            local by_trainer = hidden[slot] == true
            local by_other = (not live_visible) and (not by_trainer)
            local is_hidden = all_hidden or by_trainer or by_other
            local label = hud_names[slot] or slot
            if all_hidden then
                label = label .. " [All]"
            elseif by_other then
                label = label .. " [Mod]"
            end
            local hide, changed = ui_toggle(ui, "Hide " .. label, is_hidden)
            if changed then
                if all_hidden then
                    if dt.game.clear_feature(native_hud_feature) or dt.game.set_feature_enabled(native_hud_feature, false) then
                        owns_whole_hud = false
                    end
                    for _, s in ipairs(slots) do
                        if s ~= slot then set_hud_hidden(s, true) end
                    end
                    set_hud_hidden(slot, false)
                    report("Showing " .. (hud_names[slot] or slot) .. " (exited Hide All).", true)
                elseif by_other then
                    report((hud_names[slot] or slot) .. " is hidden by another mod.", false)
                else
                    set_hud_hidden(slot, hide)
                end
            end
        end
        if scrolled then ui.end_scroll() end
    end
    ui_end_card(ui, ch2)
end

local function save_bandvagn_color(part, color)
    local key = bandvagn_paint_key .. part
    local previous = dt.storage.get(key)
    if not dt.storage.set(key, color) then
        report("Could not save Bandvagn paint settings.", false)
        return
    end
    if not dt.storage.save() then
        dt.storage.set(key, previous)
        report("Could not write Bandvagn paint to disk.", false)
        return
    end
    report(color and "Bandvagn paint saved. Restart ModLoader to apply."
        or "Bandvagn paint override removed. Restart ModLoader to apply.", true)
end

local function draw_paint(ui)
    if not has_model_paint or not local_player() then
        ui.text("Model paint requires a supported local game.", "muted")
        return
    end
    if not paint_models then
        paint_models = dt.paint.model_parts()
        if #paint_models == 0 then
            paint_models = nil
            return
        end
        if has_bandvagn_paint then
            paint_models[#paint_models + 1] = {model = "bandvagn", parts = bandvagn_parts, restart = true}
        end
    end
    local cp1 = ui_begin_card(ui, "Target Machine & Part", "Pick a vehicle model and filter its paintable parts.", "info")
    local previous_model, previous_part = paint_model_index, paint_part_index
    local model_labels = {}
    for i, m in ipairs(paint_models) do model_labels[i] = delivery_labels[m.model] or m.model end
    local next_model, model_changed = ui_combo(ui, "Model", model_labels, paint_model_index,
        "Previous paint model", "Next paint model", {searchable = true, max_height = 170})
    if model_changed then
        paint_model_index = next_model
        paint_part_index = 1
    end
    local entry = paint_models[paint_model_index]

    local part_labels = {}
    local filtered_indices = {}
    if #entry.parts > 6 then
        if type(ui.text_box) == "function" then
            paint_part_filter = ui.text_box("Filter parts", paint_part_filter, {
                max_len = 32,
                placeholder = "Type to filter parts...",
            })
        elseif type(ui.input_text) == "function" then
            paint_part_filter = ui.input_text("Filter parts", paint_part_filter, 32)
        end
    end
    local needle = paint_part_filter:lower()
    for i, p in ipairs(entry.parts) do
        local pretty = p:gsub("_", " ")
        if needle == "" or pretty:lower():find(needle, 1, true) then
            part_labels[#part_labels + 1] = pretty
            filtered_indices[#filtered_indices + 1] = i
        end
    end
    if #filtered_indices == 0 then
        ui.text("No parts match filter.", "muted")
        filtered_indices[1] = paint_part_index
        part_labels[1] = entry.parts[paint_part_index]:gsub("_", " ")
    end
    local sel_in_filtered = 1
    for fi, orig_i in ipairs(filtered_indices) do
        if orig_i == paint_part_index then sel_in_filtered = fi; break end
    end
    if type(ui.listbox) == "function" and #part_labels > 1 then
        local next_fi = ui.listbox("Part", part_labels, sel_in_filtered, math.min(132, #part_labels * 26 + 10))
        paint_part_index = filtered_indices[next_fi] or paint_part_index
    else
        local next_fi = ui_combo(ui, "Part", part_labels, sel_in_filtered, "Previous part", "Next part")
        paint_part_index = filtered_indices[next_fi] or paint_part_index
    end
    ui_end_card(ui, cp1)

    local part = entry.parts[paint_part_index]
    local cp2 = ui_begin_card(ui, "Color & Apply",
        entry.restart and "Bandvagn override applies after restarting ModLoader." or "Applies to matching vehicles using your local palette.",
        entry.restart and "warn" or "ok")
    if entry.restart then
        ui_badge(ui, "RESTART", "restart")
        if previous_model ~= paint_model_index or previous_part ~= paint_part_index then
            local color = dt.storage.get(bandvagn_paint_key .. part)
            if is_rgb(color) then
                for i = 1, 3 do paint_rgb[i] = math.floor(color[i] * 255 + 0.5) end
            end
        end
    else
        ui_badge(ui, "LIVE PALETTE", "live")
    end
    if type(ui.color_picker) == "function" then
        local nr, ng, nb, c_changed = ui.color_picker("Selected color",
            paint_rgb[1] / 255, paint_rgb[2] / 255, paint_rgb[3] / 255)
        if c_changed then
            paint_rgb[1] = math.floor(nr * 255 + 0.5)
            paint_rgb[2] = math.floor(ng * 255 + 0.5)
            paint_rgb[3] = math.floor(nb * 255 + 0.5)
        end
    else
        if type(ui.color_swatch) == "function" then
            ui.color_swatch(string.format("#%02X%02X%02X", paint_rgb[1], paint_rgb[2], paint_rgb[3]),
                paint_rgb[1] / 255, paint_rgb[2] / 255, paint_rgb[3] / 255)
        end
        paint_rgb[1] = ui.slider("Red", paint_rgb[1], 0, 255, 1)
        paint_rgb[2] = ui.slider("Green", paint_rgb[2], 0, 255, 1)
        paint_rgb[3] = ui.slider("Blue", paint_rgb[3], 0, 255, 1)
    end
    if entry.restart then
        local bcols = ui_begin_cols(ui, 2)
        if ui.button("Save Bandvagn color for restart") then
            save_bandvagn_color(part, {paint_rgb[1] / 255, paint_rgb[2] / 255, paint_rgb[3] / 255})
        end
        if bcols then ui_next_col(ui, bcols) end
        if ui.button("Clear Bandvagn color for restart") then save_bandvagn_color(part, nil) end
        ui_end_cols(ui, bcols)
        if bandvagn_paint_feedback then ui.text(bandvagn_paint_feedback, "muted") end
        ui_end_card(ui, cp2)
        return
    end
    local acols = ui_begin_cols(ui, dt.has("vehicle_model_paint_profile") and 2 or 1)
    local apply = ui.button("Apply color")
    local remember = false
    if dt.has("vehicle_model_paint_profile") then
        if not acols then ui.same_line() else ui_next_col(ui, acols) end
        remember = ui.button("Apply and remember")
    end
    ui_end_cols(ui, acols)
    if dt.has("vehicle_model_paint_profile") then
        ui.text("The game saves remembered colors in your profile, shared across your worlds.", "muted")
    end
    if apply or remember then
        pending_paint = {model = entry.model, part = part, remember = remember,
            r = paint_rgb[1] / 255, g = paint_rgb[2] / 255, b = paint_rgb[3] / 255}
        report("Paint queued for the next gameplay tick.", true)
    end
    ui_end_card(ui, cp2)
end

local page_index = 1
local draw = {Player = draw_player, Credits = draw_credits, Weather = draw_weather, Vehicle = draw_vehicle,
    Delivery = draw_delivery, Paint = draw_paint, HUD = draw_hud}
dt.ui.panel("trainer", "Dirt Town Trainer", function(ui)
    for i, name in ipairs(pages) do if name == page then page_index = i; break end end
    local used_tab_view = false
    if type(ui.begin_tab_view) == "function" then
        local fly_on = has_fly and type(dt.player.fly) == "function" and (dt.player.fly() or {}).active == true
        local seated = dt.has("vehicle_api") and dt.vehicle.active() ~= nil
        local tab_defs = {
            {label = "Player", badge = fly_on and "FLY" or nil},
            {label = "Credits"},
            {label = "Weather"},
            {label = "Vehicle", badge = seated and "LIVE" or nil},
            {label = "Delivery", badge = #delivered_vehicles > 0 and tostring(#delivered_vehicles) or nil},
            {label = "Paint"},
            {label = "HUD", badge = compact_hud_enabled and "ON" or nil},
        }
        local next_idx, changed = ui.begin_tab_view("trainer_tabs", tab_defs, page_index)
        if changed then page_index, page, status = next_idx, pages[next_idx], nil end
        used_tab_view = true
    elseif type(ui.tabs) == "function" then
        local next_idx, changed = ui.tabs(pages, page_index, 4)
        if changed then page_index, page, status = next_idx, pages[next_idx], nil end
    else
        for i, name in ipairs(pages) do
            if i > 1 and i ~= 4 then ui.same_line() end
            if ui.button(name, name == page) and name ~= page then
                page_index, page, status = i, name, nil
            end
        end
        ui.separator()
    end
    draw[page](ui)
    if used_tab_view and type(ui.end_tab_view) == "function" then ui.end_tab_view() end
    if status then ui_banner(ui, status, status_color) end
end, {open = true, auto_cursor = true, hotkey = "Ctrl+Shift+J", toolbar = "Trainer", width = 480, show_in = "gameplay"})

dt.ui.panel(compact_hud_id, "TRAINER", draw_compact_hud, {
    open = compact_hud_enabled, hud = true, anchor = "top_right", width = 230, show_in = "gameplay",
})

if dt.has("mod_config") and type(dt.config) == "table" and type(dt.config.register) == "function" then
    local cfg = dt.config.register({
        {key = "open_on_start", label = "Open panel on gameplay start", type = "bool", default = true,
            section = "General", description = "Automatically open Dirt Town Trainer when entering a site."},
        {key = "default_credit_step", label = "Default credit step", type = "choice",
            options = {"0.01", "1", "100", "1000"}, default = "100",
            section = "General", description = "Initial step size on the Credits tab."},
        {key = "fly_speed", label = "Default flight speed", type = "float",
            default = 18, min = 2, max = 120, step = 2, unit = "m/s",
            section = "Flight", description = "Default movement speed when toggling Fly / No Clip."},
        {key = "fly_noclip", label = "Enable No Clip in Fly mode", type = "bool", default = true,
            section = "Flight", description = "When OFF, Fly stays clamped above terrain ground."},
        {key = "compact_hud", label = "Show compact telemetry HUD", type = "bool", default = compact_hud_enabled,
            section = "HUD", description = "Keep floating speed, position, and heading HUD visible when Trainer is closed."},
    }, function(key, val)
        if key == "open_on_start" and type(val) == "boolean" then
            dt.ui.set_open("trainer", val)
        elseif key == "default_credit_step" then
            local n = tonumber(val)
            if n then amount_step = n end
        elseif key == "fly_speed" and type(val) == "number" then
            fly_speed = val
            if has_fly and type(dt.player.fly) == "function" then
                local st = dt.player.fly()
                if st and st.active then dt.player.set_fly(true, {noclip = fly_noclip, speed = fly_speed}) end
            end
        elseif key == "fly_noclip" and type(val) == "boolean" then
            fly_noclip = val
            if has_fly and type(dt.player.fly) == "function" then
                local st = dt.player.fly()
                if st and st.active then dt.player.set_fly(true, {noclip = fly_noclip, speed = fly_speed}) end
            end
        elseif key == "compact_hud" and type(val) == "boolean" then
            compact_hud_enabled = val
            dt.ui.set_open(compact_hud_id, val)
            if dt.has("storage") then
                dt.storage.set(compact_hud_key, val)
                dt.storage.save()
            end
        end
    end)
    if type(cfg) == "table" then
        if cfg.open_on_start == false then dt.ui.set_open("trainer", false) end
        local step_num = tonumber(cfg.default_credit_step)
        if step_num then amount_step = step_num end
        if type(cfg.fly_speed) == "number" then fly_speed = cfg.fly_speed end
        if type(cfg.fly_noclip) == "boolean" then fly_noclip = cfg.fly_noclip end
        if type(cfg.compact_hud) == "boolean" and cfg.compact_hud ~= compact_hud_enabled then
            compact_hud_enabled = cfg.compact_hud
            dt.ui.set_open(compact_hud_id, compact_hud_enabled)
        end
    end
end
