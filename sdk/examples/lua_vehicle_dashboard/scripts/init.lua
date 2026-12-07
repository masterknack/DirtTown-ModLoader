-- Vehicle Dashboard 1.0.0 — 3-Dial Analog Instrument Cluster (RPM, Speedometer + ODO/mth, Fuel)
if not dt.has("in_game_ui") or not dt.has("vehicle_api") or not dt.has("frame_events") then
    dt.warn("Vehicle Dashboard requires in_game_ui, vehicle_api, and frame_events; inactive on this build.")
    return
end

local PANEL_ID = "vehicle_dashboard_hud"
local BASE_W = 432
local BASE_H = 168
local STORAGE_KEY = "vehicle_stats_v1"

local cfg = {
    enabled = true,
    hide_native_vehicle = false,
    units = "Metric (km/h, km, L)",
    position = "Bottom Right",
    scale = 1.0,
    offset_x = 0,
    offset_y = 0,
    opacity = 0.95,
    fuel_mode = "Simulated (Consumption + Refuel)",
    tank_liters = 220,
    fuel_rate = 1.0,
    refuel_key = "Ctrl+R",
    show_vehicle_name = true,
}

local ANCHOR_MAP = {
    ["Bottom Right"] = { anchor = "bottom_right", bx = -18, by = -18 },
    ["Bottom Center"] = { anchor = "bottom_center", bx = 0, by = -18 },
    ["Bottom Left"] = { anchor = "bottom_left", bx = 18, by = -18 },
}

local DEG2RAD = math.pi / 180.0
local START_DEG = 225.0
local SWEEP_DEG = 270.0
local END_DEG = START_DEG + SWEEP_DEG

local vehicle_stats = dt.has("storage") and dt.storage.get(STORAGE_KEY, {}) or {}
if type(vehicle_stats) ~= "table" then
    vehicle_stats = {}
end

local cached_vehicle = nil
local current_map_id = "default"
local active_stat_key = nil
local last_burn_lph = 0.0
local save_timer = 0.0
local native_hidden = false
local refuel_hotkey_id = nil

-- Smoothed gauge needle positions (exponentially damped).
local disp_rpm = 0.0
local disp_speed = 0.0
local disp_fuel = 100.0
local smoothed_for_key = nil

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

local function make_stat_key(v)
    return string.format("%s:%s:%d", tostring(current_map_id or "default"), tostring(v.name), tonumber(v.slot or v.id or 0))
end

local function ensure_stat_entry(key)
    local st = vehicle_stats[key]
    if type(st) ~= "table" then
        st = { odo_km = 0.0, engine_hours = 0.0, fuel_pct = 100.0 }
        vehicle_stats[key] = st
    else
        st.odo_km = tonumber(st.odo_km) or 0.0
        st.engine_hours = tonumber(st.engine_hours) or 0.0
        if st.fuel_pct == nil then
            st.fuel_pct = 100.0
        else
            st.fuel_pct = math.max(0.0, math.min(100.0, tonumber(st.fuel_pct) or 100.0))
        end
    end
    return st
end

local function persist_stats()
    if dt.has("storage") then
        dt.storage.set(STORAGE_KEY, vehicle_stats)
    end
    save_timer = 0.0
end

local function sync_native_vehicle_hud(should_hide)
    if not dt.has("native_hud_api") then
        return
    end
    if should_hide and not native_hidden then
        if dt.hud.set_visible("vehicle_hud", false) then
            native_hidden = true
        end
    elseif (not should_hide) and native_hidden then
        dt.hud.set_visible("vehicle_hud", true)
        native_hidden = false
    end
end

local function col_a(r, g, b, a)
    return { r, g, b, math.max(0.0, math.min(1.0, a * cfg.opacity)) }
end

local function get_scale()
    return math.max(0.65, math.min(2.00, tonumber(cfg.scale) or 1.0))
end

local function panel_dims()
    local sc = get_scale()
    return math.floor(BASE_W * sc + 0.5), math.floor(BASE_H * sc + 0.5), sc
end

local function dial_pt(cx, cy, radius, deg)
    local rad = deg * DEG2RAD
    return cx + math.sin(rad) * radius, cy - math.cos(rad) * radius
