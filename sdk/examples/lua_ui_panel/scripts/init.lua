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
local has_storage = dt.has("storage")
local show_details = has_storage and dt.storage.get("show_details", true) or true
local target_fps = has_storage and dt.storage.get("target_fps", 60) or 60

-- Refresh displayed telemetry text at 5 Hz (every 0.20s) so digits stay readable at 300+ FPS,
-- while buttons, checkboxes, and sliders remain immediately responsive every frame.
local display_accum = 0.20
local display_fps = 60.0
local display_elapsed = 0.0
local display_frames = 0
local display_in_menu = true

dt.events.on_frame(function(frame)
    frame_count = frame.frame
    in_menu_now = frame.in_menu
    if frame.dt > 0.00005 and frame.dt < 1.0 then
        elapsed = elapsed + frame.dt
        display_accum = display_accum + frame.dt
        local instant = 1.0 / frame.dt
        fps_smooth = fps_smooth * 0.92 + instant * 0.08
    end
    if display_accum >= 0.20 or display_in_menu ~= in_menu_now then
        display_accum = 0.0
        display_fps = fps_smooth
        display_elapsed = elapsed
        display_frames = frame_count
        display_in_menu = in_menu_now
    end
end)

dt.ui.panel("perf_panel", "LUA TELEMETRY", function(ui)
    local ratio = math.min(1.0, display_fps / math.max(1, target_fps))
    local color = ratio >= 0.85 and "ok" or (ratio >= 0.55 and "warn" or "error")

    ui.text(string.format("FPS: %.0f  (target %d)", display_fps, target_fps), color)
    ui.progress(ratio)

    ui.separator()
    local changed
    show_details, changed = ui.checkbox("Show session details", show_details)
    if changed and has_storage then
        dt.storage.set("show_details", show_details)
    end
    if show_details then
        ui.text(string.format("Session: %.1fs | Frame #%d", display_elapsed, display_frames), "muted")
        ui.text("Screen: " .. (display_in_menu and "Main Menu" or "Gameplay"), "muted")
    end

    ui.spacer(4)
    local fps_changed
    target_fps, fps_changed = ui.slider("Target FPS", target_fps, 30, 144, 10)
    if fps_changed and has_storage then
        dt.storage.set("target_fps", target_fps)
    end

    ui.spacer(4)
    if ui.button("Reset Timer") then
        elapsed = 0.0
        display_elapsed = 0.0
        dt.log("Reset session timer from in-game UI")
        if dt.notify then
            dt.notify("Session timer reset", "ok", 2.0)
        end
    end
end, { anchor = "top_left", offset_x = 24, offset_y = 24, width = 280, open = true, hud = false, show_in = "gameplay", hotkey = "F10", auto_cursor = true, toolbar = "FPS" })

dt.log("Example Lua UI panel registered (gameplay only; F10 or toolbar: toggle + auto-cursor, Ctrl+F11: toggle all UI)")
