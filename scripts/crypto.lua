--@name        Crypto prices
--@version     1.0
--@icon        coins
--@about       Bitcoin, Ethereum and Monero from CoinGecko: the price, how it moved over the last hour, day and week, and a graph of each.
--@about       Hover a graph for the price at that moment, or a coin's name for its full readout (the menu must be open: that's when there is a pointer).
--@permission  net.get api.coingecko.com
--@permission  draw.hud

-- How this script is put together (a reference for writing your own):
--
--   * The ui.* lines at the top level build this script's page in the menu
--     (Scripts / Crypto prices). Each returns its value now; ui.get reads it
--     later, so changes in the menu take effect at once.
--   * hud.panel declares a panel on the game screen. on_draw() runs 30 times
--     a second and draws into it; the panel can be dragged and resized while
--     the menu is open, and hud.begin hands back its current size.
--   * net.get asks CoinGecko for data. It never waits: the answer arrives
--     later, in the function passed with it. Requests leave one a second.
--   * on_tick() runs 10 times a second; here it decides when to ask again.
--
-- Data: one /coins/markets request per refresh gives every coin's price and
-- statistics; a /coins/{id}/market_chart request per coin gives the graph,
-- asked for less often (every 5 minutes at most) since it changes slowly.

local API = "https://api.coingecko.com/api/v3"

local COINS = {
    { id = "bitcoin",  symbol = "BTC", name = "Bitcoin",  color = "#f7931a" },
    { id = "ethereum", symbol = "ETH", name = "Ethereum", color = "#8c9eff" },
    { id = "monero",   symbol = "XMR", name = "Monero",   color = "#ff6b2c" },
}

local SYMBOLS = { USD = "$", EUR = "€", GBP = "£", CAD = "CA$", AUD = "A$", JPY = "¥" }

local CHART_EVERY = 300     -- seconds between graph refreshes
local BACKOFF_MAX = 600     -- the longest wait after CoinGecko says "too many requests"

-- ---- state --------------------------------------------------------------------------------
-- Declared before the page, so the button's function below can see them.

local market = {}           -- coin id -> its /coins/markets entry
local charts = {}           -- coin id -> { prices = {...}, times = {...} }
local updated_at = nil      -- time.unix() of the last good markets answer
local next_market = 0       -- time.now() when the next markets request is due
local next_chart = 0        -- the same for the graphs
local backoff = 0           -- seconds to wait after a 429; 0 when all is well
local data_key = ""         -- the currency and range the data above is for
local shown_key = ""        -- which coins were on, to fetch a graph for one turned on

-- ---- the page -------------------------------------------------------------------------------

ui.card("Coins")
ui.toggle("bitcoin", "Bitcoin (BTC)", true)
ui.toggle("ethereum", "Ethereum (ETH)", true)
ui.toggle("monero", "Monero (XMR)", true)

ui.card("Display")
ui.choice("currency", "Currency", { "USD", "EUR", "GBP", "CAD", "AUD", "JPY" }, "USD")
ui.choice("range", "Graph", { "24 hours", "7 days" }, "24 hours", "How far back each coin's graph goes.")
ui.choice("tint", "Graph colour", { "Trend", "Coin" }, "Trend",
    "Trend: green when the price rose over the graph's range, red when it fell. Coin: each coin's own colour.")

ui.card("Updates")
ui.slider("every", "Refresh every", 60, {
    min = 30, max = 600, step = 10, format = "%.0f s",
    help = "How often prices are asked for. CoinGecko's free API allows a few calls a minute; graphs refresh every 5 minutes either way.",
})
ui.button("Refresh now", function()
    next_market, next_chart = 0, 0
end, "Asks for prices and graphs again right away.")
ui.stat("updated", "Last update", "Not yet")
ui.stat("status", "Status", "Starting")
ui.note("Prices come from the CoinGecko public API (api.coingecko.com); nothing is sent but which coins and currency to show.")

-- The panel: 300 x 150 to start, resizable down to 170 x 60.
hud.panel("prices", "Crypto", { icon = "coins", w = 300, h = 150, min_w = 170, min_h = 60 })

