-- DirtTown ModLoader SDK 0.8.13-dev2 Lua 5.4 starter script
-- Copy to mods/<ModName>/scripts/init.lua and customize.

-- 1. Optional per-mod settings (exposes a native gear CONFIG button in MODS & ESC menu)
local torque_mult = 1.25
if dt.has("mod_config") then
    dt.config.register({
        {
            key = "torque_mult",
            label = "Truck Torque Multiplier",
            type = "float",
            default = 1.25,
            min = 0.5,
            max = 3.0,
            step = 0.05,
            description = "Applied to machines/truck.toml on restart.",
        },
    })
    torque_mult = dt.config.get("torque_mult", 1.25)
end

-- 2. Conflict-free zero-copy TOML patching (Dynamic Overlay)
if dt.has("toml_doc") then
    dt.on_toml("machines/truck.toml", function(doc, path)
        doc:mul("drive.engine_torque", torque_mult)
        -- doc:set("body.color", { 0.14, 0.48, 0.90 })
        dt.log("Patched " .. path .. " (torque x" .. string.format("%.2f", torque_mult) .. ")")
    end)
elseif dt.has("toml_patch") then
    dt.on_resource("machines/truck.toml", function(ctx)
        return dt.toml.mul(ctx.text, "drive.engine_torque", torque_mult)
    end)
else
    dt.warn("No TOML patching capability available; skipping resource patch.")
end

-- 3. Optional in-game UI panel (uncomment to enable)
--[[
if dt.has("in_game_ui") then
    dt.ui.panel("my_mod_panel", "My Mod", function(ui)
        ui.text("Torque multiplier: " .. string.format("%.2fx", torque_mult))
        if ui.button("Say Hello") and dt.notify then
            dt.notify("Hello from My Mod!", "ok", 2.0)
        end
    end, { open = false, hotkey = "F9", auto_cursor = true, show_in = "gameplay" })
end
]]
