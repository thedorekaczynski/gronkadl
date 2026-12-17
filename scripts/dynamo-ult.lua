--@name        Singularity
--@version     1.0
--@icon        target
--@about       Dynamo's ultimate pulls everyone inside its radius to him: this draws that ring on the ground around each
--@about       Dynamo, at the radius it has now. Yours is the one your game uses (spirit power, items and its upgrade
--@about       in); another Dynamo's is what your game works out from his upgrades and stats, marked so.
--@permission  game.abilities
--@permission  draw.hud

-- An example of game.abilities(): every hero, where they are, and their
-- four abilities. Each ability carries `values`, every number its VData
-- lists, each as
--
--   value     the number now
--   base      the VData's own, before spirit power, items and upgrades
--   source    "live": your own hero's, from the game's evaluator
--             "client": another hero's, from the same evaluator on what your
--                       game knows of them (their items may not reach it)
--             "formula": another hero's ability your game has no entity of:
--                       the game's own formula on their upgrades and stats
--             "base": the VData's number, before any of that
--   current   true for "live", "client" and "formula"
--
-- Distances are in units: 39.37 to a metre.

ui.card("Singularity")
ui.toggle("mine", "Around you, as Dynamo", true)
ui.toggle("enemies", "Around enemy Dynamos", true)
ui.toggle("allies", "Around allied Dynamos", true)
ui.toggle("ready_only", "Only while it's ready", true, "Off: drawn faint while it cools down, and when its cooldown isn't known.")
ui.toggle("label", "The radius on the ring", true)
ui.color("enemy_color", "Enemy", "#ff5a5a")
ui.color("ally_color", "You and allies", "#5aa8ff")

local ULTIMATE = "citadel_ability_self_vacuum"
local RADIUS = "VacuumRadius"
local METRE = 39.37

local rings = {}

-- 10 times a second: which Dynamos to ring, and how wide.
function on_tick()
    rings = {}
    local heroes = game.abilities()
    if not heroes then return end
    for _, h in ipairs(heroes) do
        local wanted = (h.me and ui.get("mine"))
            or (not h.me and h.enemy and ui.get("enemies"))
            or (not h.me and not h.enemy and ui.get("allies"))
        if wanted and h.alive and not h.dormant then
            for _, a in ipairs(h.abilities) do
                local v = a.id == ULTIMATE and a.values and a.values[RADIUS]
                if v and (a.ready or not ui.get("ready_only")) then
                    rings[#rings + 1] = { x = h.x, y = h.y, z = h.z, radius = v.value, source = v.source,
                                          faint = not a.ready, enemy = h.enemy }
                end
            end
        end
    end
end

function on_draw()
    for _, g in ipairs(rings) do
        local col = ui.get(g.enemy and "enemy_color" or "ally_color")
        if g.faint then col = color.alpha(col, 0.45) end
        local text
        if ui.get("label") then
            text = string.format("%.1f m", g.radius / METRE)
            if g.source == "client" or g.source == "formula" then text ..= " (your game's figure)"
            elseif g.source == "base" then text ..= " (base)" end
        end
        hud.ring(g.x, g.y, g.z, g.radius, { color = col, width = 2, fill = 0.08, text = text })
    end
end
