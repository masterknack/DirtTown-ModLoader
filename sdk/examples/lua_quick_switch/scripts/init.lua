-- Quick Switch (Tab Vehicles) 1.0.0 — Farming Simulator Style Vehicle Cycling
if not dt.has("vehicle_api") or not dt.has("vehicle_seat") or not dt.has("input_api") then
    dt.warn("Quick Switch requires vehicle_api, vehicle_seat, and input_api; inactive on this build.")
    return
end

local cfg = {
    enabled = true,
    next_key = "Tab",
    prev_key = "Shift+Tab",
    order_mode = "Map Order (Slots)",
    include_on_foot = false,
    show_banner = true,
}

local next_hotkey_id = nil
local prev_hotkey_id = nil
local last_vehicle_id = nil
local last_switch_time = -10.0
local pending_id = nil
local pending_until = -10.0

local banner_until = -10.0
local banner_title = ""
local banner_sub = ""

local function format_machine_name(raw)
    if type(raw) ~= "string" or raw == "" then
        return "Machine"
    end
    local pretty = raw:gsub("_", " "):gsub("%s+", " ")
    pretty = pretty:gsub("(%a)([%w']*)", function(first, rest)
        return first:upper() .. rest:lower()
    end)
    return pretty
end

local function is_drivable(v)
    if not v or v.name == "walker" then
        return false
    end
    if v.drivable ~= nil then
        return v.drivable == true
    end
    return true
end

local function dist_2d(ax, az, bx, bz)
    local dx = ax - bx
    local dz = az - bz
    return math.sqrt(dx * dx + dz * dz)
end

