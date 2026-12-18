// script/header.h - what a script says about itself, read from its first
// comment lines without running any of it:
//
//   --@name        Crypto prices
//   --@version     1.0
//   --@icon        coins
//   --@about       Bitcoin, Ethereum and Monero in USD, with a graph each.
//   --@permission  net.get api.coingecko.com
//   --@permission  draw.hud
//
// The header ends at the first line that isn't a comment. A permission is
// one of the kinds below; anything else makes the header unusable, so a
// typo can't quietly ask for less (or more) than the author meant.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gk::script {

enum class Perm : unsigned char {
    NetGet,       // net.get <host>: HTTPS GET to that one host
    DrawHud,      // draw.hud: panels on the game screen
    Notify,       // notify: the menu's notices
    GamePlayers,  // game.players: scoreboard, match phase, pause and winner
    Store,        // store: its own data, kept between sessions
    GameWorld,    // game.world: where heroes, crates and Sinner's Sacrifices are, and where you are and look
    GameAbilities, // game.abilities: each hero's abilities the client has, their cooldowns and numbers, and where the hero is
    ChatSend,     // chat.send: chat lines in the match, sent as you
    SteamName,    // steam.name: read and change your Steam display name
    GameStats,    // game.stats: each hero's stats (spirit power, resists, barrier...), items, and the spirit damage formula
};

struct Permission {
    Perm kind;
    std::string arg;   // net.get: the host, lower case; empty for the others
    bool operator==(const Permission&) const = default;
};

struct Header {
    std::string name, version, about;
    uint32_t icon = 0;                     // its icon in the menu (icon_code); 0 = the default
    std::vector<Permission> permissions;   // in the file's order, no repeats
    std::string error;                     // why the header is unusable; empty when it's fine
    bool ok() const { return error.empty(); }
    bool has(Perm p) const;
    bool allows_host(std::string_view host) const;   // net.get granted for exactly this host
};

Header parse_header(std::string_view source, std::string_view file_name);

// "net.get api.coingecko.com": what the file and the grants store say.
std::string to_text(const Permission& p);
bool from_text(std::string_view text, Permission& out);

// The permission in plain words, for the approval prompt: "Read data from
// api.coingecko.com over HTTPS".
std::string describe(const Permission& p);

// The icons a script may name (--@icon, a panel's `icon`): the glyph in the
// menu's icon font, or 0 for a name that isn't one. icon_names() lists them
// in a stable order, for errors and the docs.
uint32_t icon_code(std::string_view name);
const std::vector<std::string_view>& icon_names();

} // namespace gk::script
