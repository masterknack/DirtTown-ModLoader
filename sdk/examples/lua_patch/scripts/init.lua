-- DirtTown ModLoader v0.8.4+ Lua patch example.
-- Modifies specific TOML fields in machines/truck.toml without replacing the entire file,
-- allowing multiple mods to patch the same machine safely.

if not dt.has("toml_patch") then
    dt.warn("toml_patch capability unavailable; skipping script")
    return
end

dt.on_resource("machines/truck.toml", function(ctx)
    local updated = ctx.text

    local base_torque = dt.toml.get(updated, "drive.engine_torque")
    if type(base_torque) == "number" then
        updated = dt.toml.mul(updated, "drive.engine_torque", 1.35)
    end

    local base_speed = dt.toml.get(updated, "drive.max_speed")
    if type(base_speed) == "number" then
        updated = dt.toml.mul(updated, "drive.max_speed", 1.2)
    end

    local color = dt.toml.get(updated, "body.color")
    if type(color) == "table" and #color == 3 then
        -- Repaint truck body to bright blue using flat TOML array support.
        updated = dt.toml.set(updated, "body.color", { 0.14, 0.48, 0.90 })
    end

    dt.log("Patched machines/truck.toml (torque=" .. tostring(base_torque) .. ", speed=" .. tostring(base_speed) .. ")")
    return updated
end)
