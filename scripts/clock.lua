--@name        Clock
--@version     1.0
--@icon        clock
--@about       The time, on screen. A starting point for your own scripts: a setting, a key, a panel, and the two callbacks.
--@permission  draw.hud

-- Every script starts with a header like the one above: lines that begin
-- with --@. It's read before the script runs; each --@permission is shown to
-- you in plain words, and the script runs only once you allow them.
-- docs/scripting.md has everything a script can use.

-- 1. Settings. These build this script's page in the menu (Scripts / Clock),
--    and are saved with the script. Each returns its value; ui.get reads it
--    again later, so a change in the menu applies at once.
ui.card("Clock")
ui.choice("style", "Style", { "24-hour", "12-hour" }, "24-hour")
ui.toggle("seconds", "Show seconds", false)
ui.toggle("date", "Show the date", true)
-- No default key: give it one in the menu. A default could take a key the
-- game already uses (F7 opens its console).
ui.key("toggle", "Show / hide", nil, "Give it a key, then press it in game to show or hide the clock.")

-- 2. A panel on the game screen. Drag it, or its corner to resize it, while
--    the menu is open; it remembers where you put it.
hud.panel("clock", "Clock", { icon = "clock", w = 150, h = 44, min_w = 90, min_h = 24 })

-- 3. on_key(key) runs when a key bound in one of this script's ui.key
--    settings goes down. key is the setting's key ("toggle" here).
function on_key(key)
    if key == "toggle" then
        hud.visible("clock", not hud.visible("clock"))
    end
end

-- 4. on_draw() runs 30 times a second. Everything drawn goes between
--    hud.begin and the end of the function, in the panel's own coordinates:
--    (0, 0) is its top left, w and h its size.
function on_draw()
    local w, h = hud.begin("clock")
    if not w then return end            -- hidden

    local format = ui.get("style") == "12-hour" and "%I:%M" or "%H:%M"
    if ui.get("seconds") then format ..= ":%S" end
    if ui.get("style") == "12-hour" then format ..= " %p" end

    -- hud.font_height gives each font's line height, to centre the block
    -- in whatever size the panel was resized to.
    local big, small = hud.font_height("display"), hud.font_height("small")
    local show_date = ui.get("date") and h >= big + 2 + small
    local block = show_date and big + 2 + small or big
    local y = math.floor((h - block) / 2)
    hud.text(w / 2, y, time.date(nil, format), { font = "display", align = "center", max_w = w })
    if show_date then
        hud.text(w / 2, y + big + 2, time.date(nil, "%A, %B %d"), { font = "small", align = "center", color = "muted", max_w = w })
    end
end

-- (on_tick() would run 10 times a second, for work that isn't drawing:
-- this script has none.)
