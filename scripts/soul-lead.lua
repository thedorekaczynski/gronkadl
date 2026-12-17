--@name        Soul lead
--@version     1.0
--@icon        chart
--@about       Your team's souls minus the enemy's, over the match, as a graph on screen. Hover the number for every player's souls,
--@about       or the graph for the lead at any moment.
--@permission  game.players
--@permission  draw.hud

-- A small example of a graph that goes both ways: the values are a
-- difference, so the graph is drawn symmetric around zero (min = -max), with
-- a line at zero, and its hover readout shows "difference" instead of a
-- percentage between two points.

ui.card("Graph")
ui.slider("every", "Sample every", 5, { min = 1, max = 30, step = 1, format = "%.0f s" })
ui.choice("span", "Show", { "Whole match", "Last 10 minutes", "Last 5 minutes" }, "Whole match")
ui.toggle("per_player", "Per-player readout", true, "Hovering the lead lists every player's souls.")

hud.panel("lead", "Soul lead", { icon = "gem", w = 280, h = 110, min_w = 160, min_h = 60 })

local samples, times = {}, {}       -- the lead, and when (unix time), one per sample
local next_sample = 0
local in_match = false
local ours, theirs = {}, {}         -- this sample's players, per side
local ours_total, theirs_total = 0, 0

local function sample()
    local me = game.me()
    if not me or not game.in_match() then
        in_match = false
        return
    end
    if not in_match then                -- a new match: start over
        in_match = true
        samples, times = {}, {}
    end
    ours, theirs = {}, {}
    ours_total, theirs_total = 0, 0
    for _, p in ipairs(game.players()) do
        if p.playing and not p.relay then
            if p.team == me.team then
                table.insert(ours, p)
                ours_total += p.souls
            else
                table.insert(theirs, p)
                theirs_total += p.souls
            end
        end
    end
    table.insert(samples, ours_total - theirs_total)
    table.insert(times, time.unix())
    if #samples > 3600 then             -- 5 hours at 5 s: plenty
        table.remove(samples, 1)
        table.remove(times, 1)
    end
end

function on_tick()
    local now = time.now()
    if now < next_sample then return end
    next_sample = now + ui.get("every")
    sample()
end

-- The samples inside the chosen span.
local function visible()
    local span = ui.get("span")
    local seconds = span == "Last 10 minutes" and 600 or span == "Last 5 minutes" and 300 or nil
    if not seconds or #times == 0 then return samples, times end
    local from = times[#times] - seconds
    local v, t = {}, {}
    for i = 1, #times do
        if times[i] >= from then
            table.insert(v, samples[i])
            table.insert(t, times[i])
        end
    end
    return v, t
end

local function signed(n)
    return (n > 0 and "+" or "") .. fmt.number(n)
end

local function by_souls(a, b) return a.souls > b.souls end

function on_draw()
    if not in_match or #samples == 0 then return end
    local w, h = hud.begin("lead")
    if not w then return end

    local lead = samples[#samples]
    local tint = lead > 0 and "good" or lead < 0 and "bad" or "muted"

    -- Top line: the lead, and the two totals at the right when they fit
    -- beside it (measured, so a resized panel never overlaps them).
    local big, small = hud.font_height("display"), hud.font_height("small")
    local top_h = math.max(big, small * 2)
    local lead_text = signed(lead)
    hud.text(0, math.floor((top_h - big) / 2), lead_text, { font = "display", color = tint })
    local ours_text, theirs_text = "Yours " .. fmt.compact(ours_total), "Theirs " .. fmt.compact(theirs_total)
    local totals_w = math.max(hud.text_width(ours_text, "small"), hud.text_width(theirs_text, "small"))
    if hud.text_width(lead_text, "display") + 12 + totals_w <= w then
        hud.text(w, math.floor(top_h / 2) - small, ours_text, { font = "small", align = "right", color = "muted" })
        hud.text(w, math.floor(top_h / 2), theirs_text, { font = "small", align = "right", color = "muted" })
    end

    if ui.get("per_player") then
        local rows = { { "Your team", fmt.number(ours_total), color = "good" } }
        table.sort(ours, by_souls)
        table.sort(theirs, by_souls)
        for i = 1, math.min(#ours, 6) do
            local p = ours[i]
            table.insert(rows, { "  " .. p.name .. (p.hero and (" · " .. p.hero) or ""), fmt.number(p.souls) })
        end
        table.insert(rows, { "Enemy team", fmt.number(theirs_total), color = "bad" })
        for i = 1, math.min(#theirs, 6) do
            local p = theirs[i]
            table.insert(rows, { "  " .. p.name .. (p.hero and (" · " .. p.hero) or ""), fmt.number(p.souls) })
        end
        hud.tip(0, 0, w, top_h, { title = "Souls", rows = rows })
    end

    -- The graph, symmetric around zero.
    local gy = top_h + 6
    local gh = h - gy
    if gh < 20 then return end
    local values, at = visible()
    if #values < 2 then
        hud.text(w / 2, gy + math.floor((gh - small) / 2), "Collecting…", { font = "small", align = "center", color = "faint" })
        return
    end
    local most = 100
    for _, v in ipairs(values) do most = math.max(most, math.abs(v)) end
    most *= 1.1
    hud.line(0, gy + gh / 2, w, gy + gh / 2, { color = "faint", alpha = 0.6 })
    hud.graph(0, gy, w, gh, values, {
        times = at,
        min = -most, max = most,
        color = tint,
        decimals = 0,
        suffix = " souls",
        label = "Soul lead",
        change = "difference",
    })
end
