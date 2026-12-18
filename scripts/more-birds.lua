--@name        More Birds
--@version     2.0
--@icon        feather
--@about       Gives you a new bird count on Steam after each match.
--@about       Every change is kept, for every account, so an old name can come back.
--@permission  game.players
--@permission  steam.name
--@permission  store

-- The name is a number followed by " more birds". With separators, a
-- 16-digit number takes 21 characters; with the suffix that is the 32 Steam
-- takes. The store, which is shared by every account on this PC, keeps:
--   account:<id>  what the name was before the first change (original),
--                 the newest name set, how many changes, and when
--   last_account  the newest account seen, for the menu outside a match
--   names         one log line per change: at, account, from, to, why, ok
-- The account id comes from the scoreboard (game.me().steam_id) in a match.

local MAX_CHARS = 32
local LOG = "names"

-- ---- the name ------------------------------------------------------------------------------

local function digit_string(n)
    local digits = { tostring(math.random(1, 9)) }
    for i = 2, n do digits[i] = tostring(math.random(0, 9)) end
    return table.concat(digits)
end

local function with_commas(s)
    local first = #s % 3
    if first == 0 then first = 3 end
    local out = { s:sub(1, first) }
    for i = first + 1, #s, 3 do out[#out + 1] = s:sub(i, i + 2) end
    return table.concat(out, ",")
end

local function char_count(s) return utf8.len(s) or #s end

