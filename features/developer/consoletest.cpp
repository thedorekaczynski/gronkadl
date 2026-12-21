// features/developer/consoletest.cpp - the live test's console: runs console
// commands in the match as if typed there, and lists the console's names.
//
// From outside: lines in <config folder>\console.request (tools/live.ps1
// console). Each line is one console command, sent in order through
// game/console, one per command the game builds, so only in a match. A line
// `!names` writes the name of every convar the engine holds, development-only
// ones included, to <config folder>\convars.txt (the game's own `cvarlist`,
// sent as a line, lists the commands too, into its console). A line
// `!get <convar>` logs that convar's value as stored; `!say <text>` and
// `!team <text>` post a chat line through game/chat, as scripts do.
// `!ability <1-4>` presses that ability slot in the next command and
// `!fire <seconds>` holds the primary attack that long, written into the
// command as the keys would be, so the game's window needn't have the focus.
// `!heroes` logs each hero's player name, hero, team, health and distance.
// `!server <line>` runs the line on the server's console (game/console.h),
// for commands a player's console can't (bot_command). `!look <player>
// <seconds>` writes the command's angles onto that hero's chest
// (bot_command_target acts on the hero under the reticle).
#include "core/clock.h"
#include "core/log.h"
#include "game/angles.h"
#include "game/chat.h"
#include "game/command.h"
#include "game/console.h"
#include "game/convars.h"
#include "game/items.h"
#include "game/world.h"
#include "platform/config.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <windows.h>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

namespace gk::developer {
namespace {

constexpr double kPoll = .25;
constexpr size_t kRequestMax = 8192;

std::deque<std::string> g_lines;
double g_next_poll = 0;
int g_sent = 0, g_refused = 0;
Probe p_console{"Developer", "Console"};

void read_request() {
    const std::string path = std::string(config::folder()) + "\\console.request";
    HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    std::string text(kRequestMax, '\0');
    DWORD n = 0;
    ReadFile(h, text.data(), (DWORD)text.size(), &n, nullptr);
    CloseHandle(h);
    DeleteFileA(path.c_str());
    text.resize(n);
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        while (!line.empty() && std::isspace((unsigned char)line.back())) line.pop_back();
        size_t a = 0;
        while (a < line.size() && std::isspace((unsigned char)line[a])) ++a;
        if (a < line.size()) g_lines.push_back(line.substr(a));
    }
}

void write_names() {
    std::vector<std::string> names;
    const int n = game::convars::names(names);
    if (n < 0) {
        GK_INFO("[console] !names: the engine's convar list isn't readable");
        return;
    }
    const std::string path = std::string(config::folder()) + "\\convars.txt";
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "wb") || !f) {
        GK_INFO("[console] !names: can't write %s", path.c_str());
        return;
    }
    for (const std::string& s : names) fprintf(f, "%s\n", s.c_str());
    fclose(f);
    GK_INFO("[console] !names: %d convars written to convars.txt", n);
}

double g_fire_until = 0;
double g_look_until = 0;
std::string g_look_at;   // a player name

// `!look`: the command's angles on that hero's chest, so the server sees
// the reticle on it (bot_command_target).
void look(game::Command& c) {
    if (g_look_at.empty() || !c.has_eye) return;
    const game::World& w = game::world::for_command();
    for (int i = 0; i < w.heroes; ++i) {
        const game::Hero& h = w.hero[i];
        if (g_look_at != h.player || h.dormant) continue;
        const V3 at = h.has_body ? h.chest : h.origin + V3{0, 0, (h.maxs.z + h.mins.z) * .6f};
        game::Angles a;
        if (game::angles_to(c.eye, at, a)) c.set_angles(a.pitch, a.yaw);
        return;
    }
}

