-- DirtTown ModLoader In-Game UI, Frame Events & Gear-Icon Mod Config example.
-- Press F10 to toggle this panel, Ctrl+F11 to toggle all Lua UI panels,
-- or click the gear CONFIG button next to this mod in MODS (Main Menu or ESC pause menu).

if not dt.has("in_game_ui") or not dt.has("frame_events") then
    dt.warn("in_game_ui or frame_events capability unavailable on this build")
    return
end

local has_config = dt.has("mod_config")
local has_storage = dt.has("storage")
local show_details = true
local target_fps = 60

if has_config then
    dt.config.register({
        {
            key = "show_details",
            label = "Show session details",
            type = "bool",
            default = true,
            description = "Display session timer, frame counter, and active screen state.",
        },
        {
            key = "target_fps",
            label = "Target FPS",
            type = "int",
            default = 60,
            min = 30,
            max = 144,
            step = 10,
            description = "Reference FPS used for the telemetry progress bar and status color.",
        },
    })
    show_details = dt.config.get("show_details", true)
    target_fps = dt.config.get("target_fps", 60)
    dt.config.on_change(function(key, value)
        if key == "show_details" then
            show_details = value and true or false
        elseif key == "target_fps" then
            target_fps = tonumber(value) or 60
        end
    end)
elseif has_storage then
    show_details = dt.storage.get("show_details", true)
    target_fps = dt.storage.get("target_fps", 60)
end

local function save_setting(key, value)
    if has_config then
        dt.config.set(key, value)
    elseif has_storage then
        dt.storage.set(key, value)
    end
end

local fps_smooth = 60.0
local elapsed = 0.0
local frame_count = 0
local in_menu_now = true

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
    if changed then
        save_setting("show_details", show_details)
    end
    if show_details then
        ui.text(string.format("Session: %.1fs | Frame #%d", display_elapsed, display_frames), "muted")
        ui.text("Screen: " .. (display_in_menu and "Main Menu" or "Gameplay"), "muted")
    end

    ui.spacer(4)
    local fps_changed
    target_fps, fps_changed = ui.slider("Target FPS", target_fps, 30, 144, 10)
    if fps_changed then
        save_setting("target_fps", math.floor(target_fps + 0.5))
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

dt.log("Example Lua UI panel registered (F10 or toolbar: toggle + auto-cursor, MODS gear icon: live settings)")