local function ordered_drivable_vehicles(active_v)
    local raw = dt.vehicle.list()
    local list = {}
    for _, v in ipairs(raw) do
        if is_drivable(v) then
            list[#list + 1] = v
        end
    end

    if cfg.order_mode == "Alphabetical" then
        table.sort(list, function(a, b)
            local na = format_machine_name(a.name)
            local nb = format_machine_name(b.name)
            if na ~= nb then
                return na < nb
            end
            return (a.slot or a.id or 0) < (b.slot or b.id or 0)
        end)
    elseif cfg.order_mode == "Nearest When On Foot" and active_v == nil and dt.has("player_api") then
        local p = dt.player.current()
        if p and p.pos then
            local px, pz = p.pos.x, p.pos.z
            table.sort(list, function(a, b)
                local da = dist_2d(a.pos.x, a.pos.z, px, pz)
                local db = dist_2d(b.pos.x, b.pos.z, px, pz)
                if math.abs(da - db) > 1e-3 then
                    return da < db
                end
                return (a.slot or a.id or 0) < (b.slot or b.id or 0)
            end)
        else
            table.sort(list, function(a, b) return (a.slot or a.id or 0) < (b.slot or b.id or 0) end)
        end
    else
        table.sort(list, function(a, b)
            local sa = a.slot or a.id or 0
            local sb = b.slot or b.id or 0
            if sa ~= sb then
                return sa < sb
            end
            return (a.id or 0) < (b.id or 0)
        end)
    end
    return list
end

local function show_toast(title, sub)
    if not cfg.show_banner then
        return
    end
    banner_title = title
    banner_sub = sub
    banner_until = dt.time.now() + 2.2
end

local function cycle_vehicle(step)
    if not cfg.enabled then
        return
    end
    if dt.input.is_captured() then
        return
    end

    -- Short debounce allows rapid Tab/Tab/Tab cycling while blocking Shift-release bounce after Shift+Tab.
    local now = dt.time.now()
    if (now - last_switch_time) < 0.07 then
        return
    end

    local active_v = dt.vehicle.active()
    local list = ordered_drivable_vehicles(active_v)
    local count = #list
    if count == 0 then
        show_toast("Quick Switch", "No drivable vehicles available")
        last_switch_time = now
        return
    end

    local cur_id = nil
    if pending_id ~= nil and now < pending_until then
        cur_id = pending_id
    elseif active_v then
        cur_id = active_v.id
        last_vehicle_id = active_v.id
    elseif last_vehicle_id ~= nil then
        cur_id = last_vehicle_id
    end

    local cur_idx = nil
    if cur_id ~= nil then
        for i, v in ipairs(list) do
            if v.id == cur_id then
                cur_idx = i
                break
            end
        end
    end

    -- Handle optional "step out on foot" slot when wrapping around while already seated.
    if active_v ~= nil and cfg.include_on_foot and count >= 1 and cur_idx ~= nil then
        if (step > 0 and cur_idx == count) or (step < 0 and cur_idx == 1) then
            local ok, reason = dt.vehicle.exit()
            last_switch_time = now
            if ok then
                pending_id = nil
                pending_until = -10.0
                show_toast("On Foot", string.format("Stepped out  (%d vehicles)", count))
            elseif reason then
                show_toast("Quick Switch Failed", tostring(reason))
            end
            return
        end
    end

    local target_idx
    if cur_idx == nil then
        target_idx = (step >= 0) and 1 or count
    elseif active_v == nil and cfg.order_mode == "Nearest When On Foot" and step > 0 then
        target_idx = 1
    else
        target_idx = ((cur_idx - 1 + step) % count) + 1
    end

    if active_v ~= nil and count == 1 and list[1].id == active_v.id and not cfg.include_on_foot then
        show_toast(format_machine_name(active_v.name), "Only drivable vehicle  [1 / 1]")
        last_switch_time = now
        return
    end

    local target = list[target_idx]
    local origin_pos = active_v and active_v.pos or nil
    if not origin_pos and dt.has("player_api") then
        local p = dt.player.current()
        if p then
            origin_pos = p.pos
        end
    end

    local ok, reason = dt.vehicle.enter(target.id, 0)
    last_switch_time = now
    if ok then
        last_vehicle_id = target.id
        pending_id = target.id
        pending_until = now + 0.25
        local dist_str = ""
        if origin_pos and target.pos then
            local m = math.floor(dist_2d(origin_pos.x, origin_pos.z, target.pos.x, target.pos.z) + 0.5)
            dist_str = string.format("  |  %dm", m)
        end
        show_toast(
            string.format("[%d/%d] %s", target_idx, count, format_machine_name(target.name)),
            string.format("Slot #%d%s", target.slot or target.id, dist_str)
        )
    else
        show_toast("Quick Switch Failed", tostring(reason or "unavailable"))
    end
end

local function rebind_hotkeys()
    if next_hotkey_id ~= nil then
        dt.input.off_hotkey(next_hotkey_id)
        next_hotkey_id = nil
    end
    if prev_hotkey_id ~= nil then
        dt.input.off_hotkey(prev_hotkey_id)
        prev_hotkey_id = nil
    end
    if type(cfg.next_key) == "string" and cfg.next_key ~= "" then
        next_hotkey_id = dt.input.on_hotkey(cfg.next_key, function()
            cycle_vehicle(1)
        end, { when = "gameplay" })
    end
    if type(cfg.prev_key) == "string" and cfg.prev_key ~= "" then
        prev_hotkey_id = dt.input.on_hotkey(cfg.prev_key, function()
            cycle_vehicle(-1)
        end, { when = "gameplay" })
    end
end

if dt.has("mod_config") then
    local loaded = dt.config.register({
        { key = "enabled", label = "Enable Quick Switch", type = "bool", default = true, section = "General" },
        { key = "next_key", label = "Next Vehicle Key", type = "keybind", default = "Tab", section = "Controls" },
        { key = "prev_key", label = "Previous Vehicle Key", type = "keybind", default = "Shift+Tab", section = "Controls" },
        {
            key = "order_mode",
            label = "Vehicle Order",
            type = "choice",
            options = { "Map Order (Slots)", "Nearest When On Foot", "Alphabetical" },
            default = "Map Order (Slots)",
            section = "Behavior",
        },
        { key = "include_on_foot", label = "Cycle Steps Out On Foot", type = "bool", default = false, section = "Behavior" },
        { key = "show_banner", label = "Show Switch Toast", type = "bool", default = true, section = "HUD" },
    }, function(key, val)
        cfg[key] = val
        if key == "next_key" or key == "prev_key" then
            rebind_hotkeys()
        end
    end)
    for k, v in pairs(loaded) do
        cfg[k] = v
    end
end

if dt.has("in_game_ui") then
    dt.ui.panel("quick_switch_toast", "Quick Switch", function(ui)
        if not cfg.enabled or not cfg.show_banner then
            return
        end
        local rem = banner_until - dt.time.now()
        if rem <= 0.0 then
            return
        end
        local alpha = math.min(1.0, rem / 0.35)
        ui.canvas("qs_toast", 280, 44, {
            { "rect", 0, 0, 280, 44, { 0.07, 0.09, 0.12, 0.88 * alpha }, 8 },
            { "border", 0, 0, 280, 44, { 0.92, 0.82, 0.58, 0.85 * alpha }, 8 },
            { "rect", 0, 7, 4, 37, { 0.92, 0.82, 0.58, 0.96 * alpha }, 2 },
            { "text", 14, 7, banner_title, { 0.96, 0.94, 0.88, alpha } },
            { "text", 14, 24, banner_sub, { 0.78, 0.82, 0.88, 0.92 * alpha } },
        })
    end, {
        hud = true,
        frameless = true,
        anchor = "bottom_center",
        offset_y = -88,
        width = 280,
        open = true,
        show_in = "gameplay",
    })
end

rebind_hotkeys()

dt.events.on("map_loaded", function()
    last_vehicle_id = nil
    pending_id = nil
    pending_until = -10.0
    banner_until = -10.0
end)

dt.events.on("map_unloaded", function()
    last_vehicle_id = nil
    pending_id = nil
    pending_until = -10.0
    banner_until = -10.0
end)
