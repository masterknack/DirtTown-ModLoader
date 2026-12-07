-- From the repository root, run: lua tests/lua/trainer.lua
local map = {id = "alpha", name = "Alpha", loaded = true,
    bounds = {min_x = 0, min_z = 0, max_x = 100, max_z = 100}}
local player = {name = "walker", mode = "on_foot", pos = {x = 10, y = 2, z = 20},
    vel = {x = 0, y = 0, z = 0}, yaw = 0, speed_kmh = 4}
local active_vehicle = nil
local sim_time, balance = 100, 500.0
local handlers, panels, calls, saved, vehicle_sets, resource_hooks = {}, {}, {}, {}, {}, {}
local vehicle_teleports = {}
local fly_state = {active = false, noclip = true, speed = 18}
local econ_stats = {balance = 500, starting_balance = 400, total_sales = 150, recovery_paid = 50, net_change = 100}
local tick, hotkey, captured, blocked, local_session = nil, nil, false, false, true
local caps = {in_game_ui = true, map_api = true, player_api = true, player_teleport = true,
    tick_events = true, storage = true, game_session = true, input_api = true,
    economy_api = true, vehicle_api = true, vehicle_top_speed = true,
    vehicle_model_paint = true, toml_doc = true, resource_patch = true, toml_patch = true}

saved.bandvagn_paint_body = {0.2, 0.4, 0.6}
saved.bandvagn_paint_wheels = {0.1, 0.2, 0.3}

local function parse_toml_key(text, dotted)
    local want_sec, want_key = dotted:match("^([^%.]+)%.(.+)$")
    local sec
    for line in text:gmatch("[^\r\n]+") do
        local s = line:match("^%s*%[([%w_]+)%]")
        if s then
            sec = s
        elseif sec == want_sec then
            local val = line:match("^%s*" .. want_key .. "%s*=%s*(.-)%s*$")
            if val then
                local a, b, c = val:match("^%[%s*([%d%.eE+%-]+)%s*,%s*([%d%.eE+%-]+)%s*,%s*([%d%.eE+%-]+)%s*%]$")
                if a then return {tonumber(a), tonumber(b), tonumber(c)} end
                return val
            end
        end
    end
end

local function set_toml_rgb(text, dotted, color)
    local want_sec, want_key = dotted:match("^([^%.]+)%.(.+)$")
    local sec
    local rgb = string.format("[%.6f, %.6f, %.6f]", color[1], color[2], color[3])
    return (text:gsub("[^\r\n]+", function(line)
        local s = line:match("^%s*%[([%w_]+)%]")
        if s then sec = s; return line end
        if sec == want_sec then
            local prefix = line:match("^(%s*" .. want_key .. "%s*=%s*)")
            if prefix then return prefix .. rgb end
        end
        return line
    end))
end

