--@name        Chat presets
--@version     1.0
--@icon        comments
--@about       Lines you send to the match chat with a key each, to everyone or to your team.
--@permission  chat.send

-- chat.say(text) sends a line to everyone, chat.team(text) to your team,
-- as if you typed it. Each returns false when the line wasn't sent: chat
-- isn't available, the line is empty, or too many were sent too fast (a
-- script can send 3 in a burst, then one every 5 seconds). docs/scripting.md
-- has the details.

local LINES = 4
local DEFAULTS = {
    { text = "gg wp", to = "Everyone" },
    { text = "Need help", to = "Team" },
    { text = "On my way", to = "Team" },
    { text = "Thanks!", to = "Team" },
}

-- One card per line: its text, who it goes to, its key, and a button that
-- sends it now.
for i = 1, LINES do
    local d = DEFAULTS[i]
    ui.card(`Line {i}`)
    ui.input(`text{i}`, "Text", d.text)
    ui.choice(`to{i}`, "Send to", { "Everyone", "Team" }, d.to)
    ui.key(`key{i}`, "Key", nil, "Press it in a match to send this line.")
    ui.button("Send now", function() send(i) end, "Sends it to the match chat.")
end

ui.card("Status")
ui.stat("status", "Last", "Nothing sent yet")

function send(i)
    local text = ui.get(`text{i}`)
    if text == "" then
        ui.set("status", `Line {i} is empty`)
        return
    end
    if not chat.ready() then
        ui.set("status", "Chat isn't available")
        return
    end
    local team = ui.get(`to{i}`) == "Team"
    local sent = if team then chat.team(text) else chat.say(text)
    if sent then
        ui.set("status", (if team then "To your team: " else "To everyone: ") .. text)
    else
        ui.set("status", "Not sent: wait a few seconds between lines")
    end
end

-- on_key(key) gets the setting's key ("key1".."key4"): the line's number
-- is its last character.
function on_key(key)
    local i = tonumber(string.match(key, "^key(%d+)$"))
    if i then send(i) end
end