-- ---- helpers ----------------------------------------------------------------------------------

local function currency() return ui.get("currency") end
local function days() return ui.get("range") == "7 days" and 7 or 1 end

local function enabled()
    local list = {}
    for _, coin in ipairs(COINS) do
        if ui.get(coin.id) then table.insert(list, coin) end
    end
    return list
end

-- Decimals that suit a price: cents for most, more for fractions of a unit.
local function decimals_for(v)
    if currency() == "JPY" then return v < 10 and 2 or 0 end
    if v >= 1 then return 2 end
    if v >= 0.01 then return 4 end
    return 6
end

-- No number from CoinGecko: nothing is shown.
local function money(v)
    if type(v) ~= "number" then return "" end
    return SYMBOLS[currency()] .. fmt.number(v, decimals_for(v))
end

local function big_money(v)
    if type(v) ~= "number" then return "" end
    return SYMBOLS[currency()] .. fmt.compact(v, 2)
end

local function percent(v)
    if type(v) ~= "number" then return "" end
    return fmt.percent(v, 2)
end

local function tint(v)
    if type(v) ~= "number" then return "faint" end
    return v >= 0 and "good" or "bad"
end

local function status(text) ui.set("status", text) end

-- CoinGecko answered 429 (too many requests): wait twice as long each time,
-- up to 10 minutes, and say so on the page.
local function slow_down()
    backoff = backoff == 0 and 60 or math.min(backoff * 2, BACKOFF_MAX)
    next_market = time.now() + backoff
    next_chart = next_market + 5
    status("CoinGecko asked to slow down; trying again in " .. fmt.duration(backoff))
end

-- ---- asking CoinGecko -----------------------------------------------------------------------

