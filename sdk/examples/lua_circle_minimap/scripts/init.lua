-- Circle Minimap 1.0.0 — Frameless Circular Site Map HUD Overlay for DirtTown ModLoader
if not dt.has("in_game_ui") or not dt.has("map_api") then
    dt.warn("Circle Minimap requires in_game_ui and map_api; inactive on this build.")
    return
end

local cfg = {
    enabled = true,
    hide_native = true,
    source = "Auto (Site Map -> Minimap)",
    rotate_mode = "Heading (Camera)",
    corner = "Bottom Left",
    offset_x = 0,
    offset_y = 0,
    radius = 96,
    zoom_meters = 180,
    opacity = 0.94,
    edge_bg = "Dark Translucent",
    show_compass = true,
    show_clock = true,
    show_north = true,
    show_vehicles = true,
    show_markers = true,
}

local SOURCE_MAP = {
    ["Auto (Site Map -> Minimap)"] = "auto",
    ["Site Map Only"] = "site_map",
    ["Minimap Only"] = "minimap",
    ["Radar Fallback"] = "radar",
}

local ANCHOR_MAP = {
    ["Bottom Left"] = { anchor = "bottom_left", bx = 16, by = -16 },
    ["Bottom Center"] = { anchor = "bottom_center", bx = 0, by = -16 },
    ["Bottom Right"] = { anchor = "bottom_right", bx = -16, by = -16 },
    ["Top Left"] = { anchor = "top_left", bx = 16, by = 16 },
    ["Top Center"] = { anchor = "top_center", bx = 0, by = 16 },
    ["Top Right"] = { anchor = "top_right", bx = -16, by = 16 },
}

local EDGE_BG_MAP = {
    ["Dark Translucent"] = { 0.08, 0.10, 0.13, 0.72 },
    ["Dark Solid"] = { 0.09, 0.11, 0.14, 1.00 },
    ["Game Paper (Native)"] = { 0.925, 0.824, 0.580, 1.00 },
    ["Transparent"] = { 0.0, 0.0, 0.0, 0.0 },
}

local native_hidden = false

local function sync_native_minimap()
    if not dt.has("native_hud_api") then
        return
    end
    local should_hide = (cfg.enabled == true) and (cfg.hide_native == true)
    if should_hide and not native_hidden then
        if dt.hud.set_visible("minimap", false) then
            native_hidden = true
        end
    elseif (not should_hide) and native_hidden then
        dt.hud.set_visible("minimap", true)
        native_hidden = false
    end
end

local function dir_yaw_rad(dir)
    if type(dir) ~= "table" then
        return nil
    end
    local dx = tonumber(dir.x) or 0
    local dz = tonumber(dir.z) or 0
    if (dx * dx + dz * dz) <= 1e-6 then
        return nil
    end
    return math.atan(dx, -dz)
end

local function format_game_clock()
    if cfg.show_clock == false or not (dt.world and dt.world.env) then
        return nil
    end
    local env = dt.world.env()
    if type(env) ~= "table" or type(env.sun_hour) ~= "number" then
        return nil
    end
    local total_mins = math.floor(((env.sun_hour % 24) * 60) + 0.5) % (24 * 60)
    local h = math.floor(total_mins / 60)
    local m = total_mins % 60
    return string.format("%02d:%02d", h, m)
end

local function draw_minimap(ui)
    if not cfg.enabled then
        return
    end

    local veh = dt.has("vehicle_api") and dt.vehicle.active() or nil
    local ply = dt.has("player_api") and dt.player.current() or nil
    local cam = dt.has("camera_api") and dt.camera.get() or nil
    local actor = veh or ply

    local player_yaw = actor and dir_yaw_rad(actor.dir) or 0.0
    local cam_yaw = (cam and dir_yaw_rad(cam.dir)) or player_yaw
    local rotate = true
    local heading = cam_yaw
    if cfg.rotate_mode == "North Up" then
        rotate = false
        heading = 0.0
    elseif cfg.rotate_mode == "Heading (Vehicle / Player)" then
        rotate = true
        heading = player_yaw
    end

    local opts = {
        radius = tonumber(cfg.radius) or 96,
        zoom_meters = tonumber(cfg.zoom_meters) or 180,
        player_yaw = player_yaw,
        heading = heading,
        rotate = rotate,
        opacity = tonumber(cfg.opacity) or 0.94,
        source = SOURCE_MAP[cfg.source] or "auto",
        bg_color = EDGE_BG_MAP[cfg.edge_bg] or EDGE_BG_MAP["Dark Translucent"],
        show_compass = cfg.show_compass ~= false,
        show_north = cfg.show_north ~= false,
        show_player = true,
        show_vehicles = cfg.show_vehicles ~= false,
        show_markers = cfg.show_markers ~= false,
        top_label = format_game_clock(),
    }
    if actor and type(actor.pos) == "table" then
        opts.center_x = tonumber(actor.pos.x)
        opts.center_z = tonumber(actor.pos.z)
    end

    ui.map_circle("circle_map", opts)
