--@name        More Birds
--@version     3.0
--@icon        feather
--@about       Rotate your Steam name after each match or pick a name by hand.
--@about       Try a gamertag, a bird count, a random style or your own list.
--@permission  game.players
--@permission  steam.name
--@permission  store

-- The store is shared by every account on this PC.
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
    ui.set("original", rec and rec.original or "Not seen yet")
    ui.set("here", fmt.number(rec and rec.changes or 0))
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
    ui.set("total", fmt.number(total) .. " changes on " .. fmt.number(accounts) ..
        (accounts == 1 and " account" or " accounts"))
end

-- ---- styles --------------------------------------------------------------------------------

local function pick(t) return t[math.random(#t)] end
local function random_text(chars, n)
    local result = {}
    for i = 1, n do
        local k = math.random(#chars)
        result[i] = chars:sub(k, k)
    end
    return table.concat(result)
end

local function hex(n) return random_text("0123456789abcdef", n) end
local function letters(n) return random_text("ABCDEFGHIJKLMNOPQRSTUVWXYZ", n) end
local function adjective()
    return pick({"Frosty","Tiny","Silent","Lucky","Turbo","Velvet","Dusty","Cosmic","Neon","Lazy","Salty","Wild"})
end
local function noun()
    return pick({"Otter","Raven","Toaster","Comet","Ghost","Badger","Falcon","Moose","Pilot","Panda","Gecko","Waffle"})
end

-- Short display patterns only. No wallet keys or digest inputs are involved.
local styles = {"More Birds", "Gamertag", "My list", "Shuffle", "Barcode", "Lookalikes", "Numbers", "MD5 style", "SHA style",
    "Ethereum", "Bitcoin", "Solana", "Call sign", "Arcade", "File name", "Robot", "License plate", "Binary",
    "Zeroes", "Stitches", "Brackets", "Morse", "Slashes", "Static"}
local generators = {
    ["More Birds"] = function() return name_for(digit_string(tonumber(ui.get("digits")))) end,
    Gamertag = function() return adjective() .. noun() .. digit_string(3) end,
    Numbers = function()
        local n = digit_string(tonumber(ui.get("digits")))
        return ui.get("sep") and with_commas(n) or n
    end,
    ["MD5 style"] = function() return hex(32) end,
    ["SHA style"] = function() return "sha256:" .. hex(25) end,
    Ethereum = function() return "0x" .. hex(30) end,
    Bitcoin = function() return "bc1q" .. random_text("023456789acdefghjklmnpqrstuvwxyz", 28) end,
    Solana = function() return random_text("123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz", 32) end,
    ["Call sign"] = function() return pick({"Echo","Delta","Bravo","Tango","Zulu","Kilo"}) .. "-" .. digit_string(4) end,
    Arcade = function() return "xX_" .. noun() .. digit_string(2) .. "_Xx" end,
    ["File name"] = function() return noun():lower() .. "_" .. digit_string(4) .. pick({".wav",".zip",".png",".exe"}) end,
    Robot = function() return "Unit " .. letters(2) .. "-" .. digit_string(5) end,
    ["License plate"] = function() return letters(3) .. " " .. digit_string(4) end,
    Barcode = function() return random_text("Il|", 32) end,
    Lookalikes = function() return random_text("Il1|O0", 28) end,
    Zeroes = function() return random_text("oO0", 24) end,
    Stitches = function() return random_text("i!:;", 28) end,
    Brackets = function() return random_text("[]{}()", 24) end,
    Morse = function() return random_text(".-", 32) end,
    Slashes = function() return random_text("/\\|", 26) end,
    Static = function() return random_text("~^*+=?#%&", 22) end,
    Binary = function() return random_text("01", 16) end,
}

local function valid(s)
    return s and s:find("%S") and not s:find("%c") and #s <= 127 and (utf8.len(s) or 33) <= MAX_CHARS
end

local function from_list(previous, current)
    local names, start = {}, 0
    for item in ui.get("list"):gmatch("[^,]+") do
        local name = item:match("^%s*(.-)%s*$")
        if valid(name) then
            table.insert(names, name)
            if name == (previous or current) then start = #names end
        end
    end
    for i = 1, #names do
        local name = names[(start + i - 1) % #names + 1]
        if name ~= current then return name end
    end
end

local next_name, next_sig, next_style
local function settings_sig()
    local style = ui.get("style")
    if style == "My list" then return style .. ui.get("list") end
    if style == "More Birds" or style == "Numbers" or style == "Shuffle" then
        return style .. ui.get("digits") .. tostring(ui.get("sep")) .. ui.get("format")
    end
    return style
end

local function preview(skip, sent)
    local current = sent or steam.name()
    local previous = skip and next_sig == settings_sig() and next_name or nil
    next_sig, next_name = settings_sig(), nil
    local style = ui.get("style")
    next_style = style
    if style == "My list" then
        next_name = from_list(previous, current)
    else
        for i = 1, 8 do
            if style == "Shuffle" then
                repeat next_style = pick(styles) until generators[next_style]
            end
            local candidate = generators[next_style]()
            if valid(candidate) and candidate ~= current and candidate ~= previous then
                next_name = candidate
                break
            end
        end
        if not next_name and previous and previous ~= current then next_name = previous end
    end
    ui.set("next", next_name or (style == "My list" and "Add a different name" or "Check the bird format"))
end

local history = {}
local function history_line(e)
    local who = tostring(e.account or "?"):sub(-4)
    local result = e.ok == false and "Error  " or ""
    local detail = e.ok == false and tostring(e.error or "Refused") or tostring(e.style or e.why or "Rename")
    local before = e.from and e.from ~= "" and e.from or "(unknown)"
    return string.format("%s%s    Account ending %s    %s\n%s  ->  %s",
        result, time.date(e.at or 0, "%b %d %H:%M"), who, detail, before, e.to or "?")
end

local function show_history()
    ui.set("history", true)
    history = {}
    local ok, rows = pcall(store.tail, LOG, 100)
    if ok then
        for _, entry in ipairs(rows) do
            local readable, line = pcall(history_line, entry)
            table.insert(history, readable and line or "Error  Unreadable history entry.")
        end
    else
        table.insert(history, "Error  Could not read name history.")
    end
    ui.set("entries", history)
end

local function record_attempt(entry)
    store.append(LOG, entry)
    if not ui.get("history") then return end
    if #history >= 100 then table.remove(history, 1) end
    table.insert(history, history_line(entry))
    ui.set("entries", history)
end

-- ---- changing it ---------------------------------------------------------------------------

-- Sends one name for an account, records it, checks it after four seconds.
local request = 0
local function apply_name(id, name, why)
    request += 1
    local ticket = request
    local before = steam.name()
    if before == name then
        status("Steam already shows this name.")
        return
    end
    local rec = ensure_record(id, before)
    local sent, err = steam.set_name(name)
    local at = time.unix()
    local entry = { at = at, account = id, from = before or "", to = name, why = why,
        style = why == "put back" and "Original" or next_style }
    if not sent then
        entry.ok = false
        entry.error = tostring(err)
        record_attempt(entry)
        status("Steam: " .. tostring(err))
        refresh()
        return
    end
    entry.ok = true
    record_attempt(entry)
    rec.changes = (rec.changes or 0) + 1
    rec.name = name
    rec.at = at
    save_record(id, rec)
    status("Sent, checking Steam")
    print("Sent " .. name)
    preview(false, name)
    refresh()
    -- Steam takes a moment: read it back and say what it shows.
    timer.after(4, function()
        if ticket ~= request or account_id() ~= id then return end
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
        status("Choose a different name up to 32 characters.")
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

-- ---- the page ------------------------------------------------------------------------------

ui.card("Steam name")
ui.toggle("auto", "After each match", true, "Rename once at the end of a match you played.")
ui.choice("style", "Style", styles, "More Birds", "Shuffle picks a built-in style. Hash and wallet names are decorative.")
ui.stat("next", "Next name", "", "Rename now sends this exact name.")
ui.button("Try another", function() preview(true) end, "Skip this preview without changing Steam.")
ui.button("Rename now", function() do_rename("by hand") end, "Send the preview to Steam.")
ui.stat("state", "Last result", "Nothing yet")

ui.card("My list")
ui.input("list", "Names", "", "Separate names with commas. Each name can have up to 32 characters.")
ui.note("Choose My list to use these names in order. Separate them with commas. Each name can have up to 32 characters.")

ui.card("More Birds and numbers")
ui.choice("digits", "Digits", { "6", "9", "12", "16" }, "16", "How many digits to generate.")
ui.toggle("sep", "Commas", true, "Group digits in threes.")
ui.input("format", "Bird format", "{n} more birds", "Use {n} for the number. The whole name fits in 32 characters.")

ui.card("This account")
ui.stat("original", "Original", "Not seen yet")
ui.stat("lastname", "Last name", "None yet")
ui.button("Put the old name back", put_back, "Restore this account's original Steam name.")

ui.card("History")
ui.stat("here", "This account", "0")
ui.stat("total", "All accounts", "")
ui.button("Show history", show_history, "Browse the last 100 name changes and refusals across accounts.")
ui.window("history", "Name history", function()
    ui.card("Recent attempts")
    ui.log("entries", "No name changes recorded yet.")
end)

preview()
refresh()

-- ---- the match -----------------------------------------------------------------------------

local armed, next_refresh, seen
function on_tick()
    local me = game.me()
    local id = me and me.steam_id
    if id and id ~= "0" and id ~= seen then
        seen = id
        ensure_record(id)
        preview()
        refresh()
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
        if me and me.playing then armed = seen end
        return
    end
    local played = armed
    armed = nil
    if played and played == seen and ui.get("auto") and (phase == "postgame" or phase == "highlight") then
        do_rename("after a match")
    end
end
