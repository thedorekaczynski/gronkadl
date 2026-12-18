--@name        More Birds
--@version     1.0
--@icon        feather
--@about       Gives you a new bird count on Steam after each match.
--@permission  game.players
--@permission  steam.name

-- Build the groups separately. A 16-digit number can lose its last digit in Lua.
local function birds()
    local name = tostring(math.random(1, 9))
    for _ = 1, 5 do
        name = name .. string.format(",%03d", math.random(0, 999))
    end
    return name .. " more birds"
end

local function rename()
    local name = birds()
    local sent, why = steam.set_name(name)
    if not sent then
        ui.set("result", why)
        print(why)
        return
    end
    ui.set("result", "Checking Steam...")
    timer.after(4, function()
        local current = steam.name()
        ui.set("result", current == name and name or "Steam did not confirm the change")
        print(ui.get("result"))
    end)
end

ui.card("Steam display name")
ui.stat("result", "Last change", "None yet")
ui.button("Rename now", rename)

local playing = false
timer.every(0.5, function()
    local phase = game.phase()
    if phase == "playing" then
        local me = game.me()
        playing = me ~= nil and me.playing
    elseif phase == "postgame" or phase == "highlight" then
        if playing then
            playing = false
            rename()
        end
    elseif phase ~= nil then
        playing = false
    end
end)
