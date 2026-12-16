--@name        World radar
--@version     1.0
--@icon        radar
--@about       A radar of what's around you: heroes, breakable crates and Sinner's Sacrifices. Marks the nearest crate and
--@about       Sinner's Sacrifice in the world, and lists the nearest of each with how far and which way.
--@permission  game.world
--@permission  draw.hud

-- An example of game.world(): where you are and look, the other heroes, the
-- crates and the Sinner's Sacrifices, each with its position and state.
--
--   alive     false: a crate that's been broken, a Sinner's Sacrifice that's
--             been spent. They stay in the list until the game removes them.
--   dormant   true: out of the server's view of you right now. The position
--             is where it was last seen; the rest is as it was then.
--
--   height    the top of its collision box above its origin, in units (nil
--             when the game's bounds couldn't be read): marks go just above.
--
-- game.world() builds a fresh table of everything each call, so it's read 10
-- times a second in on_tick. on_draw reads only game.view() (where you are and
-- look, cheap) each frame, so the radar turns smoothly as you do.

-- ---- the page -------------------------------------------------------------------------------------

ui.card("Radar")
ui.slider("range", "Range", 40, { min = 15, max = 150, step = 5, format = "%.0f m",
          help = "The distance from the centre to the edge. Only what's within it is shown." })
ui.toggle("enemies", "Enemy heroes", true)
ui.toggle("allies", "Allied heroes", true)
ui.toggle("crates", "Crates", true)
ui.toggle("floor", "Crates on your floor only", true, "Within 6 m above or below you. Off: every crate in range.")
ui.slider("crate_max", "Most crates shown", 15, { min = 5, max = 60, step = 1, format = "%.0f",
          help = "The nearest ones in range." })
ui.toggle("sinners", "Sinner's Sacrifices", true)
ui.toggle("broken", "Broken crates and spent Sacrifices", false, "Drawn hollow. Off: left out.")
ui.toggle("edge", "Pin enemy heroes out of range to the edge", false, "Faint, at the edge in their direction.")
ui.key("toggle", "Show / hide the radar")

ui.card("In the world")
ui.toggle("mark_crate", "Mark the nearest crate", true)
ui.toggle("mark_sinner", "Mark the nearest Sinner's Sacrifice", true)
ui.toggle("mark_all", "Mark every crate nearby", false)
ui.slider("mark_range", "Nearby is within", 40, { min = 10, max = 150, step = 5, format = "%.0f m" })

ui.card("Colours")
ui.color("enemy_color", "Enemies", "#ff5a5a")
ui.color("ally_color", "Allies", "#5aa8ff")
ui.color("crate_color", "Crates", "#e8b04a")
ui.color("sinner_color", "Sinner's Sacrifices", "#b07cff")

hud.panel("radar", "Radar", { icon = "map", w = 200, h = 200, min_w = 110, min_h = 110, max_w = 640, max_h = 640 })
hud.list("nearest", "Nearest", { icon = "eye", empty = "Nothing in reach" })

-- ---- reading the world --------------------------------------------------------------------------

local UNITS_PER_METRE = 1 / 0.0254
-- Marks go a little above the top of the thing (`height`); these stand in
-- when its bounds couldn't be read.
local CRATE_HEIGHT = 40
local SINNER_HEIGHT = 90
local ABOVE = 12
-- "Your floor": within this many metres above or below you. The map is built
-- in storeys (streets, rooftops, the sewers): a crate 6 m up is another one.
local FLOOR = 6

local CRATE_NAMES = { crate = "Crate", hideout = "Hideout crate", parade = "Parade box", troll = "Troll" }

local world = nil                   -- the latest game.world(), or nil outside a match

function on_tick()
    world = game.world()
end

function on_key(key)
    if key == "toggle" then hud.visible("radar", not hud.visible("radar")) end
end

-- Where a point is from you: distance (3D, units), forward and right (2D,
-- units), and the height difference.
local function relative(me, x, y, z)
    local dx, dy, dz = x - me.x, y - me.y, z - me.z
    local yaw = math.rad(me.yaw)
    local c, s = math.cos(yaw), math.sin(yaw)
    -- Source: x forward at yaw 0, y to the left, z up.
    local forward = dx * c + dy * s
    local right = dx * s - dy * c
    return math.sqrt(dx * dx + dy * dy + dz * dz), forward, right, dz
end

local function bearing(forward, right)
    local a = math.deg(math.atan2(right, forward))    -- 0 ahead, 90 right
    if a > -22.5 and a <= 22.5 then return "ahead" end
    if a > 22.5 and a <= 67.5 then return "ahead right" end
    if a > 67.5 and a <= 112.5 then return "right" end
    if a > 112.5 and a <= 157.5 then return "behind right" end
    if a > -67.5 and a <= -22.5 then return "ahead left" end
    if a > -112.5 and a <= -67.5 then return "left" end
    if a > -157.5 and a <= -112.5 then return "behind left" end
    return "behind"
