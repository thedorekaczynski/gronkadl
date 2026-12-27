--@name        Lethal dagger
--@version     1.0
--@icon        skull
--@about       Haze: Sleep Dagger's icon over each enemy one dagger kills now, after their spirit resist and barrier.
--@about       Your dagger's damage is the one your game uses (spirit power, items and upgrades in); an enemy's
--@about       resist and barrier are what your game has of them.
--@permission  game.world
--@permission  game.abilities
--@permission  game.stats
--@permission  draw.hud

-- An example of game.stats: each hero's `stats` in game.world() (spirit
-- resist, barrier and the rest, as your game's stat calculator gives them),
-- and game.spirit_hit(), the spirit damage formula: your spirit damage, then
-- their resist, then their barrier, with `fate` saying whether anything
-- keeps them alive. hud.marker draws the game's own icon with `icon`.

ui.card("Lethal dagger")
ui.toggle("ready_only", "Only while it's ready", true, "Off: also while Sleep Dagger cools down, drawn faint.")
ui.slider("range", "Range", 40, { min = 5, max = 150, step = 1, format = "%.0f m",
                                  help = "Enemies farther than this aren't marked." })
ui.slider("margin", "Kill margin", 10, { min = 0, max = 100, step = 1, format = "%.0f HP",
                                         help = "Marked only when the dagger leaves them this far below zero." })
ui.toggle("damage", "Its damage under the icon", false)
ui.color("color", "Icon", "#ff4d4d")
ui.stat("status", "Now", "Not in a match")

local DAGGER = "ability_sleep_dagger"
local METRE = 39.37

local marks = {}

local function dagger_of(heroes)
    for _, h in ipairs(heroes) do
        if h.me then
            for _, a in ipairs(h.abilities) do
                if a.id == DAGGER then return a end
            end
        end
    end
end

-- 10 times a second: who one dagger kills.
function on_tick()
    marks = {}
    local w, heroes = game.world(), game.abilities()
    if not w or not heroes then return ui.set("status", "Not in a match") end
    local dagger = dagger_of(heroes)
    if not dagger then return ui.set("status", "You aren't Haze") end
    local damage = dagger.values and dagger.values.Damage
    if not damage then return ui.set("status", "Sleep Dagger's damage isn't known yet") end
    if dagger.locked then return ui.set("status", "Sleep Dagger isn't trained") end
    local ready = dagger.ready == true
    if ui.get("ready_only") and not ready then return ui.set("status", "Sleep Dagger is cooling down") end

    local range, margin = ui.get("range") * METRE, ui.get("margin")
    local unknown = 0
    for _, h in ipairs(w.heroes) do
        if h.enemy and h.alive and not h.dormant then
            local dx, dy, dz = h.x - w.me.x, h.y - w.me.y, h.z - w.me.z
            if dx * dx + dy * dy + dz * dz <= range * range then
                local hit = game.spirit_hit(damage.value, h)
                if not hit then
                    unknown += 1
                elseif hit.to_health >= h.health + margin then
                    -- Enough damage; "cant_die" and "saved" (unkillable,
                    -- Cheat Death ready) mean it still doesn't kill.
                    if hit.fate == "dies" then
                        marks[#marks + 1] = { x = h.x, y = h.y, z = h.z, lift = (h.height or 72) + 30,
                                              to_health = hit.to_health, faint = not ready }
                    elseif hit.fate == "unknown" then
                        unknown += 1
                    end
                end
            end
        end
    end
    local text = #marks == 0 and "Nobody in range dies to it" or (#marks == 1 and "1 enemy dies to it")
        or string.format("%d enemies die to it", #marks)
    if unknown > 0 then text ..= string.format(" (%d unknown)", unknown) end
    ui.set("status", string.format("%s: %.0f damage", text, damage.value))
end

function on_draw()
    for _, m in ipairs(marks) do
        local col = ui.get("color")
        if m.faint then col = color.alpha(col, 0.45) end
        hud.marker(m.x, m.y, m.z, { icon = DAGGER, size = 13, lift = m.lift, color = col,
                                    text = ui.get("damage") and string.format("%.0f", m.to_health) or nil })
    end
end