local function noop() end
dt = {
    has = function(name) return caps[name] end, warn = noop, log = noop,
    time = {sim = function() return sim_time end, now = function() return sim_time end},
    economy = {balance = function() return balance end,
        stats = function() econ_stats.balance = balance; return econ_stats end},
    game = {session = function() return {mode = local_session and "local" or "multiplayer",
        local_mutations = local_session} end},
    map = {current = function() return map end, clear_markers = noop},
    player = {current = function() return player end, teleport = function(destination)
        calls[#calls + 1] = {x = destination.x, z = destination.z, with_vehicle = destination.with_vehicle}
        if blocked then return false, "destination_blocked", "solid" end
        player.pos.x, player.pos.z = destination.x, destination.z
        return true
    end,
    fly = function() return fly_state end,
    set_fly = function(enabled, opts)
        fly_state.active = enabled
        if opts and opts.noclip ~= nil then fly_state.noclip = opts.noclip end
        if opts and opts.speed ~= nil then fly_state.speed = opts.speed end
        return true
    end},
    vehicle = {
        active = function() return active_vehicle end,
        list = function() return active_vehicle and {active_vehicle} or {} end,
        get = function(id) return active_vehicle and active_vehicle.id == id and active_vehicle or nil end,
        set = function(id, prop, value)
            vehicle_sets[#vehicle_sets + 1] = {id = id, prop = prop, value = value}
            return true
        end,
        teleport = function(id, dest)
            vehicle_teleports[#vehicle_teleports + 1] = {id = id, x = dest.x, z = dest.z}
            return true
        end,
    },
    paint = {model_parts = function() return {} end},
    toml = {get = parse_toml_key, set = set_toml_rgb},
    on_resource = function(path, cb) resource_hooks[path] = cb end,
    input = {is_captured = function() return captured end, off_hotkey = function() hotkey = nil end,
        on_hotkey = function(combo, callback)
            assert(combo == "Ctrl+Shift+U")
            hotkey = callback
            return 1
        end},
    events = {on = function(name, cb) handlers[name] = cb end, on_tick = function(cb) tick = cb end},
    storage = {get = function(key) return saved[key] end,
        set = function(key, value) saved[key] = value; return true end, save = function() return true end},
    ui = {panel = function(id, _, cb, opts) panels[id] = {draw = cb, open = opts.open} end,
        set_open = function(id, open) panels[id].open = open; return true end},
}
dofile("sdk/examples/lua_trainer/scripts/init.lua")

local last_texts, last_sliders, last_badges, last_banners = {}, {}, {}, {}
local function frame(button, x, z, checkbox, slider_overrides, preset_override)
    last_texts, last_sliders, last_badges, last_banners = {}, {}, {}, {}
    panels.trainer.draw({
        button = function(label) return label == button end,
        slider = function(label, value)
            last_sliders[label] = value
            if slider_overrides and slider_overrides[label] ~= nil then
                return slider_overrides[label], true
            end
            if label == "Teleport X (m)" then return x or value, false end
            if label == "Teleport Z (m)" then return z or value, false end
            return value, false
        end,
        text = function(msg) last_texts[#last_texts + 1] = msg end,
        row = function(label, value) last_texts[#last_texts + 1] = label .. ": " .. value end,
        badge = function(text, kind) last_badges[#last_badges + 1] = {text = text, kind = kind} end,
        banner = function(msg, kind) last_banners[#last_banners + 1] = {msg = msg, kind = kind} end,
        tooltip = noop, is_hovered = function() return false end,
        toggle = function(label, value)
            if label == button then return not value, true end
            return value, false
        end,
        small_button = function(label) return label == button end,
        section = function() return false end,
        begin_scroll = function() return false end, end_scroll = noop,
        presets = function(_, items, current)
            if preset_override ~= nil then return preset_override, true end
            return current, false
        end,
        separator = noop, same_line = noop,
        checkbox = function(_, value)
            if checkbox ~= nil then return checkbox, true end
            return value, false
        end,
    })
end

local function has_text(needle)
    for _, t in ipairs(last_texts) do
        if t:find(needle, 1, true) then return true end
    end
    return false
end

frame("Teleport options")
frame("Save current position to slot")
assert(saved.teleport_waypoint_alpha_1.x == 10 and saved.teleport_waypoint_alpha_1.z == 20)
frame("Teleport to coordinates", 30, 40)
assert(#calls == 0)
tick()
assert(player.pos.x == 30 and player.pos.z == 40)
blocked = true
frame("Undo last teleport")
tick()
assert(#calls == 2 and calls[2].x == 10 and player.pos.x == 30)
blocked = false
frame("Undo last teleport")
player.mode = "seated"
tick()
assert(#calls == 2)
player.mode = "on_foot"
frame("Change undo shortcut")
assert(saved.teleport_undo_hotkey == 2 and hotkey)
captured = true; hotkey(); tick(); assert(#calls == 2)
captured = false; local_session = false; hotkey(); tick(); assert(#calls == 2)
local_session = true; hotkey(); tick()
assert(#calls == 3 and player.pos.x == 10 and player.pos.z == 20)
hotkey(); tick(); assert(#calls == 3)

-- Read-only session stats: walking adds distance, teleport jump does not, credit delta tracks balance.
sim_time = 165
player.pos.x = 13; player.pos.z = 24 -- 5 m walk
balance = 625.5
tick()
frame(nil)
assert(has_text("Stats: 01:05  |  5 m  |  Credits +125.50"))

frame("Teleport to coordinates", 60, 70)
map.id = "beta"; tick(); assert(#calls == 3)
frame("Teleport to waypoint slot"); tick(); assert(#calls == 3)
map.id = "alpha"
frame("Teleport to waypoint slot"); tick(); assert(#calls == 4 and player.pos.x == 10)
frame("Teleport to coordinates", 60, 70)
handlers.map_unloading(); tick(); assert(#calls == 4)
frame("Undo last teleport"); tick(); assert(#calls == 4)
assert(saved.teleport_waypoint_alpha_1.x == 10)
-- After map_unloading, stats reset cleanly on the fresh tick.
frame(nil)
assert(has_text("Stats: 00:00  |  0 m  |  Credits +0.00"))

-- Live vehicle top-speed tuning (wheel & traction vehicles on verified builds).
active_vehicle = {id = 7, name = "bandvagn", speed_kmh = 40.0, top_speed = 20.0, stock_top_speed = 20.0}
frame("Vehicle")
frame(nil, nil, nil, nil, {["Live top speed (%)"] = 125})
assert(has_text("Top speed: 72.0 km/h (stock 72.0 km/h)"))
assert(#last_badges >= 1 and last_badges[1].text == "LIVE")
assert(#last_banners >= 1)
assert(#vehicle_sets == 1 and vehicle_sets[1].id == 7 and vehicle_sets[1].prop == "top_speed"
    and vehicle_sets[1].value == 25.0)
frame(nil, nil, nil, nil, nil, 150)
assert(#vehicle_sets == 2 and vehicle_sets[2].prop == "top_speed" and vehicle_sets[2].value == 30.0)
frame("Restore top speed")
assert(#vehicle_sets == 3 and vehicle_sets[3].prop == "top_speed" and vehicle_sets[3].value == nil)
-- Fail-closed fallback to read-only when capability is absent.
caps.vehicle_top_speed = false
frame(nil)
assert(last_sliders["Live top speed (%)"] == nil and has_text("Configured speed: 72.0 km/h (read-only)"))
caps.vehicle_top_speed = true

-- Bandvagn TOML paint patcher against 27184849 bandvagn.toml syntax (including inline wheel tint table).
local bv_hook = assert(resource_hooks["machines/bandvagn.toml"])
local bv_toml = [[
[paint]
body = [0.896243869, 0.373426734, 0.168018288]
roof = [0.891143312, 0.901306452, 0.854305825]
stripe = [0.968576617, 0.959346601, 0.843389171]
wheels = [0.381091854, 0.423582879, 0.395881258]

[paint_tints]
body = [0.896243869, 0.373426734, 0.168018288]
roof = [0.891143312, 0.901306452, 0.854305825]
stripe = [0.968576617, 0.959346601, 0.843389171]
wheels = { tint = [0.381091854, 0.423582879, 0.395881258], under = "bv_w_" }
]]
local patched_bv = assert(bv_hook({text = bv_toml}))
assert(patched_bv:find("body = [0.200000, 0.400000, 0.600000]", 1, true))
assert(patched_bv:find('wheels = { tint = [0.100000, 0.200000, 0.300000], under = "bv_w_" }', 1, true))

frame("HUD")
assert(panels.trainer_compact_hud.open == false)
frame(nil, nil, nil, true)
assert(panels.trainer_compact_hud.open and saved.compact_hud_enabled)
frame(nil, nil, nil, false)
assert(not panels.trainer_compact_hud.open)

-- Economy stats readout in Credits tab.
frame("Credits")
assert(has_text("Total sales: +150.00"))
assert(has_text("Recovery paid: -50.00"))

-- Restore all live tuning button in Vehicle tab.
caps.vehicle_top_speed = true
frame("Vehicle")
local before_sets = #vehicle_sets
frame("Restore all live tuning")
assert(#vehicle_sets == before_sets + 1 and vehicle_sets[#vehicle_sets].prop == "top_speed" and vehicle_sets[#vehicle_sets].value == nil)

-- Reload Trainer with vehicle_teleport + player_fly capabilities to verify seated teleport, bring vehicle, and Fly / No Clip.
caps.vehicle_teleport = true
caps.player_fly = true
dofile("sdk/examples/lua_trainer/scripts/init.lua")
frame("Fly / No Clip")
assert(fly_state.active == true and fly_state.noclip == true)
frame("No Clip")
assert(fly_state.active == true and fly_state.noclip == false)
frame("Fly / No Clip")
assert(fly_state.active == false)

-- Bring vehicle to on-foot player via dt.vehicle.teleport.
active_vehicle.pos = {x = 12, y = 2, z = 25}
active_vehicle.dir = {x = 0, z = -1}
frame("Bring vehicle here")
tick()
assert(#vehicle_teleports == 1 and vehicle_teleports[1].id == 7)

-- Seated player teleport moves occupied vehicle with player.
player.mode = "seated"
frame("Teleport options")
local calls_before = #calls
frame("Teleport to coordinates", 55, 65)
tick()
assert(#calls == calls_before + 1 and calls[#calls].with_vehicle == true and player.pos.x == 55 and player.pos.z == 65)

-- Exercise Trainer 1.0.0 rebuilt UI path: TabView + Cards + Columns + ComboBox + TextBox + Dynamic Image click-to-teleport.
local created_images, blitted_heightmap, tab_view_ended, seen_badges = {}, false, 0, {}
dt.ui.create_image = function(id, w, h)
    local img = {
        id = id, w = w, h = h,
        blit_heightmap = function() blitted_heightmap = true; return true, 12.0, 48.0 end,
        clear = noop,
    }
    created_images[id] = img
    return img
end
player.mode = "on_foot"
local calls_v10 = #calls
panels.trainer.draw({
    begin_tab_view = function(_, tab_defs, cur)
        for _, t in ipairs(tab_defs) do if t.badge then seen_badges[t.label] = t.badge end end
        return cur, false
    end,
    end_tab_view = function() tab_view_ended = tab_view_ended + 1 end,
    begin_card = noop, end_card = noop,
    begin_columns = noop, next_column = noop, end_columns = noop,
    combobox = function(_, _, cur) return cur, false end,
    text_box = function(_, text) return text, false, false end,
    section = function(title) return title == "Dynamic site map & radar" end,
    image = function(img, opts)
        assert(img == created_images.trainer_site_map and opts and opts.overlays and #opts.overlays >= 4)
        return true, 206, 93, true -- center click -> (50, 50)
    end,
    button = function() return false end,
    small_button = function() return false end,
    slider = function(_, v) return v, false end,
    toggle = function(_, v) return v, false end,
    presets = function(_, _, v) return v, false end,
    keybind = function(_, v) return v, false end,
    text = noop, row = noop, badge = noop, banner = noop, tooltip = noop,
    is_hovered = function() return false end, separator = noop, same_line = noop,
    checkbox = function(_, v) return v, false end,
})
tick()
assert(tab_view_ended == 1 and blitted_heightmap == true)
assert(seen_badges.Vehicle == "LIVE")
assert(#calls == calls_v10 + 1 and math.abs(player.pos.x - 50) < 1 and math.abs(player.pos.z - 50) < 1)

print("Trainer Lua: undo, map change, capture, waypoints, stats, economy stats, live top_speed, bulk restore, Fly/NoClip, vehicle teleport, Bandvagn paint, compact HUD, and Trainer 1.0.0 TabView/ComboBox/TextBox/DynamicImage passed")