end

local function add_needle(cmds, cx, cy, len, tail_len, half_w, deg, fill_col, cap_r, boss_col, cap_col, sc)
    local rad = deg * DEG2RAD
    local sx, sy = math.sin(rad), -math.cos(rad)
    local px, py = -sy, sx
    local tip_x, tip_y = cx + sx * len, cy + sy * len
    local base_cx, base_cy = cx - sx * tail_len, cy - sy * tail_len
    local lx, ly = base_cx + px * half_w, base_cy + py * half_w
    local rx, ry = base_cx - px * half_w, base_cy - py * half_w
    cmds[#cmds + 1] = { "tri", tip_x, tip_y, lx, ly, rx, ry, fill_col }
    cmds[#cmds + 1] = { "circle", cx, cy, cap_r + 1.8 * (sc or 1.0), boss_col }
    cmds[#cmds + 1] = { "circle", cx, cy, cap_r, cap_col }
end

local function choose_speed_scale(v, is_imperial)
    local factor = is_imperial and 2.236936 or 3.6
    local raw_max = (v and v.top_speed and v.top_speed > 0.5) and (v.top_speed * factor) or 45.0
    for _, step in ipairs({ 40, 60, 80, 100, 120, 160 }) do
        if raw_max <= step - 2 then
            return step
        end
    end
    return 160
end

local function choose_rpm_scale(v)
    local raw_max = (v and v.rpm_max and v.rpm_max > 500) and v.rpm_max or 2400
    if raw_max <= 2200 then return 2500, 5 end
    if raw_max <= 3000 then return 3000, 6 end
    if raw_max <= 4000 then return 4000, 8 end
    if raw_max <= 6000 then return 6000, 6 end
    return 8000, 8
end

local function render_dashboard(ui)
    if not cfg.enabled then
        return
    end

    local v = cached_vehicle or dt.vehicle.active()
    if not v or v.name == "walker" then
        return
    end
    local stat_k = active_stat_key or make_stat_key(v)
    local st = ensure_stat_entry(stat_k)
    local is_imperial = (cfg.units == "Imperial (mph, mi, gal)")
    local op = cfg.opacity

    local bezel_gold = col_a(0.92, 0.82, 0.58, 0.94)
    local bezel_dark = col_a(0.14, 0.16, 0.20, 0.96)
    local dial_bg = col_a(0.06, 0.08, 0.11, 0.92)
    local shadow_col = col_a(0.02, 0.03, 0.04, 0.55)
    local track_col = col_a(0.16, 0.19, 0.24, 0.90)
    local tick_major = col_a(0.90, 0.88, 0.82, 0.92)
    local tick_minor = col_a(0.54, 0.60, 0.68, 0.72)
    local label_col = col_a(0.86, 0.88, 0.90, 0.95)
    local dim_col = col_a(0.66, 0.72, 0.80, 0.88)
    local cap_dark = col_a(0.11, 0.13, 0.17, 1.0)

    local pw, ph, sc = panel_dims()
    local function S(val) return val * sc end

    local cmds = {
        { "clear" },
    }

    -- Optional top machine badge pill above center dial
    if cfg.show_vehicle_name then
        local title = format_machine_name(v.name)
        if v.range and v.range_count and v.range_count > 0 then
            title = string.format("%s  [R%d/%d]", title, v.range, v.range_count)
        end
        local badge_w = math.max(150, S(180))
        local badge_h = math.max(18, S(18))
        local badge_x = pw * 0.5 - badge_w * 0.5
        local badge_y = S(2)
        cmds[#cmds + 1] = { "rect", badge_x, badge_y, badge_w, badge_h, col_a(0.06, 0.08, 0.11, 0.90), math.min(18, S(9)) }
        cmds[#cmds + 1] = { "border", badge_x, badge_y, badge_w, badge_h, col_a(0.92, 0.82, 0.58, 0.80), math.max(1.0, S(1.2)) }
        cmds[#cmds + 1] = { "text", pw * 0.5, badge_y + badge_h * 0.5, title, bezel_gold, "center" }
    end

    -- 1) LEFT DIAL: TACHOMETER (RPM x1000)
    do
        local cx, cy, r = S(74), S(96), S(54)
        local rpm_max_scale, rpm_divs = choose_rpm_scale(v)
        local rpm_ratio = math.max(0.0, math.min(1.0, disp_rpm / rpm_max_scale))
        local red_start_frac = (v.rpm_max and v.rpm_max > 500)
            and math.max(0.55, math.min(0.94, (v.rpm_max * 0.90) / rpm_max_scale))
            or 0.84
        local red_deg = START_DEG + SWEEP_DEG * red_start_frac
        local rpm_deg = START_DEG + SWEEP_DEG * rpm_ratio

        cmds[#cmds + 1] = { "circle", cx, cy + S(2), r + S(3.5), shadow_col }
        cmds[#cmds + 1] = { "circle", cx, cy, r - S(0.5), dial_bg }
        cmds[#cmds + 1] = { "arc", cx, cy, r - S(11.5), r - S(5.5), START_DEG, END_DEG, track_col }
        cmds[#cmds + 1] = { "arc", cx, cy, r - S(11.5), r - S(5.5), red_deg, END_DEG, col_a(0.86, 0.24, 0.20, 0.88) }
        if rpm_deg > START_DEG + 1.0 then
            local arc_col = (rpm_ratio >= red_start_frac)
                and col_a(0.98, 0.34, 0.24, 0.96)
                or col_a(0.32, 0.78, 0.96, 0.94)
            cmds[#cmds + 1] = { "arc", cx, cy, r - S(11.5), r - S(5.5), START_DEG, rpm_deg, arc_col }
        end

        for i = 0, rpm_divs do
            local deg = START_DEG + SWEEP_DEG * (i / rpm_divs)
            local x0, y0 = dial_pt(cx, cy, r - S(12.5), deg)
            local x1, y1 = dial_pt(cx, cy, r - S(4.5), deg)
            local tc = ((i / rpm_divs) >= red_start_frac) and col_a(0.98, 0.36, 0.30, 0.96) or tick_major
            cmds[#cmds + 1] = { "line", x0, y0, x1, y1, tc, math.max(1.2, S(1.8)) }
            local lx, ly = dial_pt(cx, cy, r - S(21.5), deg)
            local num = (rpm_max_scale / 1000.0) * (i / rpm_divs)
            local lbl = (math.abs(num - math.floor(num + 0.5)) < 0.05)
                and tostring(math.floor(num + 0.5))
                or string.format("%.1f", num)
            cmds[#cmds + 1] = { "text", lx, ly, lbl, label_col, "center" }
            if i < rpm_divs then
                local mid_deg = deg + (SWEEP_DEG / rpm_divs) * 0.5
                local mx0, my0 = dial_pt(cx, cy, r - S(9.5), mid_deg)
                local mx1, my1 = dial_pt(cx, cy, r - S(5.5), mid_deg)
                cmds[#cmds + 1] = { "line", mx0, my0, mx1, my1, tick_minor, math.max(1.0, S(1.2)) }
            end
        end

        cmds[#cmds + 1] = { "ring", cx, cy, r - S(2.0), r + S(1.5), bezel_dark }
        cmds[#cmds + 1] = { "ring", cx, cy, r - S(0.5), r + S(1.6), bezel_gold }
        cmds[#cmds + 1] = { "text", cx, cy - S(15), "RPM", dim_col, "center" }
        cmds[#cmds + 1] = { "text", cx, cy + S(31), string.format("%d", math.floor(disp_rpm + 0.5)), label_col, "center" }
        add_needle(cmds, cx, cy, r - S(14.0), S(9.0), S(2.8), rpm_deg,
                   col_a(0.98, 0.42, 0.20, 0.98), S(4.5), bezel_gold, cap_dark, sc)
    end

    -- 2) CENTER DIAL: SPEEDOMETER + ODOMETER / ENGINE HOURS LCD
    do
        local cx, cy, r = S(216), S(92), S(68)
        local spd_scale = choose_speed_scale(v, is_imperial)
        local spd_val = disp_speed * (is_imperial and 2.236936 or 3.6)
        local spd_ratio = math.max(0.0, math.min(1.0, spd_val / spd_scale))
        local spd_deg = START_DEG + SWEEP_DEG * spd_ratio
        local major_step = (spd_scale >= 120) and 20 or 10
        local major_cnt = math.floor(spd_scale / major_step)

        cmds[#cmds + 1] = { "circle", cx, cy + S(2), r + S(4.0), shadow_col }
        cmds[#cmds + 1] = { "circle", cx, cy, r - S(0.5), dial_bg }
        cmds[#cmds + 1] = { "arc", cx, cy, r - S(13.0), r - S(6.0), START_DEG, END_DEG, track_col }
        if spd_deg > START_DEG + 1.0 then
            cmds[#cmds + 1] = { "arc", cx, cy, r - S(13.0), r - S(6.0), START_DEG, spd_deg, col_a(0.94, 0.78, 0.34, 0.95) }
        end

        for i = 0, major_cnt do
            local deg = START_DEG + SWEEP_DEG * (i / major_cnt)
            local x0, y0 = dial_pt(cx, cy, r - S(14.5), deg)
            local x1, y1 = dial_pt(cx, cy, r - S(5.0), deg)
            cmds[#cmds + 1] = { "line", x0, y0, x1, y1, tick_major, math.max(1.3, S(2.0)) }
            local lx, ly = dial_pt(cx, cy, r - S(24.0), deg)
            cmds[#cmds + 1] = { "text", lx, ly, tostring(i * major_step), label_col, "center" }
            if i < major_cnt then
                local mid_deg = deg + (SWEEP_DEG / major_cnt) * 0.5
                local mx0, my0 = dial_pt(cx, cy, r - S(10.5), mid_deg)
                local mx1, my1 = dial_pt(cx, cy, r - S(6.0), mid_deg)
                cmds[#cmds + 1] = { "line", mx0, my0, mx1, my1, tick_minor, math.max(1.0, S(1.3)) }
            end
        end

        cmds[#cmds + 1] = { "ring", cx, cy, r - S(3.0), r + S(1.8), bezel_dark }
        cmds[#cmds + 1] = { "ring", cx, cy, r - S(0.6), r + S(2.0), bezel_gold }

        -- Digital trip LCD card anchored in lower dial arc
        local bw = math.max(82, S(88))
        local bh = math.max(36, S(36))
        local bx, by = cx - bw * 0.5, cy + S(19)
        cmds[#cmds + 1] = { "rect", bx, by, bw, bh, col_a(0.03, 0.06, 0.08, 0.94), math.min(8, S(4)) }
        cmds[#cmds + 1] = { "border", bx, by, bw, bh, col_a(0.45, 0.55, 0.66, 0.55), math.max(1.0, S(1.0)) }
        local unit_str = is_imperial and "mph" or "km/h"
        local odo_val = st.odo_km * (is_imperial and 0.621371 or 1.0)
        local odo_u = is_imperial and "mi" or "km"
        cmds[#cmds + 1] = { "text", cx, by + math.max(7, S(8)), string.format("%d %s", math.floor(spd_val + 0.5), unit_str), bezel_gold, "center" }
        cmds[#cmds + 1] = { "text", cx, by + bh * 0.54, string.format("%.1f %s", odo_val, odo_u), col_a(0.68, 0.90, 0.78, 0.95), "center" }
        cmds[#cmds + 1] = { "text", cx, by + bh - math.max(6, S(6)), string.format("%.1f mth", st.engine_hours), dim_col, "center" }

        add_needle(cmds, cx, cy, r - S(16.0), S(10.0), S(3.2), spd_deg,
                   col_a(0.98, 0.28, 0.24, 0.98), S(5.5), bezel_gold, cap_dark, sc)
    end

    -- 3) RIGHT DIAL: CIRCULAR FUEL GAUGE
    do
        local cx, cy, r = S(358), S(96), S(54)
        local fuel_pct = (cfg.fuel_mode == "Display Only (100%)") and 100.0 or disp_fuel
        local fuel_frac = math.max(0.0, math.min(1.0, fuel_pct / 100.0))
        local res_deg = START_DEG + SWEEP_DEG * 0.15
        local fuel_deg = START_DEG + SWEEP_DEG * fuel_frac
        local low_fuel = (cfg.fuel_mode ~= "Display Only (100%)") and (fuel_pct <= 15.0)

        cmds[#cmds + 1] = { "circle", cx, cy + S(2), r + S(3.5), shadow_col }
        cmds[#cmds + 1] = { "circle", cx, cy, r - S(0.5), dial_bg }
        cmds[#cmds + 1] = { "arc", cx, cy, r - S(11.5), r - S(5.5), START_DEG, END_DEG, track_col }
        cmds[#cmds + 1] = { "arc", cx, cy, r - S(11.5), r - S(5.5), START_DEG, res_deg, col_a(0.88, 0.24, 0.20, 0.90) }
        if fuel_deg > START_DEG + 1.0 then
            local fcol = low_fuel
                and col_a(0.98, 0.30, 0.22, 0.96)
                or col_a(0.32, 0.86, 0.56, 0.92)
            cmds[#cmds + 1] = { "arc", cx, cy, r - S(11.5), r - S(5.5), START_DEG, fuel_deg, fcol }
        end

        for i = 0, 8 do
            local deg = START_DEG + SWEEP_DEG * (i / 8.0)
            local major = (i % 2 == 0)
            local x0, y0 = dial_pt(cx, cy, major and (r - S(12.5)) or (r - S(9.5)), deg)
            local x1, y1 = dial_pt(cx, cy, r - S(5.0), deg)
            local tc = (i <= 1) and col_a(0.98, 0.36, 0.30, 0.96) or (major and tick_major or tick_minor)
            cmds[#cmds + 1] = { "line", x0, y0, x1, y1, tc, major and math.max(1.2, S(1.8)) or math.max(1.0, S(1.2)) }
        end

        local ex, ey = dial_pt(cx, cy, r - S(21.0), START_DEG)
        local hx, hy = dial_pt(cx, cy, r - S(21.0), START_DEG + SWEEP_DEG * 0.5)
        local fx, fy = dial_pt(cx, cy, r - S(21.0), END_DEG)
        cmds[#cmds + 1] = { "text", ex, ey, "E", col_a(0.98, 0.36, 0.30, 0.98), "center" }
        cmds[#cmds + 1] = { "text", hx, hy, "1/2", label_col, "center" }
        cmds[#cmds + 1] = { "text", fx, fy, "F", col_a(0.45, 0.92, 0.62, 0.98), "center" }

        cmds[#cmds + 1] = { "ring", cx, cy, r - S(2.0), r + S(1.5), bezel_dark }
        cmds[#cmds + 1] = { "ring", cx, cy, r - S(0.5), r + S(1.6), bezel_gold }

        if low_fuel then
            local blink = (math.floor(dt.time.now() * 2.5) % 2 == 0)
            local lfw, lfh = math.max(58, S(60)), math.max(14, S(14))
            local lfy = cy - S(15)
            cmds[#cmds + 1] = { "rect", cx - lfw * 0.5, lfy - lfh * 0.5, lfw, lfh, col_a(0.75, 0.14, 0.12, blink and 0.95 or 0.45), math.min(8, S(4)) }
            cmds[#cmds + 1] = { "text", cx, lfy, "LOW FUEL", col_a(1.0, 0.96, 0.90, 1.0), "center" }
        else
            cmds[#cmds + 1] = { "text", cx, cy - S(15), "FUEL", dim_col, "center" }
        end

        local burn_disp = is_imperial and (last_burn_lph * 0.264172) or last_burn_lph
        local burn_u = is_imperial and "g/h" or "L/h"
        local bottom_lbl = (cfg.fuel_mode == "Display Only (100%)")
            and string.format("%d%%", math.floor(fuel_pct + 0.5))
            or string.format("%d%% %.1f%s", math.floor(fuel_pct + 0.5), burn_disp, burn_u)
        cmds[#cmds + 1] = { "text", cx, cy + S(31), bottom_lbl, label_col, "center" }
        add_needle(cmds, cx, cy, r - S(14.0), S(9.0), S(2.8), fuel_deg,
                   col_a(0.98, 0.72, 0.24, 0.98), S(4.5), bezel_gold, cap_dark, sc)
    end

    ui.canvas("vehicle_dash_cluster", pw, ph, cmds)
end

local function register_dashboard_panel()
    local is_custom = (cfg.position == "Custom (Manual X/Y)")
    local spec = ANCHOR_MAP[cfg.position] or ANCHOR_MAP["Bottom Right"]
    local pw = panel_dims()
    local opts = {
        hud = true,
        frameless = true,
        width = pw,
        open = (cfg.enabled == true),
        show_in = "gameplay",
    }
    if is_custom then
        opts.x = cfg.offset_x or 40
        opts.y = cfg.offset_y or 40
    else
        opts.anchor = spec.anchor
        opts.offset_x = spec.bx + (cfg.offset_x or 0)
        opts.offset_y = spec.by + (cfg.offset_y or 0)
    end
    dt.ui.panel(PANEL_ID, "Vehicle Dashboard", render_dashboard, opts)
end

local function refuel_active_vehicle()
    if not cfg.enabled or not cached_vehicle or not active_stat_key then
        return
    end
    if dt.input and dt.input.is_captured and dt.input.is_captured() then
        return
    end
    local st = ensure_stat_entry(active_stat_key)
    st.fuel_pct = 100.0
    disp_fuel = 100.0
    persist_stats()
    dt.notify(string.format("%s: tank refilled to 100%%", format_machine_name(cached_vehicle.name)), "ok", 2.5)
end

local function rebind_refuel_hotkey()
    if refuel_hotkey_id ~= nil and dt.input and dt.input.off_hotkey then
        dt.input.off_hotkey(refuel_hotkey_id)
        refuel_hotkey_id = nil
    end
    if dt.has("input_api") and type(cfg.refuel_key) == "string" and cfg.refuel_key ~= "" then
        refuel_hotkey_id = dt.input.on_hotkey(cfg.refuel_key, refuel_active_vehicle, { when = "gameplay" })
    end
end

if dt.has("mod_config") then
    local loaded = dt.config.register({
        { key = "enabled", label = "Enable Vehicle Dashboard", type = "bool", default = true, section = "Display" },
        { key = "hide_native_vehicle", label = "Hide Vanilla Vehicle Card", type = "bool", default = false, section = "Display" },
        { key = "show_vehicle_name", label = "Show Vehicle Name Badge", type = "bool", default = true, section = "Display" },
        {
            key = "units",
            label = "Units",
            type = "choice",
            options = { "Metric (km/h, km, L)", "Imperial (mph, mi, gal)" },
            default = "Metric (km/h, km, L)",
            section = "Display",
        },
        {
            key = "position",
            label = "Screen Position",
            type = "choice",
            options = { "Bottom Right", "Bottom Center", "Bottom Left", "Custom (Manual X/Y)" },
            default = "Bottom Right",
            section = "Layout",
        },
        { key = "scale", label = "HUD Scale", type = "float", default = 1.0, min = 0.65, max = 2.00, step = 0.05, section = "Layout" },
        { key = "offset_x", label = "Horizontal Offset / X", type = "int", default = 0, min = -960, max = 1920, step = 8, unit = "px", section = "Layout" },
        { key = "offset_y", label = "Vertical Offset / Y", type = "int", default = 0, min = -540, max = 1080, step = 8, unit = "px", section = "Layout" },
        { key = "opacity", label = "Opacity", type = "float", default = 0.95, min = 0.50, max = 1.00, step = 0.05, section = "Layout" },
        {
            key = "fuel_mode",
            label = "Fuel Simulation",
            type = "choice",
            options = { "Simulated (Consumption + Refuel)", "Display Only (100%)" },
            default = "Simulated (Consumption + Refuel)",
            section = "Fuel",
        },
        { key = "tank_liters", label = "Tank Capacity", type = "int", default = 220, min = 60, max = 600, step = 20, unit = "L", section = "Fuel" },
        { key = "fuel_rate", label = "Fuel Burn Multiplier", type = "float", default = 1.0, min = 0.25, max = 3.0, step = 0.25, section = "Fuel" },
        { key = "refuel_key", label = "Refuel Hotkey", type = "keybind", default = "Ctrl+R", section = "Fuel" },
    }, function(key, val)
        cfg[key] = val
        if key == "enabled" or key == "position" or key == "scale" or key == "offset_x" or key == "offset_y" then
            register_dashboard_panel()
        end
        if key == "enabled" or key == "hide_native_vehicle" then
            sync_native_vehicle_hud(cfg.enabled and cfg.hide_native_vehicle and cached_vehicle ~= nil)
        end
        if key == "refuel_key" then
            rebind_refuel_hotkey()
        end
    end)
    for k, v in pairs(loaded) do
        cfg[k] = v
    end
end

if dt.has("map_api") then
    local m = dt.map.current()
    if m and m.id then
        current_map_id = m.id
    end
end

dt.events.on_frame(function(frame)
    local fdt = math.max(0.0, math.min(0.1, tonumber(frame.dt) or 0.016))
    local v = (frame.state == "gameplay") and dt.vehicle.active() or nil
    if v and v.name == "walker" then
        v = nil
    end

    if v ~= nil then
        local key = make_stat_key(v)
        local st = ensure_stat_entry(key)
        if active_stat_key ~= nil and active_stat_key ~= key then
            persist_stats()
        end
        active_stat_key = key

        local speed_ms = math.max(0.0, tonumber(v.speed) or 0.0)
        local raw_rpm = (v.rpm and v.rpm >= 0.0) and v.rpm or 0.0
        local max_rpm = (v.rpm_max and v.rpm_max > 500.0) and v.rpm_max or 2400.0
        local rpm_frac = math.max(0.0, math.min(1.2, raw_rpm / max_rpm))
        local load_frac = math.max(0.0, math.min(1.0, math.max(rpm_frac, speed_ms / math.max(5.0, tonumber(v.top_speed) or 15.0))))

        if frame.state == "gameplay" then
            st.odo_km = st.odo_km + (speed_ms * fdt) / 1000.0
            local engine_on = (raw_rpm > 120.0) or (speed_ms > 0.25)
            if engine_on then
                st.engine_hours = st.engine_hours + (fdt / 3600.0)
            end
            if cfg.fuel_mode == "Simulated (Consumption + Refuel)" and engine_on then
                last_burn_lph = (2.2 + 24.0 * (load_frac ^ 1.35)) * (cfg.fuel_rate or 1.0)
                local tank_l = math.max(20.0, tonumber(cfg.tank_liters) or 220.0)
                local pct_loss = (last_burn_lph * (fdt / 3600.0) / tank_l) * 100.0
                st.fuel_pct = math.max(0.0, st.fuel_pct - pct_loss)
            else
                last_burn_lph = 0.0
            end
            save_timer = save_timer + fdt
            if save_timer >= 8.0 then
                persist_stats()
            end
        end

        if smoothed_for_key ~= key then
            disp_rpm = raw_rpm
            disp_speed = speed_ms
            disp_fuel = st.fuel_pct
            smoothed_for_key = key
        else
            local smooth = 1.0 - math.exp(-12.0 * fdt)
            disp_rpm = disp_rpm + (raw_rpm - disp_rpm) * smooth
            disp_speed = disp_speed + (speed_ms - disp_speed) * smooth
            disp_fuel = disp_fuel + (st.fuel_pct - disp_fuel) * math.min(1.0, smooth * 0.5)
        end
    else
        if active_stat_key ~= nil then
            persist_stats()
            active_stat_key = nil
        end
        last_burn_lph = 0.0
    end

    cached_vehicle = v
    sync_native_vehicle_hud(cfg.enabled and cfg.hide_native_vehicle and cached_vehicle ~= nil and frame.state == "gameplay")
end)

dt.events.on("map_loaded", function(m)
    if m and m.id then
        current_map_id = m.id
    end
    smoothed_for_key = nil
end)

dt.events.on("map_unloaded", function()
    persist_stats()
    cached_vehicle = nil
    active_stat_key = nil
    smoothed_for_key = nil
    sync_native_vehicle_hud(false)
end)

register_dashboard_panel()
rebind_refuel_hotkey()
