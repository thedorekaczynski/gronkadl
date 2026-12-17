--@name        Met before
--@version     1.0
--@icon        users
--@about       Remembers everyone you play with (Steam id, the names they used, their heroes, when, and on which of your accounts)
--@about       and tells you when someone in the match was met before, on any of your Steam accounts on this PC. Bots aren't recorded.
--@permission  game.players
--@permission  store
--@permission  notify
--@permission  draw.hud

-- What it keeps (the store, in the scripts folder's data/met-before):
--
--   "p:<steam id>"   one record per person:
--                      { names = { [name] = unix time last seen with it },
--                        heroes = { [hero] = matches },
--                        matches, first, last,            (unix times)
--                        with, against,                   (matches as teammate / enemy)
--                        by = { [your steam id] = matches }, last_by }
--   "accounts"       your own accounts: { [steam id] = { name, first, last, matches } }
--   log "matches"    one line per finished match: when, how long, your account
--                    and hero, and who was in it.
--
--   "match"          the match in progress, while the script is unloaded
--                    (on_unload saves it, the next load picks it up)
--
-- A person's record is written the moment they're first seen in a match, so
-- nothing is lost if the game closes mid-match; the match's log line is
-- written when it ends, or, if the script never sees it end, when the script
-- next loads (with the time it was last seen).

-- ---- the page -----------------------------------------------------------------------------------

ui.card("Notices")
ui.toggle("notify", "Notify when someone was met before", true)
ui.choice("who", "Who", { "Everyone", "Enemies", "Teammates" }, "Everyone", "Which side of the match to tell you about.")
ui.slider("min_matches", "Matches together, at least", 1, {
    min = 1, max = 20, step = 1, format = "%.0f",
    help = "Someone met fewer times than this isn't announced (the list on screen still shows them).",
})

ui.card("Recorded")
ui.stat("people", "People", "0", "Everyone recorded, on all your accounts.")
ui.stat("account_count", "Your accounts", "0", "Your Steam accounts this script has seen you play on.")
ui.stat("this_match", "This match", "Not in a match")
ui.note("The records stay on this PC, in the scripts folder (Scripts / Library: Open folder).")

hud.list("met", "Met before", { icon = "users", empty = "No one you've met before" })

-- ---- state ----------------------------------------------------------------------------------------

local accounts = store.get("accounts") or {}
local people = 0
for _, key in ipairs(store.keys()) do
    if string.sub(key, 1, 2) == "p:" then people += 1 end
end

-- The match in progress, or nil.
local match = nil
--   match.started    unix time
--   match.last_seen  unix time it was last read: when it ended, if the script stops watching first
--   match.me         your steam id
--   match.seen       steam id -> { name, hero, team, connected } (everyone, this match)
--   match.hero_done  steam id -> true once their hero was counted
--   match.met        list of { id, name, rec (the record as it was before this match), seen_at }
--   match.announce   people waiting to go into the next notice
--   match.announce_at time.now() when that notice is due

-- ---- helpers --------------------------------------------------------------------------------------

local function account_count()
    local n = 0
    for _ in pairs(accounts) do n += 1 end
    return n
end

local function show_counts()
    ui.set("people", fmt.number(people))
    ui.set("account_count", tostring(account_count()))
end

-- "on this account" / "on your other account (Name)"
local function which_account(id)
    if not id or (match and id == match.me) then return nil end
    local acc = accounts[id]
    if acc and acc.name then return "on your other account (" .. acc.name .. ")" end
    return "on your other account"
end

-- The name they went by most recently, other than the current one.
local function old_name(rec, current)
    local best, best_at = nil, -1
    for name, at in pairs(rec.names or {}) do
        if name ~= current and at > best_at then best, best_at = name, at end
    end
    return best
end

local function plural(n, one, many)
    return n == 1 and ("1 " .. one) or (tostring(n) .. " " .. many)
end

local function wanted(entry, me_team)
    local who = ui.get("who")
    if who == "Enemies" then return entry.team ~= me_team end
    if who == "Teammates" then return entry.team == me_team end
    return true
end

-- One notice for everyone found in the last few seconds.
local function announce()
    if not match or #match.announce == 0 then return end
    local list = match.announce
    match.announce = {}
    if not ui.get("notify") then return end
    local min = ui.get("min_matches")
    local shown = {}
    for _, m in ipairs(list) do
        if (m.rec.matches or 0) >= min then table.insert(shown, m) end
    end
    if #shown == 0 then return end
    local text
    if #shown == 1 then
        local m = shown[1]
        local where = which_account(m.rec.last_by)
        text = string.format("%s: %s, last %s%s", m.name, plural(m.rec.matches, "match", "matches"),
            fmt.ago(time.unix() - (m.rec.last or time.unix())), where and (" " .. where) or "")
    else
        local names = {}
        for i = 1, math.min(#shown, 3) do
            table.insert(names, string.format("%s (%d)", shown[i].name, shown[i].rec.matches))
        end
        text = "Met before: " .. table.concat(names, ", ")
        if #shown > 3 then text ..= string.format(" and %d more", #shown - 3) end
    end
    notify(text, "info")
    hud.pulse("met")
end

-- ---- recording ----------------------------------------------------------------------------------

-- A person seen for the first time this match: remember what we knew, then
-- count this match in their record.
local function first_sight(p, me)
    local key = "p:" .. p.steam_id
    local rec = store.get(key)
    local now = time.unix()
    if rec then
        local before = { matches = rec.matches, last = rec.last, last_by = rec.last_by, names = rec.names, heroes = rec.heroes }
        local entry = { id = p.steam_id, name = p.name, rec = before, team = p.team, seen_at = now }
        table.insert(match.met, entry)
        if wanted(p, me.team) then
            table.insert(match.announce, entry)
            -- Wait a little so the people loading in together share one notice.
            match.announce_at = time.now() + 4
        end
    else
        rec = { names = {}, heroes = {}, matches = 0, first = now, with = 0, against = 0, by = {} }
        people += 1
    end
    rec.names = rec.names or {}
    rec.by = rec.by or {}
    rec.names[p.name] = now
    rec.matches = (rec.matches or 0) + 1
    rec.last = now
    rec.last_by = me.steam_id
    rec.by[me.steam_id] = (rec.by[me.steam_id] or 0) + 1
    if p.team == me.team then rec.with = (rec.with or 0) + 1 else rec.against = (rec.against or 0) + 1 end
    store.set(key, rec)
end

local function count_hero(p)
    local key = "p:" .. p.steam_id
    local rec = store.get(key)
    if not rec then return end
    rec.heroes = rec.heroes or {}
    rec.heroes[p.hero] = (rec.heroes[p.hero] or 0) + 1
    store.set(key, rec)
end

local function note_account(me)
    local now = time.unix()
    local acc = accounts[me.steam_id] or { first = now, matches = 0 }
    acc.name = me.name
    acc.last = now
    acc.matches = (acc.matches or 0) + 1
    accounts[me.steam_id] = acc
    store.set("accounts", accounts)
end

local function begin_match(me)
    match = {
        started = time.unix(), me = me.steam_id, my_name = me.name,
        seen = {}, hero_done = {}, met = {}, announce = {}, announce_at = nil,
    }
    note_account(me)
    show_counts()
end

local function end_match()
    if not match then return end
    local players = {}
    for id, s in pairs(match.seen) do
        table.insert(players, { id = id, name = s.name, hero = s.hero, team = s.team })
    end
    if #players > 0 then
        store.append("matches", {
            started = match.started, ended = match.last_seen or time.unix(),
            me = match.me, my_hero = match.my_hero, players = players,
        })
    end
    match = nil
    ui.set("this_match", "Not in a match")
end

-- A match the script was reloaded in the middle of (see on_unload) is picked
-- up again if it comes back within this long, so no one is counted twice;
-- otherwise its log line is written as it was last seen.
local RESUME_WITHIN = 120
local saved = store.get("match")
if saved then
    store.set("match", nil)
    match = saved
    match.announce, match.announce_at = {}, nil
    if time.unix() - (match.last_seen or 0) >= RESUME_WITHIN then end_match() end
end

-- ---- callbacks ------------------------------------------------------------------------------------

local next_look = 0

function on_tick()
    local now = time.now()
    if match and match.announce_at and now >= match.announce_at then
        match.announce_at = nil
        announce()
    end
    if now < next_look then return end
    next_look = now + 1           -- the scoreboard doesn't change faster than this matters

    local me = game.me()
    if not me or not game.in_match() then
        end_match()
        return
    end
    if me.steam_id == "0" then return end       -- not signed in to Steam (or a replay)
    if match and match.me ~= me.steam_id then end_match() end
    if not match then begin_match(me) end
    if me.hero then match.my_hero = me.hero end
    match.my_team = me.team

    match.last_seen = time.unix()

    local known = 0
    for _, p in ipairs(game.players()) do
        if not p.me and not p.bot and not p.relay and p.steam_id ~= "0" then
            local s = match.seen[p.steam_id]
            if not s then
                s = {}
                match.seen[p.steam_id] = s
                first_sight(p, me)
            end
            s.name, s.team, s.connected = p.name, p.team, p.connected
            if p.hero then
                s.hero = p.hero
                if not match.hero_done[p.steam_id] then
                    match.hero_done[p.steam_id] = true
                    count_hero(p)
                end
            end
            known += 1
        end
    end
    ui.set("this_match", string.format("%s, %d met before", plural(known, "person", "people"), #match.met))
    show_counts()
end

function on_draw()
    if not match then return end
    local rows = {}
    for _, m in ipairs(match.met) do
        local s = match.seen[m.id] or {}
        local parts = {}
        if s.hero then table.insert(parts, s.hero) end
        if s.team then table.insert(parts, s.team == match.my_team and "ally" or "enemy") end
        table.insert(parts, "last " .. fmt.ago(m.seen_at - (m.rec.last or m.seen_at)))
        local where = which_account(m.rec.last_by)
        if where then table.insert(parts, (string.gsub(where, "^on ", ""))) end
        local was = old_name(m.rec, m.name)
        if was then table.insert(parts, "was " .. was) end
        table.insert(rows, {
            label = m.name,
            value = plural(m.rec.matches or 0, "match", "matches"),
            detail = table.concat(parts, " · "),
            on = s.connected ~= false,
        })
    end
    hud.rows("met", rows)
end

-- The script is going away (why: "reload", "exit", "stopped" or "removed").
-- The match in progress is kept for the next load to pick up, or, with the
-- file deleted and no next load, its log line is written now.
function on_unload(why)
    if not match then return end
    if why == "removed" then
        end_match()
    else
        match.announce, match.announce_at = nil, nil
        store.set("match", match)
    end
end

show_counts()