void on_command(game::Command& c) {
    const double t = now();
    if (t >= g_next_poll) {
        g_next_poll = t + kPoll;
        read_request();
    }
    // `!fire <seconds>` holds the primary attack in every command until then.
    if (t < g_fire_until) c.press_attack();
    if (t < g_look_until) look(c);
    if (g_lines.empty()) return;
    std::string line = std::move(g_lines.front());
    g_lines.pop_front();
    if (line == "!names") write_names();
    else if (line.rfind("!ability ", 0) == 0) {
        // A press of ability slot 1-4 in this command, as its key would: the
        // game's window needn't have the focus.
        const int slot = atoi(line.c_str() + 9);
        const bool ok = slot >= 1 && slot <= 4 && c.press_ability(slot - 1);
        GK_INFO("[console] ability %d %s", slot, ok ? "pressed" : "not pressed");
    } else if (line.rfind("!fire ", 0) == 0) {
        const double s = atof(line.c_str() + 6);
        g_fire_until = s > 0 && s < 30 ? t + s : 0;
        GK_INFO("[console] fire held for %.2f s", g_fire_until > 0 ? s : 0.0);
    }
    else if (line.rfind("!look ", 0) == 0) {
        // `!look <player name> <seconds>`
        const std::string rest = line.substr(6);
        const size_t sp = rest.rfind(' ');
        const double s = sp == std::string::npos ? 0 : atof(rest.c_str() + sp + 1);
        g_look_at = sp == std::string::npos ? "" : rest.substr(0, sp);
        g_look_until = s > 0 && s < 30 && !g_look_at.empty() ? t + s : 0;
        GK_INFO("[console] looking at \"%s\" for %.2f s", g_look_at.c_str(), g_look_until > 0 ? s : 0.0);
    } else if (line == "!heroes") {
        // Who is in the match, by the name console commands that take a
        // player (bot_command, kick) know them by.
        const game::World& w = game::world::for_command();
        for (int i = 0; i < w.heroes; ++i) {
            const game::Hero& h = w.hero[i];
            GK_INFO("[console] hero \"%s\" playing %s, team %d%s, %d/%d hp%s, at %.0f %.0f %.0f, %.0f u away",
                    h.player, h.name, h.team, h.handle == w.local.pawn ? " (you)" : h.enemy ? " (enemy)" : "",
                    h.health, h.max_health, h.dormant ? ", dormant" : "", h.origin.x, h.origin.y, h.origin.z,
                    w.local.valid ? distance(h.origin, w.local.origin) : -1.f);
            std::string held;
            for (int k = 0; k < h.items && k < game::Hero::kMaxItems; ++k) {
                const game::items::Item* it = game::items::by_id(h.item[k]);
                char id[16];
                snprintf(id, sizeof id, "%08X", h.item[k]);
                held += held.empty() ? "" : ", ";
                held += it ? it->name : id;
            }
            GK_INFO("[console]   items: %s", h.items < 0 ? "unread" : held.empty() ? "none" : held.c_str());
        }
        if (!w.heroes) GK_INFO("[console] no heroes");
        if (w.local.valid)
            GK_INFO("[console] you: team %d, %d hp, at %.0f %.0f %.0f", w.local.team, w.local.health, w.local.origin.x,
                    w.local.origin.y, w.local.origin.z);
    } else if (line.rfind("!say ", 0) == 0 || line.rfind("!team ", 0) == 0) {
        const bool team = line[1] == 't';
        const std::string text = line.substr(team ? 6 : 5);
        GK_INFO("[console] chat to %s %s: %s", team ? "the team" : "everyone",
                game::chat::post(team, text) ? "queued" : "not queued", text.c_str());
    } else if (line.rfind("!get ", 0) == 0) {
        uint64_t v = 0;
        const std::string name = line.substr(5);
        if (game::convars::raw(name.c_str(), v)) {
            float f;
            memcpy(&f, &v, sizeof f);
            GK_INFO("[console] %s = %d (int), %g (float), %016llX", name.c_str(), (int)(uint32_t)v, f,
                    (unsigned long long)v);
        } else GK_INFO("[console] %s: no such convar", name.c_str());
    } else if (line.rfind("!server ", 0) == 0) {
        const std::string rest = line.substr(8);
        if (game::console::post(rest, true)) {
            ++g_sent;
            GK_INFO("[console] sent to the server's console: %s", rest.c_str());
        } else {
            ++g_refused;
            GK_INFO("[console] not sent to the server: %s", rest.c_str());
        }
    } else if (game::console::post(line)) {
        ++g_sent;
        GK_INFO("[console] sent: %s", line.c_str());
    } else {
        ++g_refused;
        GK_INFO("[console] not sent (%s): %s", game::console::usable() ? "not one line, or the queue is full"
                                                                       : game::console::status(),
                line.c_str());
    }
    if (g_lines.empty()) GK_INFO("[console] done");
    p_console.set("%d sent, %d not sent", g_sent, g_refused);
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::late + 30);

} // namespace
} // namespace gk::developer
