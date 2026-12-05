-- Vehicle instruments for Dirt Town.
-- Uses live speed and engine RPM from the ModLoader vehicle API.

local PANEL_ID = "realistic_vehicle_hud"
local FEATURE_ID = "hide_native_hud"

if not dt.has("in_game_ui") or not dt.has("frame_events") then
    dt.warn("Realistic Vehicle HUD needs in_game_ui and frame_events; native HUD was left unchanged")
    return
end

local has_vehicle_api = dt.has("vehicle_api")
local has_feature_api = dt.has("game_features")
local has_native_hud_api = dt.has("native_hud_api")
local has_storage = dt.has("storage")

local speed_unit = "kmh"
if has_storage then
    local saved_unit = dt.storage.get("speed_unit", "kmh")
    if saved_unit == "mph" then speed_unit = "mph" end
end

local cached_vehicle = nil
local frame_state = "loading"
local refresh_elapsed = 1.0
local native_override = nil

local function restore_native_hud()
    if native_override == "feature" then
        dt.game.clear_feature(FEATURE_ID)
    elseif native_override == "slots" then
        dt.hud.clear()
    end
    native_override = nil
end

local function hide_native_hud()
    if native_override then return end

    if has_feature_api then
        local applied = dt.game.set_feature_enabled(FEATURE_ID, true, "session")
        if applied then
            native_override = "feature"
            return
        end
    end

    if has_native_hud_api then
        local slots = dt.hud.list()
        if #slots > 0 then
            for _, slot in ipairs(slots) do
                dt.hud.set_visible(slot, false)
            end
            native_override = "slots"
        end
    end
end

local function refresh_telemetry()
    local vehicle = has_vehicle_api and dt.vehicle.active() or nil
    -- The game represents the player on foot as a machine named "walker".
    cached_vehicle = vehicle and vehicle.name ~= "walker" and vehicle or nil
end

local function update_native_hud()
    local gameplay = frame_state == "gameplay" or frame_state == "pause"
    local panel_active = dt.ui.is_visible() and dt.ui.is_open(PANEL_ID)
    local should_hide = gameplay and panel_active and cached_vehicle ~= nil

    if should_hide then
        hide_native_hud()
    else
        restore_native_hud()
    end
end

dt.events.on_frame(function(frame)
    frame_state = frame.state
    refresh_elapsed = refresh_elapsed + math.min(math.max(frame.dt, 0.0), 1.0)
    if refresh_elapsed >= 0.10 then
        refresh_elapsed = 0.0
        refresh_telemetry()
    end
    update_native_hud()
end)

dt.events.on("map_unloading", function()
    cached_vehicle = nil
    restore_native_hud()
end)

local function display_speed(value)
    if speed_unit == "mph" then return value * 0.621371 end
    return value
end

local function speed_label()
    return speed_unit == "mph" and "MPH" or "KM/H"
end

local function render_panel(ui)
    if not has_vehicle_api then
        ui.header("VEHICLE API UNAVAILABLE")
        ui.text("This ModLoader build does not expose vehicle telemetry.", "warn")
        return
    end

    local vehicle = cached_vehicle
    if not vehicle then
        ui.header("SPEEDOMETER STANDBY")
        ui.text("Enter a vehicle to activate the speedometer.", "muted")
        return
    end

    local speed_kmh = tonumber(vehicle.speed_kmh)
    if not speed_kmh and tonumber(vehicle.speed) then speed_kmh = vehicle.speed * 3.6 end
    speed_kmh = speed_kmh or 0.0
    ui.header("SPEEDOMETER")
    ui.header(string.format("%03.0f %s", display_speed(speed_kmh), speed_label()))

    local rpm = vehicle.rpm
    local rpm_max = vehicle.rpm_max
    if rpm ~= nil then
        local label = string.format("%.0f RPM", rpm)
        if rpm_max and rpm_max > 0 then
            ui.progress(math.min(1.0, math.max(0.0, rpm / rpm_max)), label)
        else
            ui.text(label)
        end
    else
        ui.text("RPM --", "muted")
    end

    local top_speed = tonumber(vehicle.top_speed)
    if top_speed and top_speed > 0 then
        local max_display = display_speed(top_speed * 3.6)
        local fraction = math.min(1.0, math.max(0.0, speed_kmh / (top_speed * 3.6)))
        ui.progress(fraction, string.format("0 - %.0f %s", max_display, speed_label()))
    else
        ui.text("MAX SPEED SCALE UNAVAILABLE", "muted")
    end

    ui.separator()
    if ui.button("KM/H", speed_unit == "kmh") then
        speed_unit = "kmh"
        if has_storage then dt.storage.set("speed_unit", speed_unit) end
    end
    ui.same_line()
    if ui.button("MPH", speed_unit == "mph") then
        speed_unit = "mph"
        if has_storage then dt.storage.set("speed_unit", speed_unit) end
    end
    ui.same_line()
    if ui.button("RESTORE ORIGINAL HUD") then
        dt.ui.set_open(PANEL_ID, false)
    end

    if not has_feature_api and not has_native_hud_api then
        ui.text("HUD replacement unavailable on this build.", "warn")
    end
end

dt.ui.panel(PANEL_ID, "VEHICLE INSTRUMENTS", render_panel, {
    anchor = "bottom_center",
    offset_x = 0,
    offset_y = -68,
    width = 430,
    open = true,
    hud = true,
    show_in = "gameplay",
    hotkey = "Ctrl+Shift+V",
    toolbar = "VHUD",
})

dt.log("Realistic Vehicle HUD loaded (Ctrl+Shift+V / VHUD toggles the instrument panel)")
