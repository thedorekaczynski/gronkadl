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
#include "core/clock.h"
#include "core/log.h"
#include "game/chat.h"
#include "game/command.h"
#include "game/console.h"
#include "game/convars.h"
#include "game/world.h"
#include "platform/config.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <windows.h>
#include <cctype>
#include <cstdio>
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

void on_command(game::Command&) {
    const double t = now();
    if (t >= g_next_poll) {
        g_next_poll = t + kPoll;
        read_request();
    }
    if (g_lines.empty()) return;
    std::string line = std::move(g_lines.front());
    g_lines.pop_front();
    if (line == "!names") write_names();
    else if (line.rfind("!say ", 0) == 0 || line.rfind("!team ", 0) == 0) {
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
