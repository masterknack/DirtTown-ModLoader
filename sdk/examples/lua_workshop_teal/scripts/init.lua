if not dt.has("paint_shop_api") then
    dt.warn("Workshop Teal needs a supported native paint shop. Check your ModLoader and game builds.")
    return
end

local ok, reason = dt.paint.add("workshop_teal", 0.12, 0.64, 0.61)
if ok then
    dt.log("Workshop Teal registered for the forward station paint shop")
else
    dt.warn("Workshop Teal could not be registered: " .. tostring(reason))
end