end

local function register_overlay_panel()
    local r = math.max(64, math.min(160, math.floor(tonumber(cfg.radius) or 96)))
    local bezel = (cfg.show_compass ~= false) and 15 or 4
    local panel_w = (r + bezel) * 2 + 12
    local ox = math.floor(tonumber(cfg.offset_x) or 0)
    local oy = math.floor(tonumber(cfg.offset_y) or 0)

    local panel_opts = {
        hud = true,
        frameless = true,
        width = panel_w,
        open = cfg.enabled == true,
        show_in = "gameplay",
    }
    if cfg.corner == "Custom (Manual X/Y)" then
        panel_opts.x = math.max(0, ox)
        panel_opts.y = math.max(0, oy)
    else
        local spec = ANCHOR_MAP[cfg.corner] or ANCHOR_MAP["Bottom Left"]
        panel_opts.anchor = spec.anchor
        panel_opts.offset_x = spec.bx + ox
        panel_opts.offset_y = spec.by + oy
    end

    dt.ui.panel("circle_minimap", "Circle Minimap", draw_minimap, panel_opts)
end

if dt.has("mod_config") then
    local loaded = dt.config.register({
        { key = "enabled", label = "Enable Circle Minimap", type = "bool", default = true, section = "Display" },
        { key = "hide_native", label = "Hide Native Minimap", type = "bool", default = true, section = "Display" },
        {
            key = "source",
            label = "Map Texture Source",
            type = "choice",
            options = { "Auto (Site Map -> Minimap)", "Site Map Only", "Minimap Only", "Radar Fallback" },
            default = "Auto (Site Map -> Minimap)",
            section = "Display",
        },
        {
            key = "rotate_mode",
            label = "Orientation",
            type = "choice",
            options = { "Heading (Camera)", "Heading (Vehicle / Player)", "North Up" },
            default = "Heading (Camera)",
            section = "Display",
        },
        {
            key = "edge_bg",
            label = "Out-of-Bounds Edge",
            type = "choice",
            options = { "Dark Translucent", "Dark Solid", "Game Paper (Native)", "Transparent" },
            default = "Dark Translucent",
            section = "Display",
        },
        {
            key = "corner",
            label = "Screen Position",
            type = "choice",
            options = {
                "Bottom Left",
                "Bottom Center",
                "Bottom Right",
                "Top Left",
                "Top Center",
                "Top Right",
                "Custom (Manual X/Y)",
            },
            default = "Bottom Left",
            section = "Layout",
        },
        { key = "offset_x", label = "Horizontal Offset / X", type = "int", default = 0, min = -960, max = 1920, step = 8, unit = "px", section = "Layout" },
        { key = "offset_y", label = "Vertical Offset / Y", type = "int", default = 0, min = -540, max = 1080, step = 8, unit = "px", section = "Layout" },
        { key = "radius", label = "Circle Radius", type = "int", default = 96, min = 64, max = 160, step = 4, unit = "px", section = "Layout" },
        { key = "zoom_meters", label = "Zoom Span", type = "int", default = 180, min = 60, max = 420, step = 15, unit = "m", section = "Layout" },
        { key = "opacity", label = "Opacity", type = "float", default = 0.94, min = 0.40, max = 1.00, step = 0.04, section = "Layout" },
        { key = "show_compass", label = "Compass Ring (N/E/S/W)", type = "bool", default = true, section = "Overlays" },
        { key = "show_clock", label = "In-Game Clock (Top)", type = "bool", default = true, section = "Overlays" },
        { key = "show_north", label = "Show North Badge (No Compass)", type = "bool", default = true, section = "Overlays" },
        { key = "show_vehicles", label = "Show Vehicles", type = "bool", default = true, section = "Overlays" },
        { key = "show_markers", label = "Show Waypoints", type = "bool", default = true, section = "Overlays" },
    }, function(key, val)
        cfg[key] = val
        if key == "enabled" or key == "hide_native" then
            sync_native_minimap()
        end
        if key == "enabled" or key == "corner" or key == "offset_x" or key == "offset_y" or key == "radius" or key == "show_compass" then
            register_overlay_panel()
        end
    end)
    for k, v in pairs(loaded) do
        cfg[k] = v
    end
end

if not dt.has("site_minimap") then
    dt.warn("Circle Minimap: 'site_minimap' capability unavailable on this build; using radar fallback.")
end

register_overlay_panel()
sync_native_minimap()
dt.events.on("map_loaded", function()
    sync_native_minimap()
end)