end

local function height(dz)
    local m = dz / UNITS_PER_METRE
    if math.abs(m) < 2 then return nil end
    return string.format("%.0f m %s", math.abs(m), m > 0 and "up" or "down")
end

-- The nearest of a list, alive ones only (dormant ones count: they're marked).
local function nearest(me, list)
    local best, best_d = nil, math.huge
    for _, e in ipairs(list) do
        if e.alive then
            local d = relative(me, e.x, e.y, e.z)
            if d < best_d then best, best_d = e, d end
        end
    end
    return best, best_d
end

local function describe(me, e, extra)
    local _, forward, right, dz = relative(me, e.x, e.y, e.z)
    local parts = { bearing(forward, right) }
    local h = height(dz)
    if h then table.insert(parts, h) end
    if extra then table.insert(parts, extra) end
    if e.dormant then table.insert(parts, "last seen") end
    return table.concat(parts, " · ")
end

-- ---- drawing ----------------------------------------------------------------------------------------

-- One thing on the radar. kind: "hero", "crate" or "sinner". Only what's in
-- range is drawn; an enemy hero beyond it is pinned to the edge when `pin`.
-- Blips fade a little towards the edge, so the near ones read first.
local function blip(me, cx, cy, radius, scale, e, kind, color, pin)
    local _, forward, right = relative(me, e.x, e.y, e.z)
    local px, py = right * scale, -forward * scale
    local out = math.sqrt(px * px + py * py)
    local edge = out > radius
    if edge then
        if not pin then return end
        px, py = px / out * radius, py / out * radius
    end
    local x, y = cx + px, cy + py
    local fade = edge and 0.5 or 1 - 0.35 * (out / radius)
    local alpha = (e.dormant and 0.4 or 1) * fade
    if not e.alive then
        hud.circle(x, y, 3.5, { color = color, alpha = 0.5, stroke = 1.2 })
    elseif kind == "hero" then
        hud.circle(x, y, 4.5, { color = color, alpha = alpha })
        hud.circle(x, y, 4.5, { color = "#000000", alpha = 0.5 * alpha, stroke = 1 })
    elseif kind == "crate" then
        hud.rect(x - 3, y - 3, 6, 6, { color = color, alpha = alpha, radius = 1 })
    else
        hud.circle(x, y, 5, { color = color, alpha = alpha, stroke = 2 })
        hud.circle(x, y, 1.8, { color = color, alpha = alpha })
    end
end

local function draw_radar(me, w, h)
    local cx, cy = w / 2, h / 2
    local radius = math.min(w, h) / 2 - 4
    local range = ui.get("range") * UNITS_PER_METRE
    local scale = radius / range

    -- The face: two rings, the cross, your view's 90° wedge.
    hud.circle(cx, cy, radius, { color = "#000000", alpha = 0.25 })
    hud.circle(cx, cy, radius, { color = "faint", stroke = 1 })
    hud.circle(cx, cy, radius / 2, { color = "faint", alpha = 0.5, stroke = 1 })
    hud.line(cx - radius, cy, cx + radius, cy, { color = "faint", alpha = 0.35 })
    hud.line(cx, cy - radius, cx, cy + radius, { color = "faint", alpha = 0.35 })
    local d = radius * 0.7071
    hud.line(cx, cy, cx - d, cy - d, { color = "accent", alpha = 0.35 })
    hud.line(cx, cy, cx + d, cy - d, { color = "accent", alpha = 0.35 })
    -- The range, tucked in the bottom-right corner, outside the ring.
    hud.text(w, h - hud.font_height("caption"), fmt.distance(range), { font = "caption", color = "faint", align = "right" })

    local broken = ui.get("broken")
    local counts = { crates = 0, hidden = 0, sinners = 0, enemies = 0, unseen = 0 }
    if ui.get("crates") then
        -- In range (and on your floor), nearest first, up to the most shown.
        local floor = ui.get("floor") and FLOOR * UNITS_PER_METRE or math.huge
        local list = {}
        for _, c in ipairs(world.crates) do
            if c.alive or broken then
                local d, _, _, dz = relative(me, c.x, c.y, c.z)
                if d <= range and math.abs(dz) <= floor then table.insert(list, { c = c, d = d }) end
            end
        end
        table.sort(list, function(a, b) return a.d < b.d end)
        local most = ui.get("crate_max")
        for i, e in ipairs(list) do
            if i > most then
                counts.hidden += 1
            else
                blip(me, cx, cy, radius, scale, e.c, "crate", ui.get("crate_color"))
                if e.c.alive then counts.crates += 1 end
            end
        end
    end
    if ui.get("sinners") then
        for _, s in ipairs(world.sinners) do
            if s.alive or broken then blip(me, cx, cy, radius, scale, s, "sinner", ui.get("sinner_color")) end
            if s.alive and relative(me, s.x, s.y, s.z) <= range then counts.sinners += 1 end
        end
    end
    for _, hero in ipairs(world.heroes) do
        local show = hero.enemy and ui.get("enemies") or (not hero.enemy and ui.get("allies"))
        if show and hero.alive then
            blip(me, cx, cy, radius, scale, hero, "hero", hero.enemy and ui.get("enemy_color") or ui.get("ally_color"),
                 hero.enemy and ui.get("edge"))
            if hero.enemy then
                counts.enemies += 1
                if hero.dormant then counts.unseen += 1 end
            end
        end
    end

    -- You, in the middle, facing up.
    hud.line(cx, cy, cx, cy - 9, { color = "text", width = 2 })
    hud.circle(cx, cy, 3.5, { color = "text" })

    hud.tip(cx - radius, cy - radius, radius * 2, radius * 2, {
        title = "Radar · " .. fmt.distance(range),
        rows = {
            { "Enemies", counts.unseen > 0 and string.format("%d (%d last seen)", counts.enemies, counts.unseen) or tostring(counts.enemies) },
            { "Crates shown", counts.hidden > 0 and string.format("%d (%d more in range)", counts.crates, counts.hidden)
                or tostring(counts.crates) },
            { "Sacrifices in range", tostring(counts.sinners) },
        },
    })
end

local function mark(e, fallback_height, color, text, shape)
    -- Drawn above the thing, but the distance is to the thing, as in the list.
    hud.marker(e.x, e.y, e.z, {
        lift = (e.height or fallback_height) + ABOVE,
        text = text .. (e.dormant and " (last seen)" or ""),
        color = color,
        alpha = e.dormant and 0.5 or 1,
        shape = shape,
        size = 5,
        distance = true,
    })
end

function on_draw()
    -- Where you are and look, read fresh every frame: the radar turns with
    -- you at 30 frames a second while the lists come from on_tick at 10.
    local me = game.view()
    if not world or not me then return end

    -- The radar panel.
    local w, h = hud.begin("radar")
    if w then draw_radar(me, w, h) end

    -- Marks in the world, and the list.
    local rows = {}
    local crate, crate_d = nearest(me, world.crates)
    local sinner, sinner_d = nearest(me, world.sinners)

    if ui.get("mark_all") then
        local within = ui.get("mark_range") * UNITS_PER_METRE
        local marked = 0
        for _, c in ipairs(world.crates) do
            if c.alive and c ~= crate and marked < 60 and relative(me, c.x, c.y, c.z) <= within then
                hud.marker(c.x, c.y, c.z, {
                    lift = (c.height or CRATE_HEIGHT) + ABOVE,
                    color = ui.get("crate_color"), alpha = c.dormant and 0.35 or 0.7, shape = "diamond", size = 3.5,
                })
                marked += 1
            end
        end
    end
    if crate then
        if ui.get("mark_crate") then mark(crate, CRATE_HEIGHT, ui.get("crate_color"), CRATE_NAMES[crate.kind] or "Crate", "diamond") end
        table.insert(rows, {
            label = CRATE_NAMES[crate.kind] or "Crate",
            value = fmt.distance(crate_d),
            detail = describe(me, crate),
            on = not crate.dormant,
        })
    end
    if sinner then
        local text = sinner.hideout and "Sinner's Sacrifice (hideout)" or "Sinner's Sacrifice"
        if ui.get("mark_sinner") then mark(sinner, SINNER_HEIGHT, ui.get("sinner_color"), text, "ring") end
        local souls = sinner.souls_per_hit and sinner.souls_per_hit > 0 and (fmt.number(sinner.souls_per_hit) .. " souls a hit") or nil
        table.insert(rows, {
            label = "Sinner's Sacrifice",
            value = fmt.distance(sinner_d),
            detail = describe(me, sinner, souls),
            on = not sinner.dormant,
        })
    end

    -- The nearest enemy hero too: alive, seen or last seen.
    local enemy, enemy_d = nil, math.huge
    for _, hero in ipairs(world.heroes) do
        if hero.enemy and hero.alive then
            local dist = relative(me, hero.x, hero.y, hero.z)
            if dist < enemy_d then enemy, enemy_d = hero, dist end
        end
    end
    if enemy then
        local hp = enemy.max_health > 0 and string.format("%d%% health", math.floor(enemy.health / enemy.max_health * 100 + 0.5)) or nil
        table.insert(rows, {
            label = enemy.name,
            value = fmt.distance(enemy_d),
            detail = describe(me, enemy, hp),
            on = not enemy.dormant,
        })
    end
    hud.rows("nearest", rows)
end
