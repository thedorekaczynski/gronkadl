--@name        Session
--@version     1.0
--@icon        stopwatch
--@about       Keeps a log of your matches (hero, kills, deaths, assists, souls, damage, how long) and shows today's totals on screen.
--@permission  game.players
--@permission  store
--@permission  draw.hud

-- An example of the store: a keyed table ("days", "totals") updated when a
-- match ends, and an append-only log ("matches") with one line per match.
-- store.tail reads the newest lines back. on_unload keeps a match in
-- progress across a reload, so editing the script mid-match loses nothing.

ui.card("On screen")
ui.toggle("current", "Show the match in progress", true)
ui.toggle("best", "Show today's best match", true)
ui.slider("min_length", "Count matches longer than", 60, {
    min = 0, max = 600, step = 30, format = "%.0f s",
    help = "Shorter ones (a quick test in the sandbox, a reconnect) aren't logged.",
})

ui.card("All time")
ui.stat("all_matches", "Matches", "0")
ui.stat("all_time", "Time played", "0:00")
ui.stat("all_kda", "Kills / deaths / assists", "0 / 0 / 0")
ui.button("Print the last 10 matches", function()
    local rows = store.tail("matches", 10)
    if #rows == 0 then print("No matches logged yet.") return end
    for _, m in ipairs(rows) do
        print(string.format("%s  %-10s %2d/%2d/%2d  %s souls  %s",
            time.date(m.ended, "%b %d %H:%M"), m.hero or "?", m.kills, m.deaths, m.assists,
            fmt.compact(m.souls), fmt.duration(m.ended - m.started)))
    end
end, "Into this script's output (the gear on the Output row, on this page).")

hud.list("today", "Today", { icon = "stopwatch", empty = "No matches yet today" })

-- ---- data -----------------------------------------------------------------------------------------

local function blank() return { matches = 0, seconds = 0, kills = 0, deaths = 0, assists = 0, souls = 0 } end

local totals = store.get("totals") or blank()
local days = store.get("days") or {}      -- "2026-12-15" -> totals for that day, plus .best

local function today_key() return time.date(nil, "%Y-%m-%d") end

local function kda(t) return string.format("%d / %d / %d", t.kills, t.deaths, t.assists) end

local function show_totals()
    ui.set("all_matches", fmt.number(totals.matches))
    ui.set("all_time", fmt.duration(totals.seconds))
    ui.set("all_kda", kda(totals))
end
show_totals()

-- ---- the match in progress ------------------------------------------------------------------------

-- { started, seen, account, hero, kills, deaths, assists, souls, last_hits, ... }
-- seen: the last time (unix) it was read, which is when it ended if the
-- script stops watching before the match does.
local live = nil

-- A match the script was reloaded in the middle of is picked up again if it
-- comes back within this long; otherwise it's logged as it was last seen.
local RESUME_WITHIN = 120

local function add(into, m)
    into.matches += 1
    into.seconds += m.ended - m.started
    into.kills += m.kills
    into.deaths += m.deaths
    into.assists += m.assists
    into.souls += m.souls
end

-- A match's worth, to pick today's best: kills and assists, deaths cost.
local function score(m) return m.kills * 2 + m.assists - m.deaths * 1.5 + m.souls / 5000 end

-- Logs a match and adds it to the totals.
local function close(m)
    m.ended = m.seen or time.unix()
    if m.ended - m.started < ui.get("min_length") then return end
    store.append("matches", m)
    add(totals, m)
    store.set("totals", totals)
    local key = time.date(m.started, "%Y-%m-%d")
    local day = days[key] or blank()
    add(day, m)
    if not day.best or score(m) > score(day.best) then day.best = m end
    days[key] = day
    -- Keep 60 days of daily totals; the log keeps everything.
    local keys = {}
    for k in pairs(days) do table.insert(keys, k) end
    table.sort(keys)
    for i = 1, #keys - 60 do days[keys[i]] = nil end
    store.set("days", days)
    show_totals()
end

local function finish()
    if not live then return end
    close(live)
    live = nil
end

-- The match it was watching when it last unloaded (on_unload below).
local saved = store.get("live")
if saved then
    store.set("live", nil)
    if time.unix() - (saved.seen or 0) < RESUME_WITHIN then live = saved else close(saved) end
end

local next_look = 0

function on_tick()
    local now = time.now()
    if now < next_look then return end
    next_look = now + 1
    local me = game.me()
    if not me or not game.in_match() or not me.playing then
        finish()
        return
    end
    if live and live.account ~= me.steam_id then finish() end
    if not live then live = { started = time.unix(), account = me.steam_id } end
    live.seen = time.unix()
    live.hero = me.hero or live.hero
    live.kills, live.deaths, live.assists = me.kills, me.deaths, me.assists
    live.souls, live.last_hits, live.denies = me.souls, me.last_hits, me.denies
    live.hero_damage, live.objective_damage, live.healing = me.hero_damage, me.objective_damage, me.healing
end

function on_draw()
    local day = days[today_key()]
    local rows = {}
    if day then
        table.insert(rows, { "Matches", tostring(day.matches) })
        table.insert(rows, { "Played", fmt.duration(day.seconds) })
        table.insert(rows, { "K / D / A", kda(day), detail = string.format("%.1f KDA",
            (day.kills + day.assists) / math.max(1, day.deaths)) })
        table.insert(rows, { "Souls", fmt.compact(day.souls), detail = fmt.compact(day.souls / math.max(1, day.matches)) .. " a match" })
        if ui.get("best") and day.best then
            local b = day.best
            table.insert(rows, { "Best", (b.hero or "?") .. "  " .. kda(b), detail = time.date(b.ended, "%H:%M") })
        end
    end
    if live and ui.get("current") then
        table.insert(rows, {
            label = "Now",
            value = (live.hero or "?") .. "  " .. kda(live),
            detail = fmt.duration(time.unix() - live.started) .. " · " .. fmt.compact(live.souls) .. " souls",
        })
    end
    hud.rows("today", rows)
end

-- The script is going away: a reload (an edit, Reload), gronkadl unloading,
-- too many errors, or its file deleted. A match in progress is kept for the
-- next load to pick up (or log, if that's too late); with the file gone
-- there's no next load, so it's logged now.
function on_unload(why)
    if not live then return end
    if why == "removed" then
        close(live)
    else
        store.set("live", live)
    end
    live = nil
end
