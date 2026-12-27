# Scripting

Scripts are Lua files (the [Luau](https://luau.org) dialect) that add their
own page to the menu, draw panels and marks on the game screen, keep their
own data, and read the scoreboard, the world or a web API. Each runs in a
sandbox and can only do what its header asks for and you allowed.

- [Where scripts live](#where-scripts-live)
- [The header and permissions](#the-header-and-permissions)
- [How a script runs](#how-a-script-runs)
- [A page in the menu: `ui`](#a-page-in-the-menu-ui)
- [On the game screen: `hud`](#on-the-game-screen-hud)
- [Keeping data: `store`](#keeping-data-store)
- [The web: `net`](#the-web-net)
- [The game: `game`](#the-game-game)
- [Helpers: `time`, `fmt`, `json`, `color`, `timer`, `notify`, `print`](#helpers)
- [The shipped scripts](#the-shipped-scripts)
- [Limits](#limits)

## Where scripts live

`%APPDATA%\gronkadl\scripts\`: every `.lua` file there is a script. The
**Library** page of the **Scripts** category lists them, and **Open folder**
there opens the folder. The folder is checked every second: a new or saved
file is picked up on its own, no reload needed.

```
scripts\
  clock.lua               a script
  grants.json             which scripts are on, and what each was allowed
  data\<file name>\
    settings.json         its page's values, its panels' places and sizes
    store.json            its store (keyed tables)
    logs\<log>.jsonl      its logs (one JSON value a line)
```

The examples are copied in the first time the folder is made; **Restore
examples** in the Library copies back any that were deleted or changed.

**Nothing runs until you turn it on.** The Library has a row per script: its
icon, name and version, what it does, the short names of what it asks for
(hover them for each in full), and its switch. A script that is off is only
read for its header; it is never loaded. Turning on one that asks for
nothing starts it. Turning on one that asks for permissions lists them under
its row first, in plain words, with **Allow** and **Cancel**: it starts only
on Allow, with exactly those. Turning it off keeps what it was allowed, so
turning it on again starts it at once. Under the list: **Open folder**,
**Refresh** (every file read again: new files show up, removed ones go, the
ones that are on restart), **Restore examples** (the shipped scripts written
back) and **Turn all off**.

Clicking a row opens its details under it: what it costs the script thread
(milliseconds a second) and its memory while it runs, why it failed when it
did, what it was allowed (or asks for), the last lines it `print`ed (its
errors in red), and **Settings** (its page), **Reload** and **Take back**
(turns it off and forgets what it was allowed, so turning it on asks
again).

A script that is running and declared settings or panels gets its own page
in the page column, under **On**, named after it, with its own icon
(`--@icon`). The page holds only what the script declared: its settings, and
the switches for its panels. A script that is off, didn't start, stopped or
asks for more has no page; its row in the Library says why.

## The header and permissions

A script begins with comment lines that start with `--@`. They are read
without running the script.

```lua
--@name        Crypto prices
--@version     1.0
--@icon        coins
--@about       Bitcoin, Ethereum and Monero from CoinGecko.
--@about       A second --@about line continues the first.
--@permission  net.get api.coingecko.com
--@permission  draw.hud
```

| Field | |
|---|---|
| `--@name` | Shown in the menu (up to 48 characters). Without one, the file's name. |
| `--@version` | Shown after its name in the Library. |
| `--@icon` | Its icon in the Library and the page column while it runs: one of the names under [Panels](#panels). Without one, a terminal. |
| `--@about` | What it does, in a sentence or two. Several lines are joined. |
| `--@permission` | One per line. |

The header is every comment line before the first line of code; plain `--`
comments among them are fine. An unknown `--@` field or permission makes the
script invalid (its row in the Library says which line).

| Permission | What it allows | Shown to you as |
|---|---|---|
| `draw.hud` | `hud.*`: panels, shapes, graphs and marks on the game screen | Draw panels on the game screen |
| `notify` | `notify()`: the menu's notices | Show notifications |
| `store` | `store.*`: its own data, kept between sessions | Keep its own data on this PC between sessions |
| `net.get <host>` | `net.get()` to that host, over HTTPS | Read data from `<host>` over HTTPS |
| `game.players` | `game.players()`, `game.me()`, `game.in_match()`, `game.phase()`, `game.match()` | See match progress, the winner and player names, Steam IDs, heroes and stats |
| `game.world` | `game.world()`, `game.view()`: positions of you, heroes, crates and Sinner's Sacrifices | See where heroes, crates and Sinner's Sacrifices are, and where you are and look |
| `game.abilities` | `game.abilities()`: each hero's four abilities, their cooldowns, charges and numbers, and where the hero is | See each hero's abilities as your game has them (cooldowns, charges and their numbers) and where that hero is |
| `steam.name` | `steam.name()` and `steam.set_name(text)` | Read and change your public Steam display name across all games |
| `chat.send` | `chat.say()`, `chat.team()`, `chat.ready()`: lines in the match chat, sent as you | Send chat messages in your match, as you, to everyone or your team |
| `game.stats` | `stats` and `items` on you and each hero in `game.world()`, `spirit_taken` and `survival` on each enemy, and `game.spirit_hit()` | See each hero's stats and items as your game has them (spirit power, resists, barrier, fire rate, the items they hold), how much of your spirit damage each enemy took, and whether a hit can kill them |

`net.get` takes one host per line; a script that reads two sites has two
lines. Everything else (`ui`, `time`, `fmt`, `json`, `color`, `timer`,
`print`) needs no permission.

**Asking.** A script is allowed exactly what its header asks for when you
turn it on. An edit that keeps the same permissions runs at once. An edit
that asks for more stops a script that is on: a notice says so, its row
says what is new, clicking it lists what it asks for again with the new ones
marked, and it runs again only once you allow it (or **Turn off**). Calling something the header didn't
ask for is an error that names the line to add.

## How a script runs

Scripts run on their own thread, never the game's or the renderer's. A slow
script can't stall a frame: the screen shows its last finished frame. The
thread sleeps until a script has something due (a tick, a draw, a timer, an
answer) or the menu sends it something; with no script on it wakes once a
second, to look at the folder.

1. **The top level** runs once, when the script loads (or reloads). This is
   where its page (`ui.*`) and panels (`hud.panel`, `hud.list`) are declared;
   they can't be declared later.
2. Then, if the script defines them, these globals are called:

| Callback | When |
|---|---|
| `on_tick()` | 10 times a second. Work that isn't drawing: reading the game, deciding when to fetch. |
| `on_draw()` | 30 times a second, with `draw.hud`. Everything the script shows on screen, drawn fresh each time. |
| `on_key(key)` | A key bound in one of its `ui.key` settings went down; `key` is that setting's key. |
| `on_unload(why)` | The script is about to go away. `why`: `"reload"` (the file changed, its permissions changed, or **Reload**), `"removed"` (the file was deleted), `"off"` (turned off, or its permissions taken back), `"stopped"` (too many errors) or `"exit"` (gronkadl is unloading). Its last chance to `store.set` what it wants kept: the store is written after it returns. |

Plus whatever it set up: `timer.after` / `timer.every` functions, `net.get`
answers and `ui.button` presses, all on the same thread, one at a time.

A match in progress is the usual thing to keep in `on_unload`: save it, and
at the next load pick it up again if it's recent (session.lua and
met-before.lua do this, so an edit mid-match neither loses the match nor
counts anyone twice).

**Errors.** An error in a callback is shown in the script's output (a line
starting `error:`) under its row in the Library; the script keeps running. After 3 errors
it stops, with a notice, until you reload it. An error in the top level
stops it at once. An error in `on_unload` is shown but not counted.

**Cost.** `on_draw` runs 30 times a second, so work there is multiplied by
30: build what only changes with the data (a readout's rows, formatted
numbers) when the data changes, and draw from that. The script's page shows
what it costs the script thread.

**The language.** Luau: Lua 5.1 plus `+=`-style operators, `continue`,
string interpolation (`` `{a} and {b}` ``), integer division `//`, and
optional types. The libraries are `string`, `table`, `math` (with
`math.clamp`, `math.round`, `math.sign`, `math.lerp`, `math.map`), `utf8`,
`bit32`, `buffer`, `vector` and `coroutine`. There is no `io`, `os`, `debug`,
`require` or `loadstring`. The built-in libraries are read-only; a script's
own globals (its callbacks, anything it assigns) live in a table of its own,
so scripts can't see or change each other.

## A page in the menu: `ui`

Calls at the top level build the script's page, top to bottom. Values are
saved (in `data\<file>\settings.json`) and come back on the next load. Each
setting returns its current value; `ui.get(key)` reads it again any time, so
a change in the menu applies at once.

A key is 1 to 40 letters, digits, `_`, `-` or `.`, and unique in the script.

| Call | Shows | Returns / `ui.get` gives |
|---|---|---|
| `ui.window(key, title, build)` | Declares a floating window. Its `build` function declares cards and controls once during loading. | whether open |
| `ui.log(key, empty?)` | A searchable log. Pass an array of strings in chronological order to `ui.set`. | entry count |
| `ui.card(title)` | Starts a card; what follows goes in it. | |
| `ui.note(text)` | A paragraph of text. | |
| `ui.toggle(key, label, default, help?)` | A switch. | `true` / `false` |
| `ui.slider(key, label, default, opts)` | A slider. `opts`: `min` (0), `max` (100), `step`, `format` (`"%.0f s"`: one number, `f`, `e` or `g`), `log`, `help`. | a number |
| `ui.choice(key, label, options, default, help?)` | A dropdown of 1 to 24 options (strings). `default`: an option, or its index. | the chosen option's text |
| `ui.color(key, label, "#rrggbb", help?)` | A colour picker. | `"#rrggbbaa"` |
| `ui.input(key, label, default?, help?)` | A text field. | the text |
| `ui.key(key, label, default?, help?)` | A key you bind (`"F6"`, `"Mouse 4"`, `"K"`). It calls `on_key(key)` when pressed in game. | the key's name, or `nil` |
| `ui.button(label, fn, help?)` | A button; `fn` runs when it's clicked, or when the key the person gave it goes down (right-click the button to set one; it's kept with the settings, and listed on Settings / Binds). | |
| `ui.stat(key, label, initial?, help?)` | A read-only line the script updates. | its text |

`ui.set(key, value)` changes a setting (it's saved) or a stat's text. A
choice takes an option's text or index. Keys bound with `ui.key` are heard by
this script only, and only those: a script never sees other keys.

The page also gets an **On screen** card, with a switch per panel and a
button that puts them back where they started, and a **Script** card.

```lua
ui.card("Display")
ui.choice("currency", "Currency", { "USD", "EUR" }, "USD")
ui.slider("every", "Refresh every", 60, { min = 30, max = 600, step = 10, format = "%.0f s" })
ui.button("Refresh now", function() next_fetch = 0 end)
ui.stat("status", "Status", "Starting")

function on_tick()
    if ui.get("currency") == "EUR" then ... end
    ui.set("status", "Up to date")
end
```

### Floating windows and logs

Declare each window at the top level. The build function runs once and
accepts the same cards, settings, buttons and readouts as the main page.
All keys belong to the script, including those inside windows. Declare
windows separately, without nesting them.

```lua
ui.window("history", "History", function()
    ui.card("Recent entries")
    ui.log("rows", "No entries yet.")
    ui.button("Clear view", function() ui.set("rows", {}) end)
end)

ui.card("Activity")
ui.button("Show history", function()
    ui.set("rows", {"First entry", "Second entry"})
    ui.set("history", true)
end)
```

Use `ui.set(key, true)` to open, restore or bring a window forward.
`ui.set(key, false)` closes it. `ui.get(key)` stays true while minimized.
Drag the title to move, double-click it to minimize or restore, and drag
the bottom right corner to resize. The window stays with you across pages
and hides with the menu. Its position and size last until the script reloads.
Up to eight windows can be open together. Opening another closes the one
furthest back.

A log accepts up to 256 strings of up to 480 bytes each, oldest first.
`ui.set` replaces the displayed list. The viewer shows newest first and
filters by text. Scroll with the wheel or drag the scrollbar. New entries appear at the top. The viewer has no file access. To keep a history
on disk use `store.append` and read it with `store.tail`.

## On the game screen: `hud`

### Panels

A script declares its panels at the top level, up to 8. They look like the
menu's own HUD panels (the keybinds list, the spectators): a card with a title
and an icon. While the menu is open they can be dragged by the title, and a
resizable one by the grip in its bottom-right corner; the place and size are
saved. Each has a switch on the script's page.

```lua
hud.panel(id, title, opts)   -- a canvas: draw anything in it
hud.list(id, title, opts)    -- rows of label / value / detail, sized to fit
```

`opts` for both: `icon` (below), `shown` (default `true`), `empty` (the text
a list shows with no rows). For `hud.panel`: `w` (240) and `h` (120), the
body's size; `resizable` (`true`); `min_w`, `min_h`, `max_w`, `max_h` (120,
40, 1600, 1200).

Icons (for panels and `--@icon`): `code` `chart` `coins` `users` `user`
`clock` `bell` `star` `info` `list` `eye` `skull` `bolt` `heart` `gem`
`stopwatch` `signal` `terminal` `map` `fire` `target` `shield` `ghost` `wand`
`sparkles` `gauge` `camera` `comments` `bomb` `feather` `gun` `map_pin`
`cloud` `cube` `radar` `flask` `book` `robot`.

A panel is drawn in a frame only if `on_draw` draws it: skip it (outside a
match, with nothing to show) and it's not on screen.

```lua
function on_draw()
    local w, h = hud.begin("prices")   -- nil when its switch is off
    if not w then return end
    hud.text(0, 0, "Hello", { font = "title" })
end
```

| Call | |
|---|---|
| `hud.begin(id)` → `w, h` or `nil` | Starts drawing a panel; returns its body's size (what the person resized it to). Shapes after it go in that panel, until the next `begin`. |
| `hud.rows(id, rows)` | Fills a list. Each row: `{ "label", "value" }` or `{ label =, value =, detail =, on = }`. `detail` is a second, fainter line; `on = false` dims the row. Up to 64. |
| `hud.pulse(id)` | Makes the panel glow for a moment, to draw the eye ("someone new"). |
| `hud.visible(id)` → bool; `hud.visible(id, on)` | Reads or flips its switch (for a show/hide key). |

### Shapes

Coordinates are pixels in the panel's body: (0, 0) is its top-left, `w, h`
from `hud.begin` its size. Anything outside is clipped.

| Call | `opts` |
|---|---|
| `hud.text(x, y, text, opts)` | `font`, `color`, `alpha`, `align` (`left`, `center`, `right`: which side `x` is), `max_w` (longer text is cut with an ellipsis "…"; `align` places the cut text). `y` is the top of the text. |
| `hud.rect(x, y, w, h, opts)` | `color`, `alpha`, `radius`, `stroke` (a width: an outline instead of filled). |
| `hud.line(x1, y1, x2, y2, opts)` | `color`, `alpha`, `width`. |
| `hud.circle(x, y, r, opts)` | `color`, `alpha`, `stroke`. |

**Fonts**: `caption` (10.5 px), `small` (11.5), `body` (12), `title` (12,
medium), `heading` (14, semibold), `display` (18, semibold), `number` (11.5,
tabular digits: for numbers that change).

**Measuring text**, for layouts that depend on it (columns as wide as their
widest entry, a value beside a label, centring a block):

| Call | |
|---|---|
| `hud.text_width(text, font?)` → px | How wide `hud.text` draws it, kerning and tabular digits included. `font` defaults to `body`. |
| `hud.font_height(font?)` → px | A line's height in that font, top to bottom. |

Both come from the fonts the menu draws with, so they match what's drawn
exactly. They work anywhere (the
top level, `on_tick`, not only `on_draw`) and need no permission. Before the
first frame has been drawn they're an estimate.

```lua
local label_w = hud.text_width("Price", "small")
hud.text(0, y, "Price", { font = "small", color = "muted" })
hud.text(label_w + 8, y, price, { font = "number" })
y += hud.font_height("number") + 4
```

**Colours**: the menu theme's `text`, `label`, `muted`, `faint`, `accent`,
`good`, `warn`, `bad`, `info` (they follow the theme the person picked), or
`"#rrggbb"` / `"#rrggbbaa"`. `alpha` (0 to 1) fades either.

### Graphs

```lua
hud.graph(x, y, w, h, values, opts)
```

A line graph of `values` (numbers, oldest first, up to 4000), with a fading
fill under it and a dot on the latest value. Hovering it, with the menu open,
shows a crosshair and a readout: the value there, its time, the change from
that point to the latest, and the range.

| `opts` | |
|---|---|
| `times` | One unix time per value: the readout then says when ("Today 14:05", "Mon 09:30"). |
| `min`, `max` | The vertical scale. Default: the values' range plus a margin. Give `min = -m, max = m` for a graph around zero. |
| `color`, `alpha`, `fill` (`true`), `width` (1.5) | |
| `decimals` (2), `prefix`, `suffix` | How values read: `prefix = "$"`, `suffix = " souls"`. |
| `label` | The readout's title. |
| `change` | `"percent"` (default), `"difference"` (for values that cross zero), or `"none"`. |

The graph is drawn with one column a pixel (the lowest and highest value in
it), so thousands of values cost the same as a few hundred.

### Readouts

```lua
hud.tip(x, y, w, h, { title = "Bitcoin", rows = { { "Price", "$97,000" }, { "24 hours", "+2.1%", color = "good" } } })
```

Hovering that area of the panel, with the menu open, shows a readout like the
graph's: a title and up to 16 rows of label and value, each value tinted if
it has a `color`. Readouts are drawn by the renderer at its own rate, so they
follow the pointer smoothly whatever the script's rate.

### Marks in the world

```lua
hud.marker(x, y, z, opts)    -- in on_draw, anywhere (not inside a panel)
```

A mark at a world position, drawn on the game screen where that point is
(nothing when it's behind you). `opts`: `shape` (`"dot"`, `"diamond"`,
`"ring"`), `size` (4, in pixels), `color`, `alpha`, `text` (a label above it),
`distance` (`true`: adds how far it is from you, "12 m"), `lift` (draws the
mark this many units above the point; the distance is still to the point),
`icon` (the game's own art in place of the shape: an ability or item by its
game name, `"ability_sleep_dagger"`, `"upgrade_target_stun"`, or a hero by
name, `"Haze"`; `size` is then its half width, 12 by default; an ability's
icon takes `color`, an item's and a hero's keep their colours).
Up to 256 a frame. Positions come from `game.world()`; the projection is the
renderer's own, so a mark stays on its spot as the camera moves. To put a
mark above a thing rather than at its feet, lift it by its `height`:
`hud.marker(c.x, c.y, c.z, { lift = (c.height or 40) + 12, distance = true })`,
so its distance matches `fmt.distance` of the same point.

```lua
hud.ring(x, y, z, radius, opts)   -- in on_draw, anywhere (not inside a panel)
```

A circle lying flat at height `z` around a world point, `radius` units
across from its centre: an ability's reach on the ground. The parts of it
behind the camera aren't drawn. `opts`: `color`, `alpha`, `width` (2, in
pixels, 1 to 8), `fill` (0 to 1: the inside shaded at that fraction of the
colour), `text` (a label on the ring's edge nearest to you). Up to 64 a
frame; a radius from 0 to 20000 units.

## Keeping data: `store`

With the `store` permission a script has its own database in
`data\<file>\`, shared by every Steam account on the PC. Two kinds of data:

**Keyed values**, for what's looked up or updated: a person's record, totals,
the last state.

| Call | |
|---|---|
| `store.get(key)` → value or `nil` | |
| `store.set(key, value)` | Any JSON-shaped value: a table, string, number, boolean. `nil` deletes. |
| `store.keys()` → list | Every key. |

Keys are 1 to 200 bytes. Values are written to `store.json` a moment after a
change, atomically (a crash leaves the old or the new file, never half of
one); up to 8 MB in all. A `store.json` that can't be read is left as it is
and nothing is saved over it; the script's output says so.

**Logs**, for what happens: one line per match, per event.

| Call | |
|---|---|
| `store.append(log, value)` | Adds a line to `logs\<log>.jsonl`. |
| `store.tail(log, n)` → list | The last `n` (20; up to 1000), oldest first. |

A log name is 1 to 32 letters, digits, `_` or `-`; each log is up to 16 MB.

Tables become JSON as you'd expect: a table with keys 1..n is an array, any
other table is an object (an empty table is `{}`), numeric keys of an object
become strings. Steam ids are strings (they don't fit a Lua number exactly).

```lua
local rec = store.get("p:" .. steam_id) or { matches = 0, names = {} }
rec.matches += 1
rec.names[name] = time.unix()
store.set("p:" .. steam_id, rec)
store.append("matches", { at = time.unix(), hero = me.hero, kills = me.kills })
```

## The web: `net`

```lua
net.get(url, function(res) ... end)
```

An HTTPS GET to a host the header names (`--@permission net.get <host>`). It
never waits: the function is called later with `res`:

| `res.` | |
|---|---|
| `ok` | `true` for a 2xx answer. |
| `status` | The HTTP status (0 when nothing answered). |
| `body` | The answer's text. |
| `error` | When not `ok`: why ("HTTP 429", "couldn't connect", "timed out"). |

HTTPS only, port 443, no redirects, no cookies, no headers of your own.
Requests go out one a second per script, up to 8 waiting; each answer is up to
1 MB and 10 seconds. Decode JSON with `json.decode(res.body)`.

Be kind to free APIs: refresh no more often than the data changes, and back
off when the answer is 429 (crypto.lua doubles its wait each time).

## The match chat: `chat`

```lua
chat.say("gg wp")          -- to everyone
chat.team("Need help")     -- to your team
if chat.ready() then ... end
```

A line goes to the match chat as if you typed it, with `--@permission
chat.send`. Each call returns `true` when the line was queued, `false` when
it was dropped.

| Call | |
|---|---|
| `chat.say(text)` | Sends `text` to everyone in the match. |
| `chat.team(text)` | Sends `text` to your team. |
| `chat.ready()` | Whether chat can be sent at all: `false` when the game's chat couldn't be found in this build. |

What a line becomes:

- Up to 127 bytes, cut between characters, never inside one.
- Control characters and line breaks are dropped, a `"` becomes `'` and a `;`
  becomes `,`, so a line is one message and nothing else.
- Spaces around it are trimmed; a line with nothing left isn't sent.

How often: a script can send 3 lines in a burst, then one every 5 seconds;
past that the call returns `false`. The game sends one line a second from
every script together, only in a match, and drops a line still waiting
after 5 seconds (outside a match, nothing is sent).

## Steam display name

With `--@permission steam.name`, a script can change the public display name of
the account currently playing. This affects your whole Steam profile and
persists after you turn the script off. Your login name stays the same.

- `steam.name()` returns the current display name or `nil` if unavailable.
- `steam.set_name(text)` returns `true` when it sends a request or the name
  already matches. Otherwise it returns `false, reason`. Use valid UTF-8,
  1 to 32 characters and at most 127 bytes. Blank names and control codes
  are rejected. All scripts share one change per minute.

Steam can reject or delay a change. Read the name back later to check it.
The call uses the running Steam client. If its Friends interface changes,
these functions can become unavailable.

```lua
local ok, why = steam.set_name("Early Bird")
if ok then
    timer.after(4, function() print(steam.name()) end)
else
    print(why)
end
```

## The game: `game`

### Players (`game.players`)

`game.players()` → a list of everyone on the scoreboard; `game.me()` → your
own entry, or `nil`; `game.in_match()` → whether you're in a match.

### Match state (`game.players`)

`game.phase()` returns a string from the table below. `game.match()` returns
a table with that same `phase`, plus `paused` (a boolean when known) and
`winning_team` (a team number to compare with `game.me().team` when a winner
is known). Both calls return `nil` when the rules are unavailable or the
phase is unknown. They use the scoreboard snapshot, updated four times a second.

| Phase | Meaning |
|---|---|
| `init`, `waiting` | Initializing or waiting for players. |
| `hero_selection`, `intro` | Picking heroes or watching the introduction. |
| `loading`, `pregame` | Waiting for the map or for play to start. |
| `playing` | Play is in progress. Check `paused` separately. |
| `postgame`, `highlight` | Results or the play of the game. Both can occur in one match. |
| `abandoned`, `end` | Abandonment or the terminal state. Neither alone proves a win. |

```lua
local match, me = game.match(), game.me()
if match and match.winning_team and me and me.playing then
    print(match.winning_team == me.team and "Won" or "Lost")
end
```

To run once per finish, remember seeing `playing` and clear that flag on the
first `postgame` or `highlight` reading. See More Birds for a complete example.
A missing reading or disconnect alone does not mean the game finished.

### Player fields

| Field | |
|---|---|
| `name` | Their name. |
| `steam_id` | Their SteamID64 as a string; `"0"` for bots. |
| `hero` | Their hero's name, once picked (else `nil`). |
| `me`, `bot`, `relay` | Yours; a bot; the broadcast relay (GOTV). |
| `connected`, `playing`, `alive` | |
| `watching_you` | Spectating you. |
| `team`, `level`, `souls` | |
| `kills`, `deaths`, `assists`, `last_hits`, `denies` | |
| `hero_damage`, `objective_damage`, `healing` | |

### The world (`game.world`)

`game.world()` → `nil` outside a match, else a table of what's around:

```lua
local w = game.world()
w.me        -- you
w.heroes    -- the other heroes
w.crates    -- breakable crates
w.sinners   -- Sinner's Sacrifices
```

A map holds more crates than one world carries (dl_midtown places 681): when
they don't all fit, `crates` and `sinners` hold the ones nearest to you.

Positions are world units (`x`, `y`, `z`: z is up; a metre is about 39.37
units; `fmt.distance(units)` reads one as "12 m"). Every position is the
thing's origin, at its feet; `height`, where the game's bounds could be read,
is how far its top is above that.

| `w.me.` | |
|---|---|
| `x`, `y`, `z` | Where you stand. |
| `yaw`, `pitch` | Where you look, in degrees. Yaw 0 looks along +x, 90 along +y. |
| `team`, `hero`, `health`, `max_health` | |

| `w.heroes[i].` | |
|---|---|
| `name` | The hero. |
| `player` | Who plays it. |
| `team`, `enemy` | |
| `alive`, `dormant` | See below. |
| `x`, `y`, `z`, `health`, `max_health` | |
| `height` | The top of its collision box above `z`, in units; `nil` when it couldn't be read. |

| `w.crates[i].` | |
|---|---|
| `x`, `y`, `z` | The crate's origin (its base). |
| `height` | As for heroes. |
| `kind` | `"crate"`, `"hideout"` (the hideout's crates), `"parade"` (the parade float's boxes), `"troll"`. |
| `alive` | `false` once it's broken. |
| `dormant` | See below. |
| `health`, `max_health` | |

| `w.sinners[i].` | |
|---|---|
| `x`, `y`, `z` | |
| `height` | As for heroes. |
| `hideout` | The one in the hideout. |
| `alive` | `false` once it's spent: it has no health left. |
| `dormant` | See below. |
| `souls_per_hit` | The souls each hit gives. |
| `state` | The game's own state number for it, as is. Its values aren't named by the game; treat it as opaque. |
| `health`, `max_health` | |

**`alive` and `dormant`.**

- `alive = false`: the thing is still in the game but broken (a crate) or
  spent (a Sinner's Sacrifice), or dead (a hero). It stays listed until the
  game removes it.
- `dormant = true`: the server isn't sending it to you right now (too far,
  out of your team's sight). Its position is where it was last seen, and the
  rest is as it was then; it may have moved, been broken, or gone. Things
  aren't dropped when they go dormant, so a script can show them "last seen".
  A script picking "the nearest" should skip dead ones and treat dormant ones
  as a guess (world-radar.lua fades them and says "last seen").

### Where you look (`game.view`)

`game.view()` → `{ x, y, z, yaw, pitch }` (as `w.me`), or `nil` outside a
match. It needs the `game.world` permission.

`game.world()` builds a table of everything on each call, so the usual split
is: `game.world()` in `on_tick` (10 times a second), kept for `on_draw`, and
`game.view()` in `on_draw`, which is cheap, for anything that has to follow
your view smoothly. world-radar.lua turns its radar this way. The world the
scripts see is refreshed 30 times a second.

### Abilities (`game.abilities`)

`game.abilities()` → `nil` outside a match, else a list with one entry per
hero:

```lua
for _, h in ipairs(game.abilities()) do
  -- h.hero ("Dynamo"), h.player, h.team, h.enemy, h.me, h.alive, h.dormant,
  -- h.x, h.y, h.z (feet)
  for _, a in ipairs(h.abilities) do
    -- a.slot (1 to 4), a.id ("citadel_ability_self_vacuum"), a.name ("Singularity"),
    -- a.locked (an ultimate not trained yet), a.cooldown (seconds left; nil when
    -- it isn't known), a.ready: on your own hero the game's own cast check (its
    -- cooldown, charges, a stun, silence or another cast in progress; a.why says
    -- which in words, "in cooldown"), on anyone else the cooldown alone (nil
    -- when that isn't known), a.charges (nil when it has none),
    -- a.values (nil when the ability isn't known yet)
    local r = a.values and a.values.VacuumRadius
    -- r.value, r.base, r.source ("live", "client", "formula" or "base"), r.current
  end
end
```

`values` holds every number the ability's VData lists, by its VData name
(the names are in [abilities/](abilities/)). Distances are in units (39.37 a
metre), times in seconds. Each says where it came from:

- `"live"`: your own hero's, from the game's own evaluator (spirit power,
  items, upgrades and buffs in, as the game uses it).
- `"client"`: another hero's, from the same evaluator on what your game has of
  them. Whether their items and buffs reach your game isn't proven, so treat
  it as your game's figure for them.
- `"formula"`: another hero's ability your game has no entity of (the server
  sends a player's ability entities to that player only): the game's own
  calculation on that hero's upgrades, sent to everyone, and the stats your
  game has of them. Your game's figure, as for `"client"`.
- `"base"`: the VData's own number, before spirit power, items and upgrades:
  where neither the evaluator nor the formula answers.

`current` is true for `"live"`, `"client"` and `"formula"`. The values are
refreshed while a script asks for them: one hero per game tick, every hero
four times a second.

### Stats (`game.stats`)

With `game.stats`, `w.me` and each of `w.heroes` in `game.world()` carry
`stats`: the numbers your game's stat calculator gives for that hero now
(their level, items and buffs in, as far as your game has them), and the
barrier they have left. A stat the calculator didn't answer is left out, and
`stats` itself is left out until the hero's first refresh. They are refreshed
as the abilities' values are, while a script asks for them.

| `stats.` | The game's stat |
|---|---|
| `spirit_power` | ETechPower |
| `spirit_resist` | ETechArmorDamageReduction: percent; spirit damage taken is `1 - v / 100` of it |
| `bullet_resist` | EBulletArmorDamageReduction |
| `spirit_damage` | ETechDamageScale: percent; spirit damage dealt is `1 + v / 100` of it |
| `weapon_damage` | EWeaponDamageScale |
| `bullet_damage` | EBulletDamage |
| `fire_rate` | EFireRate |
| `clip_size` | EClipSize |
| `reload_time` | EReloadTime |
| `bullet_speed` | EBulletSpeed |
| `bullet_lifesteal`, `spirit_lifesteal` | EBulletLifesteal, ETechLifesteal |
| `max_health`, `health_regen` | EMaxHealth, EHealthRegen |
| `move_speed`, `sprint_speed` | EMaxMoveSpeed, ESprintSpeed: units a second |
| `stamina` | EStamina |
| `ability_cooldown`, `ability_range`, `ability_radius`, `ability_duration` | ETechCooldown, ETechRange, ETechRadius, ETechDuration |
| `debuff_resist`, `melee_resist`, `slow_resist` | EDebuffResist, EMeleeResist, ESlowResistance |
| `healing_amp`, `crit_bonus` | EHealingAmp, ECritDamageBonusScale |
| `barrier` | What their barrier has left: it takes damage before health does. |

Each is the game's number as the calculator gives it; where the table names
no unit, read it against what your own hero shows. Another hero's are your
game's figure for them: whether their items reach your game isn't proven.

They also carry `items`: every shop item the hero holds, read ten times a
second (from your game's copy of each, and in a match your game hosts, the
sandbox, from the match's own where yours is missing). Left out while they
couldn't be read.

| `items[i].` | |
|---|---|
| `id` | The game's name for it: `"upgrade_target_stun"`. `hud.marker`'s `icon` takes it for an active item. |
| `name` | The shop's name: `"Knockdown"`. |
| `slot` | `"weapon"`, `"vitality"` or `"spirit"`. |
| `tier` | 1 to 5. |
| `broker_tier` | The offer tier for a Broker item. Absent for other items. |
| `cost` | Its price in souls, using the Broker price for a Broker offer. |
| `active` | Pressed (or toggled), not passive. |

Each enemy also carries `spirit_taken` once your own ability damage has
hit them in the last 10 seconds and the server's report of that hit
reached your game: how much of the hit they took, measured. Every hit
report gives the damage before the target's mitigation and what went to
their health and barrier; their ratio is the multiplier the server
applied, their spirit resist, your resist reduction and their damage taken
changes in it. Hits under 20 damage before mitigation don't count, since
health damage comes in whole points. It is left out while the enemy's health
is on the other side of a held item's health threshold from the measured hit
(Spirit Resilience adds 15 resist below 50 % health), and while their items
or health are unread.

| `spirit_taken.` | |
|---|---|
| `multiplier` | The newest hit's damage taken over its damage before mitigation: 0.7 is 30 % resist. |
| `health` | Their health fraction before that hit. |
| `age` | Seconds since it arrived. |
| `hits` | Measured hits on them in the 10 seconds. |
| `agree` | Of those, how many match the newest within rounding. Fewer than `hits` means the hits disagree, for example an ability that ignores resist. |

Each enemy also carries `survival`: whether an ability hit that takes all
of their health kills them now.

| `survival.` | |
|---|---|
| `fate` | `"dies"`: nothing read keeps them alive. `"cant_die"`: abilities can't hurt them (invulnerable, spirit invulnerable, no incoming damage, out of the game), or they are unkillable, or Cheat Death just saved them. `"saved"`: Cheat Death, Christmas Miracle or Victor's Shocking Reanimation is ready and turns the hit. `"unknown"`: something that decides it couldn't be read (a Mistletoe link on them, their modifiers, whether an item is ready). |
| `why` | What decided it, in words (`"Cheat Death is ready"`); left out for `"dies"`. |

Whether an item is ready comes from the match's own copy of it, so outside
a match your game hosts the items are `"unknown"`.

```lua
local hit = game.spirit_hit(amount, target, caster)
```

Spirit damage as it reaches `target`'s health: `amount` scaled by the
caster's `spirit_damage`, then by the target's `spirit_resist`, then taken
from its `barrier` first. `target` and `caster` are entries of
`game.world()` with their `stats`; `caster` left out is you. It returns
`nil` when a required stat is unknown or the result is nonfinite.
When `target` has a `spirit_taken` whose hits all agree, its multiplier
stands in for `spirit_resist` and `source` is `"measured"`; otherwise
`source` is `"stats"`. Whether the server's damage before mitigation
already includes the caster's `spirit_damage` isn't established, so with
a nonzero `spirit_damage` a measured estimate can be off by that factor.
The result includes the `source`, the `spirit_resist` percentage and
`barrier` used, `dealt` before the barrier, `absorbed` by the barrier and
`to_health` after it. It also carries `fate` and `why`, copied from the
target's `survival` (`"unknown"` when the target has none). With known
health, `kills` is true when the hit reaches it and `fate` is `"dies"`,
false when it falls short or `fate` is `"cant_die"` or `"saved"`, and left
out when the hit reaches it but `fate` is `"unknown"`. From `"stats"`, the estimate uses the stats available to the
client and cannot confirm which enemy items contributed to resistance;
piercing and increased damage taken can raise actual damage, while a damage
penalty on the caster (Inhibitor's) and damage reductions can lower it.
`lethal-dagger.lua` uses it.

## Helpers

### `time`

| | |
|---|---|
| `time.now()` | Seconds on a steady clock: for measuring and scheduling. |
| `time.unix()` | Seconds since 1970 (UTC), with fractions: for timestamps. |
| `time.date(unix?, format?)` | Local time as text. `unix` defaults to now; `format` to `"%Y-%m-%d %H:%M"`. The format may use `%a %A %b %B %d %H %I %j %m %M %p %S %y %Y %%`. |

### `fmt`

| | |
|---|---|
| `fmt.number(v, decimals?)` | `1234567.8, 1` → `"1,234,567.8"` |
| `fmt.compact(v, decimals?)` | `1234567` → `"1.2M"` (K, M, B, T) |
| `fmt.percent(v, decimals?, signed?)` | `2.345` → `"+2.3%"`; `signed = false` drops the `+`. |
| `fmt.ago(seconds)` | `7200` → `"2 hours ago"`; negative: `"in 2 hours"` |
| `fmt.duration(seconds)` | `3725` → `"1:02:05"`, `95` → `"1:35"` |
| `fmt.distance(units)` | `472` → `"12 m"`, `118` → `"3.0 m"` |

### `json`

`json.encode(value, pretty?)` → text. `json.decode(text)` → value, or `nil`
and the reason. JSON `null` becomes `nil`.

### `color`

Colours as `"#rrggbbaa"` text, for computing them: `color.rgb(r, g, b, a?)`
(0 to 255), `color.mix(a, b, t)`, `color.alpha(c, a)` (0 to 1). They take
`"#..."` colours only (not theme names).

### `timer`

| | |
|---|---|
| `timer.after(seconds, fn)` → id | Runs `fn` once, later. |
| `timer.every(seconds, fn)` → id | Runs `fn` every `seconds` (at least 0.05). |
| `timer.cancel(id)` | |

Up to 64 at once.

### `notify(text, kind?)`

Shows a notice, like the menu's own, prefixed with the script's name. `kind`:
`"info"` (default), `"good"`, `"warn"`, `"bad"`. Up to 100 characters. A
script can show 5 in a burst, then one every 2 seconds; past that,
`notify` returns `false` and nothing is shown.

### `print(...)`

Adds a line to the script's output, under its row in the Library.

### `script`

`script.name` (from the header) and `script.file`.

## The shipped scripts

Each is a worked example; each is off until you turn it on.

| File | Shows how to |
|---|---|
| `clock.lua` | The smallest useful script: a setting, a key with `on_key`, a panel, `hud.visible`, centring with `hud.font_height`. Start here. |
| `more-birds.lua` | Rotate your Steam name once per match or use **Rename now**. Pick a style such as Barcode, Lookalikes or Gamertag, shuffle built-in styles, or cycle through a comma-separated list. **Try another** skips a preview. Hash and wallet styles are random display text. Each account keeps its original name for restore, latest name, change count and timestamps. The shared store remembers the last account and logs attempts with the names, style and result. **Show history** opens a floating window with the last 100 attempts, newest first. |
| `chat-presets.lua` | `chat.say` and `chat.team`: four lines, each with a key and who it goes to, built in a loop of cards; a button per line; `ui.stat` for what happened. |
| `crypto.lua` | Fetch JSON from an API on a schedule with back-off; a resizable panel whose layout is measured with `hud.text_width` and follows its size; graphs with times; a full readout on hover, its rows built once per answer instead of every draw. |
| `met-before.lua` | Record people across matches and accounts in the store; a log line per match; combine several finds into one notice; a list panel that pulses; keep a match across a reload with `on_unload`. |
| `session.lua` | Totals per day and all time in the store, a log with `store.tail`, a button that prints to the output, `on_unload`. |
| `soul-lead.lua` | Sample the scoreboard; a graph around zero with `change = "difference"`; a per-player readout. |
| `world-radar.lua` | `game.world()` for the lists and `game.view()` for a radar that turns smoothly with you; only what's in range, the crates on your floor and nearest first, up to a count; marks in the world above each thing's `height`; the nearest crate and Sinner's Sacrifice; alive and dormant states. |
| `dynamo-ult.lua` | `game.abilities()`: an ability's current number (Singularity's `VacuumRadius`) and where it came from, its cooldown; `hud.ring` around each Dynamo on the ground. |
| `lethal-dagger.lua` | `game.stats`: an enemy's spirit resist and barrier, and `game.spirit_hit()` with your Sleep Dagger's live `Damage` and its `fate` (no mark on an enemy who can't die now); `hud.marker` with the game's own icon over each enemy one dagger kills; a `ui.stat` saying why nothing is marked. |

## Limits

| | |
|---|---|
| Memory | 16 MB per script. Past it, the allocation fails with an error. |
| Time | 10 ms per call (a callback, a timer, an answer); 250 ms for the top level. Past it, the call stops with "ran too long". |
| File | 512 KB of source; 64 scripts. |
| Page | 300 items. |
| Panels | 8 per script; 4000 shapes per panel; 4000 values per graph and 40,000 per frame; 256 KB of text per frame; 256 marks per frame. |
| Net | One request a second, 8 waiting, 1 MB and 10 s each. |
| Store | 8 MB of keyed values; 16 MB per log. |
| Notices | 5 in a burst, then one per 2 s. |
| Chat | 3 lines in a burst, then one per 5 s; the game sends one a second from all scripts, 8 waiting, each dropped after 5 s; 127 bytes a line. |
| Errors | 3, then the script stops until reloaded. |