-- The full name for a number. Drops digits from the front when the format
-- leaves less room. nil when even one digit does not fit.
local function name_for(number)
    local pattern = ui.get("format") or ""
    if pattern == "" then pattern = "{n} more birds" end
    local commas = ui.get("sep")
    for len = #number, 1, -1 do
        local part = number:sub(#number - len + 1)
        local shown = commas and with_commas(part) or part
        local text = pattern:gsub("{n}", function() return shown end)
        if char_count(text) <= MAX_CHARS then return text end
    end
    return nil
end

-- ---- the accounts --------------------------------------------------------------------------

local function account_id()
    local me = game.me()
    if me and me.steam_id and me.steam_id ~= "0" then return me.steam_id end
    return store.get("last_account")
end

local function load_record(id)
    local rec = id and store.get("account:" .. id) or nil
    return type(rec) == "table" and rec or nil
end

local function save_record(id, rec)
    store.set("account:" .. id, rec)
    store.set("last_account", id)
end

-- The record for an account, made on first sight with the name it had then.
local function ensure_record(id, name)
    local rec = load_record(id)
    local changed = false
    if not rec then
        rec = { first = time.unix(), changes = 0 }
        changed = true
    end
    if not rec.original then
        local original = name or steam.name()
        if original and original ~= "" then
            rec.original = original
            changed = true
        end
    end
    if changed then
        save_record(id, rec)
    elseif store.get("last_account") ~= id then
        store.set("last_account", id)
    end
    return rec
end

local function status(text)
    ui.set("state", text)
end

local function refresh()
    local id = account_id()
    local rec = load_record(id)
    -- A first sight without Steam available fills the original once it is.
    if rec and not rec.original then
        local name = steam.name()
        if name and name ~= "" then
            rec.original = name
            save_record(id, rec)
        end
    end
    ui.set("account", id or "Not seen yet")
    ui.set("here", rec and fmt.number(rec.changes or 0) or "0")
    ui.set("last", rec and rec.at and fmt.ago(time.unix() - rec.at) or "Never")
    ui.set("lastname", rec and rec.name or "None yet")
    local accounts, total = 0, 0
    for _, k in ipairs(store.keys()) do
        if k:sub(1, 8) == "account:" then
            local r = store.get(k)
            if type(r) == "table" then
                accounts += 1
                total += r.changes or 0
            end
        end
    end
    ui.set("accounts", fmt.number(accounts))
    ui.set("total", fmt.number(total))
end

-- ---- the preview ---------------------------------------------------------------------------

local next_name, next_sig = nil, nil

local function settings_sig()
    return tostring(ui.get("digits")) .. "|" .. tostring(ui.get("sep")) .. "|" .. tostring(ui.get("format"))
end

local function preview()
    local digits = math.floor(tonumber(ui.get("digits")) or 16)
    next_name = name_for(digit_string(digits))
    next_sig = settings_sig()
    ui.set("next", next_name or "Longer than Steam takes")
end

-- ---- changing it ---------------------------------------------------------------------------

-- Sends one name for an account, records it, checks it after four seconds.
local function apply_name(id, name, why)
    local before = steam.name()
    if before == name then
        status("Steam already shows this name.")
        return
    end
    local rec = ensure_record(id, before)
    local sent, err = steam.set_name(name)
    local at = time.unix()
    local entry = { at = at, account = id, from = before or "", to = name, why = why }
    if not sent then
        entry.ok = false
        entry.error = tostring(err)
        store.append(LOG, entry)
        status("Steam: " .. tostring(err))
        refresh()
        return
    end
    entry.ok = true
    store.append(LOG, entry)
    rec.changes = (rec.changes or 0) + 1
    rec.name = name
    rec.at = at
    save_record(id, rec)
    status("Sent, checking Steam")
    print("Sent " .. name)
    preview()
    refresh()
    -- Steam takes a moment: read it back and say what it shows.
    timer.after(4, function()
        local current = steam.name()
        if current == name then
            status("Changed")
        else
            status("Steam has not confirmed it yet")
            print("Steam still shows " .. tostring(current or "nothing"))
        end
        refresh()
    end)
end

local function do_rename(why)
    local id = account_id()
    if not id then
        status("No Steam account seen yet.")
        return
    end
    if next_sig ~= settings_sig() or not next_name then preview() end
    local name = next_name
    if not name then
        status("The name is longer than Steam takes (32 characters).")
        return
    end
    apply_name(id, name, why)
end

local function put_back()
    local id = account_id()
    local rec = load_record(id)
    if not rec or not rec.original then
        status("No earlier name was recorded for this account.")
        return
    end
    apply_name(id, rec.original, "put back")
end

local function show_history()
    local rows = store.tail(LOG, 12)
    if #rows == 0 then
        print("No changes recorded yet.")
        return
    end
    for _, e in ipairs(rows) do
        local account = tostring(e.account or "?")
        if #account > 9 then account = account:sub(1, 4) .. "..." .. account:sub(-4) end
        local from = (e.from and e.from ~= "") and e.from or "(none)"
        local tail = e.ok == false and ("  (" .. tostring(e.error or "refused") .. ")") or ""
        print(string.format("%s  %s  %s -> %s%s", time.date(e.at or 0, "%b %d %H:%M"), account, from,
            tostring(e.to or "?"), tail))
    end
    print("Every change is kept in logs/" .. LOG .. ".jsonl in the script's data folder.")
end

-- ---- the page ------------------------------------------------------------------------------

ui.card("Rename")
ui.toggle("auto", "After each match", true, "Changes the name once when a match you played ends.")
ui.choice("when", "When", { "Any match", "A win", "A loss" }, "Any match", "Which results change the name.")
ui.slider("wait", "Wait after the end", 5, {
    min = 0, max = 30, step = 1, format = "%.0f s",
    help = "Seconds to let the result settle before the name changes.",
})
ui.stat("state", "Last result", "Nothing yet", "What happened the last time the name was changed.")

ui.card("The name")
ui.stat("next", "Next name", "", "The name the next change will set.")
ui.choice("digits", "Digits", { "6", "9", "12", "16" }, "16",
    "How big the number is. Sixteen digits with commas is the longest Steam takes.")
ui.toggle("sep", "Commas", true, "Write 1,234,567 instead of 1234567.")
ui.input("format", "Name", "{n} more birds", "{n} becomes the number. 32 characters at most.")

ui.card("This account")
ui.stat("account", "Account", "Not seen yet", "The Steam account this page is showing.")
ui.stat("here", "Changes", "0", "How many times this script changed this account's name.")
ui.stat("last", "Last change", "Never", "When this account's name was last changed.")
ui.stat("lastname", "Last name", "None yet", "The newest name this script set for this account.")
ui.button("Rename now", function() do_rename("by hand") end, "Changes the name at once.")
ui.button("Put the old name back", put_back, "Sets the name this account had before the first change.")

ui.card("Every account")
ui.stat("accounts", "Accounts", "0", "How many Steam accounts have a record on this PC.")
ui.stat("total", "Changes", "0", "Changes across every account on this PC.")
ui.note("Every change is kept in the scripts folder, for each account played on this PC.")
ui.button("Show history", show_history, "Prints the newest changes, and refusals, into this script's output.")

preview()
refresh()

-- ---- the match -----------------------------------------------------------------------------

local armed, pending = false, false

local function wanted(me)
    local when = ui.get("when")
    if when == "Any match" then return true end
    local m = game.match()
    local winner = m and m.winning_team
    local team = me and me.team
    if winner == nil or team == nil then
        status("The winner was not known, so the name stayed.")
        return false
    end
    local won = winner == team
    if when == "A win" and not won then return false end
    if when == "A loss" and won then return false end
    return true
end

function on_tick()
    local me = game.me()
    if me and me.steam_id and me.steam_id ~= "0" and store.get("last_account") ~= me.steam_id then
        ensure_record(me.steam_id)
    end
    if next_sig ~= settings_sig() then preview() end

    local now = time.now()
    if now >= (next_refresh or 0) then
        next_refresh = now + 2
        refresh()
    end

    local phase = game.phase()
    if phase == nil then return end
    if phase == "playing" then
        if me and me.playing then armed = true end
        return
    end
    if phase ~= "postgame" and phase ~= "highlight" then
        armed = false
        return
    end
    if not armed or pending or not ui.get("auto") then return end
    armed = false
    if not wanted(me) then return end
    pending = true
    local wait = tonumber(ui.get("wait")) or 0
    if wait > 0 then
        timer.after(wait, function()
            pending = false
            do_rename("after a match")
        end)
    else
        pending = false
        do_rename("after a match")
    end
end
