-- SDK Example: Fixed-timestep simulation ticks (`dt.events.on_tick`) + live `dt.input.*` monitor.

local sim_ticks = 0
local sim_time = 0.0
local last_step_dt = 0.0
local brake_taps = 0
local camera_taps = 0
local drive_axis = 0.0
local steer_axis = 0.0
local brake_down = false
local jump_down = false

if dt.has("tick_events") then
    dt.events.on_tick(function(step_dt, tick)
        sim_ticks = tick
        last_step_dt = step_dt
        sim_time = sim_time + step_dt

        if dt.has("input_api") then
            drive_axis = dt.input.axis("machines.drive")
            steer_axis = dt.input.axis("machines.steer")
            brake_down = dt.input.is_down("machines.brake")
            jump_down = dt.input.is_down("player.jump")

            if dt.input.just_pressed("machines.brake") then
                brake_taps = brake_taps + 1
            end
            if dt.input.just_pressed("player.camera") then
                camera_taps = camera_taps + 1
            end
        end
    end)
    dt.log("Registered on_tick listener")
else
    dt.warn("tick_events capability unavailable on this build")
end

if dt.has("in_game_ui") then
    dt.ui.panel("tick_input_hud", "Tick & Input Monitor", function(ui)
        ui.header("Simulation")
        ui.text(string.format("Ticks: %d  (%.1f s)", sim_ticks, sim_time), "ok")
        if last_step_dt > 0 then
            ui.text(string.format("Fixed dt: %.4f s (%.0f Hz)", last_step_dt, 1.0 / last_step_dt), "muted")
        else
            ui.text("Waiting for gameplay session...", "muted")
        end

        ui.separator()
        ui.header("Live Input")
        if not dt.has("input_api") then
            ui.text("input_api unavailable", "warn")
            return
        end
        if dt.input.is_captured() then
            ui.text("Input muted (menu / UI active)", "warn")
        else
            ui.text("Input active", "ok")
        end
        ui.progress((drive_axis + 1.0) * 0.5, string.format("Drive axis: %+.2f", drive_axis))
        ui.progress((steer_axis + 1.0) * 0.5, string.format("Steer axis: %+.2f", steer_axis))
        ui.text(string.format("Brake: %s (taps: %d)", brake_down and "DOWN" or "up", brake_taps))
        ui.text(string.format("Jump: %s | Camera taps: %d", jump_down and "DOWN" or "up", camera_taps))
    end, { x = 24, y = 260, width = 320, open = true })
end
