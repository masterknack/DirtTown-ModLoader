-- DirtTown ModLoader v0.8.5+ In-Game UI & Frame Events example.
-- Press Ctrl+F11 in-game to toggle all Lua UI panels on or off.

if not dt.has("in_game_ui") or not dt.has("frame_events") then
    dt.warn("in_game_ui or frame_events capability unavailable on this build")
    return
end

local fps_smooth = 60.0
local elapsed = 0.0
local frame_count = 0
local in_menu_now = true
local show_details = true
local target_fps = 60

dt.events.on_frame(function(frame)
    frame_count = frame.frame
    in_menu_now = frame.in_menu
    if frame.dt > 0.0001 and frame.dt < 1.0 then
        elapsed = elapsed + frame.dt
        local instant = 1.0 / frame.dt
        fps_smooth = fps_smooth * 0.92 + instant * 0.08
    end
end)

dt.ui.panel("perf_panel", "LUA TELEMETRY", function(ui)
    local ratio = math.min(1.0, fps_smooth / math.max(1, target_fps))
    local color = ratio >= 0.85 and "ok" or (ratio >= 0.55 and "warn" or "error")

    ui.text(string.format("FPS: %.0f  (target %d)", fps_smooth, target_fps), color)
    ui.progress(ratio)

    ui.separator()
    local changed
    show_details, changed = ui.checkbox("Show session details", show_details)
    if show_details then
        ui.text(string.format("Session: %.1fs | Frame #%d", elapsed, frame_count), "muted")
        ui.text("Screen: " .. (in_menu_now and "Main Menu" or "Gameplay"), "muted")
    end

    ui.spacer(4)
    target_fps = ui.slider("Target FPS", target_fps, 30, 144, 10)

    ui.spacer(4)
    if ui.button("Reset Timer") then
        elapsed = 0.0
        dt.log("Reset session timer from in-game UI")
    end
end, { x = 24, y = 24, width = 280, open = true, hud = false })

dt.log("Example Lua UI panel registered (press Ctrl+F11 to toggle)")
