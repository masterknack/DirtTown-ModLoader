-- DirtTown ModLoader v0.8.4+ Lua 5.4 starter script
-- Copy to mods/<ModName>/scripts/init.lua and customize.

if not dt.has("toml_patch") then
    dt.warn("toml_patch capability unavailable; skipping script")
    return
end

dt.on_resource("machines/truck.toml", function(ctx)
    local text = ctx.text

    -- Example: multiply an existing numeric field (preserves comments)
    text = dt.toml.mul(text, "drive.engine_torque", 1.25)

    -- Example: set a flat array value such as body RGB color
    -- text = dt.toml.set(text, "body.color", { 0.14, 0.48, 0.90 })

    dt.log("Patched " .. ctx.path)
    return text
end)
