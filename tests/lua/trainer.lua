-- From the repository root, run: lua tests/lua/trainer.lua
local map = {id = "alpha", name = "Alpha", loaded = true,
    bounds = {min_x = 0, min_z = 0, max_x = 100, max_z = 100}}
local player = {name = "walker", mode = "on_foot", pos = {x = 10, y = 2, z = 20},
    vel = {x = 0, y = 0, z = 0}, yaw = 0, speed_kmh = 4}
local handlers, panels, calls, saved = {}, {}, {}, {}
local tick, hotkey, captured, blocked, local_session = nil, nil, false, false, true
local caps = {in_game_ui = true, map_api = true, player_api = true, player_teleport = true,
    tick_events = true, storage = true, game_session = true, input_api = true}

local function noop() end
dt = {
    has = function(name) return caps[name] end, warn = noop,
    game = {session = function() return {mode = local_session and "local" or "multiplayer",
        local_mutations = local_session} end},
    map = {current = function() return map end, clear_markers = noop},
    player = {current = function() return player end, teleport = function(destination)
        calls[#calls + 1] = {x = destination.x, z = destination.z}
        if blocked then return false, "destination_blocked", "solid" end
        player.pos.x, player.pos.z = destination.x, destination.z
        return true
    end},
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

local function frame(button, x, z, checkbox)
    panels.trainer.draw({
        button = function(label) return label == button end,
        slider = function(label, value)
            if label == "Teleport X (m)" then return x or value end
            if label == "Teleport Z (m)" then return z or value end
            return value
        end,
        text = noop, separator = noop, same_line = noop,
        checkbox = function(_, value)
            if checkbox ~= nil then return checkbox, true end
            return value, false
        end,
    })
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

frame("Teleport to coordinates", 60, 70)
map.id = "beta"; tick(); assert(#calls == 3)
frame("Teleport to waypoint slot"); tick(); assert(#calls == 3)
map.id = "alpha"
frame("Teleport to waypoint slot"); tick(); assert(#calls == 4 and player.pos.x == 10)
frame("Teleport to coordinates", 60, 70)
handlers.map_unloading(); tick(); assert(#calls == 4)
frame("Undo last teleport"); tick(); assert(#calls == 4)
assert(saved.teleport_waypoint_alpha_1.x == 10)

frame("HUD")
assert(panels.trainer_compact_hud.open == false)
frame(nil, nil, nil, true)
assert(panels.trainer_compact_hud.open and saved.compact_hud_enabled)
frame(nil, nil, nil, false)
assert(not panels.trainer_compact_hud.open)
print("Trainer Lua: undo, map change, capture, waypoints, and compact HUD passed")
