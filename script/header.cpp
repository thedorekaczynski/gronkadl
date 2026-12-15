#include "script/header.h"
#include <algorithm>
#include <cctype>

namespace gk::script {
namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace((unsigned char)s.front())) s.remove_prefix(1);
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.remove_suffix(1);
    return s;
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = (char)std::tolower((unsigned char)c);
    return out;
}

// A host name as DNS has it: labels of letters, digits and hyphens, dots
// between. No scheme, port, path, user or wildcard.
bool valid_host(std::string_view h) {
    if (h.empty() || h.size() > 253 || h.front() == '.' || h.back() == '.' || h.find('.') == std::string_view::npos)
        return false;
    size_t label = 0;
    for (char c : h) {
        if (c == '.') {
            if (!label) return false;
            label = 0;
            continue;
        }
        if (!(std::isalnum((unsigned char)c) || c == '-') || ++label > 63) return false;
    }
    return label > 0;
}

struct Kind { Perm perm; const char* name; bool takes_host; };
constexpr Kind kKinds[] = {
    {Perm::NetGet, "net.get", true},
    {Perm::DrawHud, "draw.hud", false},
    {Perm::Notify, "notify", false},
    {Perm::GamePlayers, "game.players", false},
    {Perm::Store, "store", false},
    {Perm::GameWorld, "game.world", false},
};

} // namespace

bool from_text(std::string_view text, Permission& out) {
    text = trim(text);
    const size_t sp = text.find_first_of(" \t");
    const std::string_view word = text.substr(0, sp);
    const std::string_view rest = sp == std::string_view::npos ? std::string_view{} : trim(text.substr(sp));
    for (const Kind& k : kKinds) {
        if (word != k.name) continue;
        if (k.takes_host) {
            const std::string host = lower(rest);
            if (!valid_host(host)) return false;
            out = {k.perm, host};
        } else {
            if (!rest.empty()) return false;
            out = {k.perm, {}};
        }
        return true;
    }
    return false;
}

std::string to_text(const Permission& p) {
    for (const Kind& k : kKinds)
        if (k.perm == p.kind) return k.takes_host ? std::string(k.name) + " " + p.arg : std::string(k.name);
    return "?";
}

std::string describe(const Permission& p) {
    switch (p.kind) {
    case Perm::NetGet: return "Read data from " + p.arg + " over HTTPS";
    case Perm::DrawHud: return "Draw panels on the game screen";
    case Perm::Notify: return "Show notifications";
    case Perm::GamePlayers: return "See who is in your match: names, Steam ids, heroes and stats, and your own";
    case Perm::Store: return "Keep its own data on this PC between sessions";
    case Perm::GameWorld: return "See where heroes, crates and Sinner's Sacrifices are, and where you are and look";
    }
    return "?";
}

bool Header::has(Perm p) const {
    return std::any_of(permissions.begin(), permissions.end(), [&](const Permission& x) { return x.kind == p; });
}

bool Header::allows_host(std::string_view host) const {
    const std::string h = lower(host);
    return std::any_of(permissions.begin(), permissions.end(),
                       [&](const Permission& x) { return x.kind == Perm::NetGet && x.arg == h; });
}

Header parse_header(std::string_view source, std::string_view file_name) {
    Header h;
    if (source.size() >= 3 && (unsigned char)source[0] == 0xEF && (unsigned char)source[1] == 0xBB &&
        (unsigned char)source[2] == 0xBF)
        source.remove_prefix(3);   // a UTF-8 byte order mark
    size_t at = 0;
    int line_no = 0;
    while (at < source.size()) {
        const size_t end = std::min(source.find('\n', at), source.size());
        const std::string_view line = trim(source.substr(at, end - at));
        at = end + 1;
        ++line_no;
        if (line.empty()) continue;
        if (line.substr(0, 2) != "--") break;   // the header is the leading comments
        if (line.substr(0, 3) != "--@") continue;
        const std::string_view body = line.substr(3);
        const size_t sp = body.find_first_of(" \t");
        const std::string_view key = body.substr(0, sp);
        const std::string_view value = sp == std::string_view::npos ? std::string_view{} : trim(body.substr(sp));
        if (key == "name") h.name = value;
        else if (key == "version") h.version = value;
        else if (key == "about") h.about = h.about.empty() ? std::string(value) : h.about + " " + std::string(value);
        else if (key == "permission") {
            Permission p;
            if (!from_text(value, p)) {
                h.error = "line " + std::to_string(line_no) + ": \"" + std::string(value) + "\" is not a permission";
                return h;
            }
            if (std::find(h.permissions.begin(), h.permissions.end(), p) == h.permissions.end())
                h.permissions.push_back(p);
        } else {
            h.error = "line " + std::to_string(line_no) + ": unknown header field --@" + std::string(key);
            return h;
        }
    }
    if (h.name.empty()) {
        // No name: the file's, without .lua.
        std::string_view stem = file_name;
        if (stem.size() > 4 && stem.substr(stem.size() - 4) == ".lua") stem.remove_suffix(4);
        h.name = stem;
    }
    if (h.name.size() > 48) h.name.resize(48);
    return h;
}

} // namespace gk::script