local function fetch_market()
    local ids = {}
    for _, coin in ipairs(COINS) do table.insert(ids, coin.id) end
    local url = API .. "/coins/markets?vs_currency=" .. string.lower(currency())
        .. "&ids=" .. table.concat(ids, ",") .. "&price_change_percentage=1h,24h,7d"
    local asked_for = data_key
    net.get(url, function(res)
        if asked_for ~= data_key then return end     -- the currency changed meanwhile
        if res.status == 429 then slow_down() return end
        if not res.ok then
            status("Couldn't reach CoinGecko: " .. (res.error or "no answer"))
            return
        end
        local data = json.decode(res.body)
        if type(data) ~= "table" then
            status("CoinGecko's answer wasn't readable")
            return
        end
        local now = time.unix()
        for _, entry in ipairs(data) do
            market[entry.id] = entry
            -- Carry the graph up to now with the newest price.
            local chart = charts[entry.id]
            if chart and type(entry.current_price) == "number" and #chart.times > 0
                and now - chart.times[#chart.times] > 30 then
                table.insert(chart.prices, entry.current_price)
                table.insert(chart.times, now)
            end
        end
        updated_at = now
        backoff = 0
        status("Up to date")
    end)
end

local function fetch_chart(coin)
    local url = string.format("%s/coins/%s/market_chart?vs_currency=%s&days=%d",
        API, coin.id, string.lower(currency()), days())
    local asked_for = data_key
    net.get(url, function(res)
        if asked_for ~= data_key then return end
        if res.status == 429 then slow_down() return end
        if not res.ok then return end
        local data = json.decode(res.body)
        if type(data) ~= "table" or type(data.prices) ~= "table" then return end
        -- Each point is { milliseconds since 1970, price }.
        local prices, times = {}, {}
        for _, point in ipairs(data.prices) do
            if type(point) == "table" and type(point[1]) == "number" and type(point[2]) == "number" then
                table.insert(times, point[1] / 1000)
                table.insert(prices, point[2])
            end
        end
        charts[coin.id] = { prices = prices, times = times }
    end)
end

-- ---- callbacks ---------------------------------------------------------------------------------

function on_tick()
    -- A new currency or range: what we have is for the old one.
    local key = currency() .. "/" .. days()
    if key ~= data_key then
        data_key = key
        market, charts = {}, {}
        updated_at = nil
        next_market, next_chart = 0, 0
    end
    -- A coin turned on: fetch its graph soon instead of in 5 minutes.
    local on = {}
    for _, coin in ipairs(enabled()) do table.insert(on, coin.id) end
    local shown = table.concat(on, ",")
    if shown ~= shown_key then
        shown_key = shown
        next_chart = math.min(next_chart, time.now() + 1)
    end

    local now = time.now()
    if now >= next_market then
        next_market = now + ui.get("every")
        fetch_market()
    end
    if now >= next_chart then
        next_chart = now + math.max(CHART_EVERY, ui.get("every"))
        for _, coin in ipairs(enabled()) do fetch_chart(coin) end
    end
    if updated_at then ui.set("updated", fmt.ago(time.unix() - updated_at)) end
end

-- ---- drawing -------------------------------------------------------------------------------------
--
-- The layout is measured, not guessed: hud.text_width and hud.font_height
-- give the sizes the menu's fonts draw at, so the text column is exactly as
-- wide as its widest line and the graphs get the rest.

local DOT = 13              -- the coin's dot, then its symbol from here
local GAP = 10              -- between a label and its value
local PAD = 8               -- between the text column and the graph

-- What a coin's row says: its price and 24 h change, as text.
local function row_text(coin)
    local m = market[coin.id]
    local day = m and m.price_change_percentage_24h_in_currency
    return { m = m, day = day, price = m and money(m.current_price) or "", change = percent(day) }
end

-- A coin's full readout, for hovering its text. The last row's value is the
-- age of the data, set as it is drawn.
local function tip_for(coin, m)
    local day = m.price_change_percentage_24h_in_currency
    local ath_from = m.ath_change_percentage
    return {
        title = coin.name .. " (" .. coin.symbol .. ")",
        rows = {
            { "Price", money(m.current_price) },
            { "1 hour", percent(m.price_change_percentage_1h_in_currency), color = tint(m.price_change_percentage_1h_in_currency) },
            { "24 hours", percent(day), color = tint(day) },
            { "7 days", percent(m.price_change_percentage_7d_in_currency), color = tint(m.price_change_percentage_7d_in_currency) },
            { "24 h high", money(m.high_24h) },
            { "24 h low", money(m.low_24h) },
            { "Market cap", big_money(m.market_cap) .. (m.market_cap_rank and ("  #" .. m.market_cap_rank) or "") },
            { "24 h volume", big_money(m.total_volume) },
            { "All-time high", money(m.ath) },
            { "From the high", percent(ath_from), color = tint(ath_from) },
            { "Updated", "" },
        },
    }
end

-- What a coin's row and readout say, made again only when its market entry
-- changes (each answer brings new ones, and a new currency empties them):
-- on_draw runs 30 times a second, the prices change once a minute.
local shown = {}            -- coin id -> { m = its entry, text = row_text, tip = tip_for }
local function shown_for(coin)
    local m = market[coin.id]
    local s = shown[coin.id]
    if s and s.m == m then return s end
    s = { m = m, text = row_text(coin), tip = m and tip_for(coin, m) or nil }
    shown[coin.id] = s
    return s
end

-- The text column's width for these rows: the widest line, in the two-line
-- layout (symbol + price, name + change) or the one-line one.
local function column_width(coins, texts, tall)
    local widest = 0
    for _, coin in ipairs(coins) do
        local t = texts[coin.id]
        local symbol = hud.text_width(coin.symbol, "title")
        local price = hud.text_width(t.price, "number")
        local change = hud.text_width(t.change, "small")
        if tall then
            widest = math.max(widest, symbol + GAP + price, hud.text_width(coin.name, "small") + GAP + change)
        else
            widest = math.max(widest, symbol + GAP + price + GAP + change)
        end
    end
    return DOT + widest
end

-- One coin's row: its text on the left, the graph on the right. A tall row
-- has two lines (symbol and price, name and 24 h change); a short one, when
-- the panel is resized small, puts it all on one.
local function draw_coin(coin, s, ago, y, row_h, left, w, show_graph, tall)
    local t = s.text
    local day = t.day
    local title_h, small_h, number_h = hud.font_height("title"), hud.font_height("small"), hud.font_height("number")
    local change_w = hud.text_width(t.change, "small")
    local symbol_w = hud.text_width(coin.symbol, "title")

    if tall then
        local top = y + math.floor((row_h - (title_h + 3 + small_h)) / 2)
        local second = top + title_h + 3
        hud.circle(4, top + title_h / 2, 3.5, { color = coin.color })
        hud.text(DOT, top, coin.symbol, { font = "title" })
        hud.text(left, top + math.floor((title_h - number_h) / 2), t.price,
            { font = "number", align = "right", max_w = left - DOT - symbol_w - GAP })
        hud.text(DOT, second, coin.name, { font = "small", color = "muted", max_w = left - DOT - change_w - GAP })
        hud.text(left, second, t.change, { font = "small", color = tint(day), align = "right" })
    else
        local top = y + math.floor((row_h - title_h) / 2)
        hud.circle(4, top + title_h / 2, 3, { color = coin.color })
        hud.text(DOT, top, coin.symbol, { font = "title" })
        hud.text(left - change_w - GAP, top + math.floor((title_h - number_h) / 2), t.price,
            { font = "number", align = "right", max_w = left - change_w - GAP * 2 - DOT - symbol_w })
        hud.text(left, top + math.floor((title_h - small_h) / 2), t.change, { font = "small", color = tint(day), align = "right" })
    end

    -- Hovering the text shows the whole readout.
    if s.tip then
        local rows = s.tip.rows
        rows[#rows][2] = ago
        hud.tip(0, y, left, row_h, s.tip)
    end

    if not show_graph then return end
    local gx, gy, gw, gh = left + PAD, y + 5, w - left - PAD, row_h - 10
    local chart = charts[coin.id]
    if not chart or #chart.prices < 2 then
        hud.text(gx + gw / 2, y + math.floor((row_h - hud.font_height("small")) / 2), "Loading…",
            { font = "small", align = "center", color = "faint" })
        return
    end
    local prices = chart.prices
    local rising = prices[#prices] >= prices[1]
    hud.graph(gx, gy, gw, gh, prices, {
        times = chart.times,
        color = ui.get("tint") == "Coin" and coin.color or (rising and "good" or "bad"),
        prefix = SYMBOLS[currency()],
        decimals = decimals_for(prices[#prices]),
        label = coin.name .. " · " .. ui.get("range"),
    })
end

function on_draw()
    local w, h = hud.begin("prices")
    if not w then return end        -- hidden (its switch on the page is off)

    local coins = enabled()
    if #coins == 0 then
        hud.text(0, 2, "No coins on: pick some in Scripts / Crypto prices.", { font = "small", color = "faint", max_w = w })
        return
    end

    -- The layout follows the panel's size: rows share the height (two lines
    -- each when they fit), the footer comes when there's room, and the
    -- graphs take what the text column leaves, when that's enough for one.
    local texts, shows = {}, {}
    for _, coin in ipairs(coins) do
        local s = shown_for(coin)
        shows[coin.id] = s
        texts[coin.id] = s.text
    end
    local ago = updated_at and fmt.ago(time.unix() - updated_at) or ""
    local tall_h = hud.font_height("title") + 3 + hud.font_height("small") + 8
    local footer_h = hud.font_height("caption") + 4
    local footer = h >= #coins * tall_h + footer_h
    local rows_h = footer and h - footer_h or h
    local row_h = rows_h / #coins
    local tall = row_h >= tall_h
    local column = math.ceil(column_width(coins, texts, tall))
    local show_graph = w - column - PAD >= 70
    local left = show_graph and column or w

    for i, coin in ipairs(coins) do
        local y = (i - 1) * row_h
        draw_coin(coin, shows[coin.id], ago, y, row_h, left, w, show_graph, tall)
        if i < #coins then
            hud.line(0, y + row_h, w, y + row_h, { color = "faint", alpha = 0.3 })
        end
    end

    if footer then
        local text = updated_at and ("CoinGecko · updated " .. ago)
            or ("CoinGecko · " .. string.lower(ui.get("status")))
        hud.text(0, h - hud.font_height("caption"), text, { font = "caption", color = "faint", max_w = w })
    end
end
