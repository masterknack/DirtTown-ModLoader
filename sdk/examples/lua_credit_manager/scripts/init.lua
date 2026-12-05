if not (dt.has("economy_api") and dt.has("in_game_ui")) then return end

local amount = 100
local pending
local status

local function clear()
    pending = nil
    status = nil
end
dt.events.on("map_unloading", clear)
dt.events.on("menu_enter", clear)
dt.events.on("loading_enter", clear)

dt.events.on_tick(function()
    if not pending then return end
    local request = pending
    pending = nil
    local balance, reason = request.apply(request.amount)
    if balance ~= nil then
        status = string.format("Balance updated to %.2f credits", balance)
    elseif reason == "insufficient_funds" then
        status = "Not enough credits"
    else
        status = "Could not update balance: " .. tostring(reason)
    end
end)

dt.ui.panel("credits", "Credit Manager", function(ui)
    local balance = dt.economy.balance()
    if balance == nil then
        ui.text("Load a local game to manage credits.")
        return
    end
    ui.text(string.format("Balance %.2f credits", balance))
    local player = dt.has("player_api") and dt.player.current()
    if player then
        ui.text(player.mode == "seated" and ("Driving " .. player.name) or "On foot")
    end
    amount = ui.slider("Amount", amount, 0, 1000000, 100)
    if not pending then
        if ui.button("Add credits") then pending = {apply = dt.economy.add, amount = amount} end
        if ui.button("Spend credits") then pending = {apply = dt.economy.spend, amount = amount} end
        if ui.button("Set balance") then pending = {apply = dt.economy.set_balance, amount = amount} end
    end
    if status then ui.text(status) end
end, {open = false, auto_cursor = true, hotkey = "Ctrl+Shift+K", toolbar = "Credits"})
