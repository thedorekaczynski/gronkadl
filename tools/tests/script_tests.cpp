// script/: headers and permissions, addresses, the sandbox and its limits,
// the store, and the host end to end (approval, settings, errors, requests)
// on a scratch scripts folder, with the network faked.
#include "script/header.h"
#include "script/host.h"
#include "script/net.h"
#include "script/store.h"
#include "script/steam.h"
#include "script/vm.h"
#include "game/hits.h"
#include "game/items.h"
#include "game/stats.h"
#include "game/players.h"
#include "game/roster.h"
#include "game/survival.h"
#include "game/world.h"
#include "core/clock.h"
#include "lua.h"
#include "lualib.h"
#include "tools/scene.h"
#include "tools/tests/test.h"
#include "ui/icon_codes.generated.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace gk;
using namespace gk::test;
namespace fs = std::filesystem;

// ---- headers and permissions ----------------------------------------------------------------

GK_TEST(95, "script header: fields and permissions") {
    const char* src =
        "\xEF\xBB\xBF--@name   Crypto prices\n"
        "--@version 1.2\n"
        "--@about   Prices of\n"
        "--@about   three coins.\n"
        "-- a plain comment line is fine\n"
        "\n"
        "--@permission net.get API.CoinGecko.com\n"
        "--@permission draw.hud\n"
        "--@permission draw.hud\n"
        "local x = 1\n"
        "--@permission store\n";
    const script::Header h = script::parse_header(src, "crypto.lua");
    check(h.ok(), "it reads", "%s", h.error.c_str());
    check(h.name == "Crypto prices" && h.version == "1.2", "name and version", "%s / %s", h.name.c_str(), h.version.c_str());
    check(h.about == "Prices of three coins.", "about lines join", "%s", h.about.c_str());
    check(h.permissions.size() == 2, "a repeat is one permission; after code nothing counts", "%zu", h.permissions.size());
    check(h.allows_host("api.coingecko.com") && h.allows_host("API.COINGECKO.COM"), "the host, any case");
    check(!h.allows_host("coingecko.com") && !h.allows_host("evil.api.coingecko.com"), "only that exact host");
    check(h.has(script::Perm::DrawHud) && !h.has(script::Perm::Store), "store came after the header ended");

    const script::Header unnamed = script::parse_header("print(1)", "my-script.lua");
    check(unnamed.ok() && unnamed.name == "my-script", "no name: the file's", "%s", unnamed.name.c_str());

    check(!script::parse_header("--@permission net.get\n", "a.lua").ok(), "net.get without a host is refused");
    check(!script::parse_header("--@permission net.get *.example.com\n", "a.lua").ok(), "a wildcard host is refused");
    check(!script::parse_header("--@permission net.get https://example.com\n", "a.lua").ok(), "a URL is not a host");
    check(!script::parse_header("--@permission net.getx example.com\n", "a.lua").ok(), "a misspelt permission is refused");
    check(!script::parse_header("--@permission draw.hud extra\n", "a.lua").ok(), "a permission takes no extra words");
    check(!script::parse_header("--@permisson store\n", "a.lua").ok(), "an unknown field is refused, not ignored");
    const script::Header iconed = script::parse_header("--@icon radar\n", "a.lua");
    check(iconed.ok() && iconed.icon == script::icon_code("radar") && iconed.icon != 0, "an icon by name", "%s", iconed.error.c_str());
    check(!script::parse_header("--@icon rader\n", "a.lua").ok(), "a misspelt icon is refused");
    check(script::parse_header("--@name x\n", "a.lua").icon == 0, "no icon: the default");
    std::string missing;
    for (std::string_view n : script::icon_names()) {
        const uint32_t c = script::icon_code(n);
        if (std::find(std::begin(ui::kIconCodes), std::end(ui::kIconCodes), c) == std::end(ui::kIconCodes))
            missing += std::string(n) + " ";
    }
    check(!script::icon_names().empty() && missing.empty(), "every script icon is in the menu's icon font", "missing: %s",
          missing.c_str());

    script::Permission p;
    check(script::from_text("game.world", p) && p.kind == script::Perm::GameWorld && script::to_text(p) == "game.world",
          "game.world reads and writes back");
    check(script::from_text("net.get Example.ORG", p) && script::to_text(p) == "net.get example.org", "hosts are lower-cased");
    for (const char* t : {"net.get example.org", "draw.hud", "notify", "game.players", "store", "game.world", "game.abilities", "steam.name"}) {
        script::Permission q;
        check(script::from_text(t, q) && !script::describe(q).empty() && script::describe(q) != "?", t, "no plain words");
    }
}

GK_TEST(95, "script net: addresses") {
    std::string host, path, error;
    // Parsed before the check: its arguments may be evaluated in any order.
    const bool parsed = script::net::parse_url("https://API.coingecko.com/api/v3/x?y=1#frag", host, path, error);
    check(parsed && host == "api.coingecko.com" && path == "/api/v3/x?y=1",
          "host lower-cased, query kept, fragment dropped", "%s %s", host.c_str(), path.c_str());
    check(script::net::parse_url("https://example.org", host, path, error) && path == "/", "no path is /");
    check(script::net::parse_url("https://example.org:443/a", host, path, error) && host == "example.org", "port 443 is https's");
    check(script::net::parse_url("https://example.org?q=1", host, path, error) && path == "/?q=1", "a query alone");
    check(!script::net::parse_url("http://example.org/", host, path, error), "plain http is refused");
    check(!script::net::parse_url("https://example.org:8443/", host, path, error), "another port is refused");
    check(!script::net::parse_url("https://user:pw@example.org/", host, path, error), "credentials are refused");
    check(!script::net::parse_url("https://exa mple.org/", host, path, error), "a space in the host is refused");
    check(!script::net::parse_url("https://example.org/a b", host, path, error), "an unescaped space in the path is refused");
    check(!script::net::parse_url("https://../", host, path, error), "a malformed host is refused");
}

// ---- the sandbox ----------------------------------------------------------------------------------

namespace {
bool run(script::Vm& vm, const char* code, std::string& error) {
    error.clear();
    return vm.load(code, "=test", error);
}
} // namespace

GK_TEST(95, "script vm: the sandbox has no files, processes or debug, and its libraries are read-only") {
    script::Vm vm({16u << 20, .05, .5});
    vm.seal();
    std::string error;
    // Each chunk runs before the check that prints its error: a call's
    // arguments may be evaluated in any order.
    bool ok = run(vm, "assert(io == nil and os == nil and debug == nil and require == nil and loadstring == nil and dofile == nil)", error);
    check(ok, "io, os, debug, require, loadstring, dofile: none", "%s", error.c_str());
    check(!run(vm, "string.upper = nil", error), "a library can't be changed");
    check(!run(vm, "math.pi = 3", error), "nor a value in one");
    ok = run(vm, "x = 1; assert(x == 1)", error);
    check(ok, "its own globals are its own", "%s", error.c_str());
    ok = run(vm, "assert(string.format('%05.1f', 3.14159) == '003.1')", error);
    check(ok, "the string library works", "%s", error.c_str());
}

GK_TEST(95, "script vm: memory and time are capped") {
    {
        script::Vm vm({2u << 20, .5, 1});
        vm.seal();
        std::string error;
        const bool ok = run(vm, "local t = {} for i = 1, 1e7 do t[i] = string.rep('x', 64) .. i end", error);
        check(!ok && error.find("memory") != std::string::npos, "past the cap: an out-of-memory error", "%s", error.c_str());
        check(vm.memory() <= vm.memory_cap(), "and it never went over", "%zu of %zu", vm.memory(), vm.memory_cap());
        const bool after = run(vm, "y = 2", error);
        check(after, "the VM still works after", "%s", error.c_str());
        check(vm.memory() < vm.memory_cap() / 2, "with what the failed chunk built collected", "%zu", vm.memory());
    }
    {
        script::Vm vm({16u << 20, .02, .05});
        vm.seal();
        std::string error;
        const double t0 = now();
        const bool ok = run(vm, "while true do end", error);
        const double took = now() - t0;
        check(!ok && error.find("too long") != std::string::npos, "an endless loop is stopped", "%s", error.c_str());
        check(took < .5, "close to its budget", "%.3f s", took);
        check(run(vm, "function f() local n = 0 while true do n = n + 1 end end", error), "a function that would loop loads");
        const double t1 = now();
        const bool called = vm.call("f", error);
        const double call_took = now() - t1;
        check(!called && call_took < .3, "and a call to it is stopped at the call budget", "%s", error.c_str());
    }
}

// ---- the store ------------------------------------------------------------------------------------

GK_TEST(95, "script store: keyed values survive a reload, logs keep their order") {
    const fs::path dir = fs::path(folder()) / "store-test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::string error;
    {
        script::Store s(dir);
        // Each call before the check that prints its error: a call's
        // arguments may be evaluated in any order.
        bool ok = s.load(error);
        check(ok, "an empty folder is an empty store", "%s", error.c_str());
        ok = s.set("p:76561190000000001", {{"names", {"Jerry", "Jer"}}, {"matches", 3}}, error);
        check(ok, "a record is set", "%s", error.c_str());
        check(s.set("count", 7, error) && s.set("gone", "x", error), "two more");
        check(s.set("gone", nullptr, error) && !s.get("gone"), "null removes");
        check(!s.set("", 1, error), "an empty key is refused");
        ok = s.flush(error);
        check(ok, "it writes", "%s", error.c_str());
        check(!s.dirty() && exists((dir / "store.json").string()), "store.json is there");
        check(!exists((dir / "store.json.tmp").string()), "and no temporary file is left behind");
        for (int i = 0; i < 30; ++i) {
            ok = s.append("matches", {{"n", i}}, error);
            check(ok, "append", "%s", error.c_str());
        }
        check(!s.append("bad name!", 1, error), "a log name with odd characters is refused");
    }
    {
        script::Store s(dir);
        const bool ok = s.load(error);
        check(ok, "it reads back", "%s", error.c_str());
        const nlohmann::json* p = s.get("p:76561190000000001");
        check(p && (*p)["matches"] == 3 && (*p)["names"][1] == "Jer", "the record is as it was");
        check(s.get("count") && *s.get("count") == 7 && !s.get("gone"), "and the rest");
        check(s.keys().size() == 2, "two keys", "%zu", s.keys().size());
        std::vector<nlohmann::json> rows;
        const bool tailed = s.tail("matches", 5, rows, error);
        check(tailed && rows.size() == 5 && rows.front()["n"] == 25 && rows.back()["n"] == 29, "the newest five, oldest first",
              "%zu", rows.size());
        const bool none_yet = s.tail("never", 5, rows, error);
        check(none_yet && rows.empty(), "a log not written yet is empty");
    }
    {
        // A file that isn't JSON is left alone: nothing is written over it.
        std::string e2;
        script::write_atomic(dir / "store.json", "{not json", e2);
        script::Store s(dir);
        check(!s.load(error), "an unreadable store says so");
        check(!s.set("k", 1, error), "and refuses writes");
        check(slurp((dir / "store.json").string()) == "{not json", "the file is untouched");
    }
}

// ---- the host, end to end ----------------------------------------------------------------------------

namespace {

void write(const fs::path& p, const std::string& text) {
    std::string error;
    script::write_atomic(p, text, error);
}

std::shared_ptr<const script::View> view_of(const std::string& file) {
    std::vector<std::shared_ptr<const script::View>> list;
    script::views(list);
    for (const auto& v : list)
        if (v->file == file) return v;
    return nullptr;
}

// Steps the host through `seconds` on the clock, every 5 ms, moving the
// clock on (core/clock advance) rather than waiting for it.
void run_host(double seconds) {
    const double end = now() + seconds;
    while (now() < end) {
        script::step(now());
        advance(std::fmin(.005, std::fmax(0.0, end - now())));
    }
}

bool output_has(const script::View& v, const char* text) {
    for (const auto& l : v.output)
        if (l.find(text) != std::string::npos) return true;
    return false;
}

int g_requests = 0;
std::string g_last_path;
bool fake_net(const std::string& host, const std::string& path, int& status, std::string& body) {
    ++g_requests;
    g_last_path = path;
    if (host != "api.example.org") return false;
    status = 200;
    body = R"({"price": 45463.78, "list": [1, 2, 3]})";
    return true;
}

} // namespace

GK_TEST(96, "script host: turning on, settings, requests, errors") {
    const fs::path dir = fs::path(folder()) / "scripts-test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    script::net::fake(fake_net);

    write(dir / "plain.lua",
          "--@name Plain\n"
          "print(pcall(steam.set_name, ''))\n"
          "print(pcall(game.match))\n"
          "print(pcall(game.phase))\n"
          "ui.card('Things')\n"
          "local on = ui.toggle('on', 'Switch', true, 'help text')\n"
          "ui.slider('speed', 'Speed', 5, {min = 1, max = 10, step = 1, format = '%.0f u'})\n"
          "ui.choice('mode', 'Mode', {'Fast', 'Slow'}, 'Slow')\n"
          "ui.stat('ticks', 'Ticks', '0')\n"
          "local n = 0\n"
          "function on_tick() n = n + 1 ui.set('ticks', n) end\n"
          "print('loaded', on, ui.get('mode'), fmt.number(1234567.891, 2), fmt.compact(915123211430, 2), json.encode({1, 2, {a = true}}))\n"
          "print('date', time.date(nil, '%Y-%m-%d') == time.date(time.unix(), '%Y-%m-%d'), #time.date(nil, '%Y-%m-%d'),\n"
          "      time.date(0, '%Y') == '1970' or time.date(0, '%Y') == '1969')\n");
    write(dir / "asks.lua",
          "--@name Asks\n"
          "--@permission net.get api.example.org\n"
          "--@permission notify\n"
          "net.get('https://api.example.org/v1/price?c=usd', function(r)\n"
          "  local d = json.decode(r.body)\n"
          "  print('got', r.ok, r.status, d.price, #d.list)\n"
          "end)\n"
          "print(pcall(net.get, 'https://other.example.org/', function() end))\n"
          "print(pcall(hud.text, 0, 0, 'x'))\n");
    write(dir / "broken.lua", "--@name Broken\nfunction on_tick() error('boom') end\n");
    write(dir / "syntax.lua", "--@name Syntax\nlocal = 1\n");
    write(dir / "bad-header.lua", "--@name Bad\n--@permission teleport\n");

    script::start_manual(dir.string());
    run_host(.3);

    // Nothing runs until it is turned on: each is listed, none loaded.
    bool none = true;
    for (const char* f : {"plain.lua", "asks.lua", "broken.lua", "syntax.lua"}) {
        auto v = view_of(f);
        none &= v && v->state == script::State::Off && !v->on && !v->box && v->output.empty();
    }
    check(none, "every script is off until turned on, and none ran");
    for (const char* f : {"plain.lua", "broken.lua", "syntax.lua", "bad-header.lua"}) script::turn_on(f);
    run_host(.3);

    auto plain = view_of("plain.lua");
    check(plain && plain->state == script::State::Running && plain->on, "turned on, a script asking for nothing runs", "%s",
          plain ? plain->error.c_str() : "missing");
    if (plain) {
        check(output_has(*plain, "game.match needs a permission") && output_has(*plain, "game.phase needs a permission"),
              "match state needs the players permission");
        check(output_has(*plain, "--@permission steam.name"), "a name change needs permission");
        check(output_has(*plain, "loaded\ttrue\tSlow\t1,234,567.89\t915.12B\t[1,2,{\"a\":true}]"), "its top level ran with the API",
              "%s", plain->output.empty() ? "" : plain->output.back().c_str());
        check(output_has(*plain, "date\ttrue\t10\ttrue"), "time.date: nil is now, and the format is kept");
        check(plain->box && plain->box->widgets.size() == 5, "its page has what it declared",
              "%zu", plain->box ? plain->box->widgets.size() : 0);
    }
    auto asks = view_of("asks.lua");
    check(asks && asks->state == script::State::Off && asks->unapproved.size() == 2 && !asks->changed_permissions,
          "one that is off lists what turning it on would grant");
    check(g_requests == 0, "and nothing it would send went out");
    auto bad = view_of("bad-header.lua");
    check(bad && bad->state == script::State::Invalid && !bad->on && bad->error.find("teleport") != std::string::npos,
          "an unknown permission makes the header unusable, and it can't be turned on", "%s", bad ? bad->error.c_str() : "");
    auto syntax = view_of("syntax.lua");
    check(syntax && syntax->state == script::State::Failed && !syntax->error.empty(), "a syntax error fails the load");

    // Turned on: it runs with exactly what it asked.
    script::turn_on("asks.lua");
    run_host(1.3);
    asks = view_of("asks.lua");
    check(asks && asks->state == script::State::Running && asks->unapproved.empty(), "turned on, it runs", "%s",
          asks ? asks->error.c_str() : "");
    if (asks) {
        check(output_has(*asks, "got\ttrue\t200\t45463.78\t3"), "its request came back to its callback");
        check(output_has(*asks, "false") && output_has(*asks, "other.example.org isn't one of its hosts"),
              "a host it didn't ask for is refused");
        check(output_has(*asks, "needs a permission: add  --@permission draw.hud"), "a call it has no permission for says which");
    }
    check(g_requests == 1 && g_last_path == "/v1/price?c=usd", "exactly one request, to the path asked", "%d %s", g_requests,
          g_last_path.c_str());
    const std::string grants = slurp((dir / "grants.json").string());
    check(grants.find("net.get api.example.org") != std::string::npos && grants.find("\"on\": true") != std::string::npos,
          "it is saved on, with what it was granted", "%s", grants.c_str());

    // A changed file with a new permission stops and asks; the same set runs.
    write(dir / "asks.lua", "--@name Asks\n--@permission net.get api.example.org\n--@permission notify\nprint('v2')\n");
    run_host(1.3);
    asks = view_of("asks.lua");
    check(asks && asks->state == script::State::Running && output_has(*asks, "v2"), "a code change with the same set runs");
    write(dir / "asks.lua", "--@name Asks\n--@permission net.get api.example.org\n--@permission store\nprint('v3')\n");
    run_host(1.3);
    asks = view_of("asks.lua");
    check(asks && asks->state == script::State::Asking && asks->on && !asks->box && asks->changed_permissions &&
              asks->unapproved.size() == 1 && asks->unapproved[0].kind == script::Perm::Store,
          "a new permission stops it and asks, and only it is new");
    script::turn_on("asks.lua");
    run_host(.2);
    asks = view_of("asks.lua");
    check(asks && asks->state == script::State::Running && output_has(*asks, "v3"), "turned on again, it runs with it");

    // Off keeps what it was granted; forgotten, it asks from nothing.
    script::turn_off("asks.lua");
    run_host(.2);
    asks = view_of("asks.lua");
    check(asks && asks->state == script::State::Off && !asks->on && !asks->box && asks->unapproved.empty(),
          "turned off: not running, still granted");
    script::forget("asks.lua");
    run_host(.2);
    asks = view_of("asks.lua");
    check(asks && asks->state == script::State::Off && asks->unapproved.size() == 2 &&
              slurp((dir / "grants.json").string()).find("asks.lua") == std::string::npos,
          "forgotten: off, and nothing granted");

    // Three errors and it stops.
    run_host(.6);
    auto broken = view_of("broken.lua");
    check(broken && broken->state == script::State::Stopped && broken->errors == script::kMaxErrors &&
              broken->error.find("boom") != std::string::npos,
          "three errors and it stops, with the last one", "%s", broken ? broken->error.c_str() : "");

    // Settings: changed in the menu, saved, back after a reload.
    plain = view_of("plain.lua");
    if (plain && plain->box) {
        script::Widget* speed = plain->box->find("speed");
        check(speed && speed->var, "the slider is there");
        if (speed && speed->var) ((cfg::Float*)speed->var.get())->set(8);
        run_host(1.2);
        check(exists((dir / "data" / "plain" / "settings.json").string()), "its settings are saved in its data folder");
        script::reload("plain.lua");
        run_host(1.3);
        plain = view_of("plain.lua");
        script::Widget* again = plain && plain->box ? plain->box->find("speed") : nullptr;
        check(again && again->var && ((cfg::Float*)again->var.get())->get() == 8, "and come back after a reload");
        std::string ticks;
        {
            std::lock_guard lk(plain->box->mu);
            for (size_t i = 0; i < plain->box->widgets.size(); ++i)
                if (plain->box->widgets[i]->key == "ticks") ticks = plain->box->stats[i];
        }
        check(!ticks.empty() && ticks != "0", "on_tick ran and its readout moved", "%s", ticks.c_str());
    }

    // Removing a file removes the script.
    fs::remove(dir / "syntax.lua", ec);
    run_host(1.2);
    check(!view_of("syntax.lua"), "a deleted file's script is gone");

    script::step(now());
    script::net::fake(nullptr);
}

GK_TEST(96, "script host: only the scripts turned on run, across restarts") {
    const fs::path dir = fs::path(folder()) / "scripts-switch";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const char* body = "ui.card('Things')\nprint('loaded')\nfunction on_unload(why) print('unload ' .. why) end\n";
    write(dir / "one.lua", std::string("--@name One\n") + body);
    write(dir / "two.lua", std::string("--@name Two\n--@permission notify\n") + body);
    write(dir / "three.lua", std::string("--@name Three\n") + body);
    script::start_manual(dir.string());
    run_host(.3);
    auto state = [](const char* f) { auto v = view_of(f); return v ? v->state : script::State::Invalid; };
    script::turn_on("one.lua");
    script::turn_on("two.lua");
    run_host(.3);
    check(state("one.lua") == script::State::Running && state("two.lua") == script::State::Running &&
              state("three.lua") == script::State::Off,
          "the two turned on run, the third doesn't");
    auto three = view_of("three.lua");
    check(three && !output_has(*three, "loaded"), "and the third never loaded");

    // A restart: what was on comes back on, the rest stays off.
    script::start_manual(dir.string());
    run_host(.3);
    check(state("one.lua") == script::State::Running && state("two.lua") == script::State::Running &&
              state("three.lua") == script::State::Off,
          "after a restart, the same two run");

    script::turn_off("two.lua");
    run_host(.2);
    auto two = view_of("two.lua");
    check(two && two->state == script::State::Off && !two->on && !two->box && output_has(*two, "unload off"),
          "turned off: on_unload(\"off\"), nothing left drawing");
    script::turn_on("two.lua");
    run_host(.2);
    check(state("two.lua") == script::State::Running, "on again with what it was granted");

    script::turn_all_off();
    run_host(.3);
    bool all_off = true;
    for (const char* f : {"one.lua", "two.lua", "three.lua"}) {
        auto v = view_of(f);
        all_off &= v && v->state == script::State::Off && !v->on && !v->box;
    }
    check(all_off, "turn all off: none runs, none draws");
    script::start_manual(dir.string());
    run_host(.3);
    check(state("one.lua") == script::State::Off && state("two.lua") == script::State::Off,
          "and they stay off after a restart");
    script::step(now());
}

GK_TEST(96, "script host: game.players and the store from a script") {
    const fs::path dir = fs::path(folder()) / "scripts-test-2";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    static game::players::Snapshot snap;
    snap = {};
    snap.serial = 1;
    snap.count = 3;
    auto& me = snap.player[0];
    me.steam_id = 76561190000000007ull;
    strcpy(me.name, "nightowl");
    me.local = me.playing = me.connected = me.alive = true;
    me.team = 2;
    me.souls = 1200;
    auto& other = snap.player[1];
    other.steam_id = 76561190000000042ull;
    strcpy(other.name, "Jerry");
    other.playing = other.connected = true;
    other.team = 3;
    auto& bot = snap.player[2];
    strcpy(bot.name, "Bot Dynamo");
    bot.playing = true;
    game::players::fake(&snap);

    write(dir / "who.lua",
          "--@name Who\n--@permission game.players\n--@permission store\n"
          "local seen = store.get('seen') or 0\n"
          "for _, p in ipairs(game.players()) do\n"
          "  print(p.name, p.steam_id, p.bot, p.me)\n"
          "end\n"
          "print('me', game.me().steam_id, game.in_match())\n"
          "store.set('seen', seen + 1)\n"
          "store.append('log', {at = 1})\n"
          "print('seen', seen + 1, #store.tail('log', 10))\n");
    script::start_manual(dir.string());
    run_host(.2);
    script::turn_on("who.lua");
    run_host(.3);
    auto v = view_of("who.lua");
    check(v && v->state == script::State::Running, "it runs", "%s", v ? v->error.c_str() : "");
    if (v) {
        check(output_has(*v, "Jerry\t76561190000000042\tfalse\tfalse"), "a Steam id comes as an exact string");
        check(output_has(*v, "Bot Dynamo\t0\ttrue\tfalse"), "a bot is a bot");
        check(output_has(*v, "me\t76561190000000007\ttrue"), "and you are you");
        check(output_has(*v, "seen\t1\t1"), "the store works from Lua");
    }
    script::reload("who.lua");
    run_host(1.3);
    v = view_of("who.lua");
    check(v && output_has(*v, "seen\t2\t2"), "and keeps its data across a reload");

    // on_unload: called with why, and what it stores is kept.
    write(dir / "last.lua",
          "--@name Last\n--@permission store\n"
          "print('was', store.get('why'))\n"
          "function on_unload(why) store.set('why', why) end\n");
    run_host(1.3);
    script::turn_on("last.lua");
    run_host(.3);
    script::reload("last.lua");
    run_host(1.3);
    auto last = view_of("last.lua");
    check(last && output_has(*last, "was\treload"), "on_unload ran on reload and its store write was kept");
    fs::remove(dir / "last.lua", ec);
    run_host(1.3);
    std::string kept;
    script::read_file(dir / "data" / "last" / "store.json", kept, 1 << 20);
    check(kept.find("removed") != std::string::npos, "and on a removed file, with why = removed", "%s", kept.c_str());
    game::players::fake(nullptr);
    script::step(now());
}

GK_TEST(96, "script host: game.world, world markers and distances") {
    const fs::path dir = fs::path(folder()) / "scripts-test-3";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);

    static game::World w;
    w = {};
    w.time = now();
    w.in_match = true;
    w.local.valid = true;
    w.local.team = 2;
    w.local.health = w.local.max_health = 700;
    w.local.origin = {0, 0, 0};
    w.local.yaw = 90;
    strcpy(w.local.hero, "Haze");
    w.heroes = 1;
    game::Hero& h = w.hero[0];
    strcpy(h.name, "Abrams");
    strcpy(h.player, "Jerry");
    h.team = 3;
    h.enemy = h.alive = true;
    h.origin = {1000, 0, 0};
    h.mins = {-16, -16, 0};
    h.maxs = {16, 16, 80};
    h.health = 500;
    h.max_health = 1000;
    auto unit = [&](game::UnitKind k, V3 at, uint8_t variant, bool alive, bool dormant, int state) {
        game::Unit& u = w.unit[w.units++];
        u = {};
        u.kind = k;
        u.origin = at;
        u.variant = variant;
        u.alive = alive;
        u.dormant = dormant;
        u.health = alive ? 1 : 0;
        u.max_health = 1;
        u.state = state;
        u.souls_per_hit = k == game::UnitKind::Sinner ? 22 : 0;
    };
    unit(game::UnitKind::Trooper, {50, 50, 0}, 0, true, false, -1);
    unit(game::UnitKind::Crate, {393.7f, 0, 0}, game::roster::kPlain, true, false, -1);     // 10 m
    unit(game::UnitKind::Crate, {0, 196.85f, 0}, game::roster::kHideout, false, false, -1);  // 5 m, broken
    unit(game::UnitKind::Sinner, {-3937, 0, 0}, game::roster::kPlain, true, true, 1);       // 100 m, out of view
    game::world::publish(w);

    write(dir / "radar.lua",
          "--@name Radar\n--@permission game.world\n--@permission draw.hud\n"
          "function on_draw()\n"
          "  local wd = game.world()\n"
          "  if not wd then print('no world') return end\n"
          "  print('me', wd.me.hero, wd.me.team, wd.me.yaw)\n"
          "  print('heroes', #wd.heroes, wd.heroes[1].name, wd.heroes[1].player, wd.heroes[1].enemy, wd.heroes[1].health)\n"
          "  print('crates', #wd.crates, wd.crates[1].kind, wd.crates[1].alive, wd.crates[2].kind, wd.crates[2].alive)\n"
          "  local s = wd.sinners[1]\n"
          "  print('sinner', #wd.sinners, s.alive, s.dormant, s.state, s.souls_per_hit, s.hideout)\n"
          "  print('dist', fmt.distance(wd.crates[1].x), fmt.distance(196.85), fmt.distance(-3937), fmt.distance(48583))\n"
          "  local v = game.view()\n"
          "  print('view', v.x, v.y, v.yaw, wd.heroes[1].height, wd.crates[1].height)\n"
          "  print('measure', hud.text_width('') == 0, hud.text_width('abcd', 'title') > hud.text_width('abcd', 'small'),\n"
          "        hud.font_height('display') > hud.font_height('caption'))\n"
          "  for _, c in ipairs(wd.crates) do hud.marker(c.x, c.y, c.z, {text = c.kind, shape = 'diamond', distance = true}) end\n"
          "  print(pcall(hud.marker, 0/0, 0, 0))\n"
          "  error('done')\n"
          "end\n");
    script::start_manual(dir.string());
    run_host(.2);
    script::turn_on("radar.lua");
    run_host(.4);
    auto v = view_of("radar.lua");
    check(v != nullptr, "the script is there");
    if (!v) return;
    check(output_has(*v, "me\tHaze\t2\t90"), "you: hero, team, yaw");
    check(output_has(*v, "heroes\t1\tAbrams\tJerry\ttrue\t500"), "the other heroes");
    check(output_has(*v, "crates\t2\tcrate\ttrue\thideout\tfalse"), "the crates, troopers left out, a broken one marked");
    check(output_has(*v, "sinner\t1\ttrue\ttrue\t1\t22\tfalse"), "Sinner's Sacrifice: alive, out of view, its state and souls");
    check(output_has(*v, "dist\t10 m\t5.0 m\t100 m\t1,234 m"), "distances in metres: a decimal under 10, 9.99998 is 10");
    check(output_has(*v, "not a position"), "a marker needs a real position");
    check(output_has(*v, "view\t0\t0\t90\t80\tnil"), "game.view, and a height only where bounds were read");
    check(output_has(*v, "measure\ttrue\ttrue\ttrue"), "text measures, estimated before the first frame");
    std::shared_ptr<const script::Frame> frame;
    if (v->box) {
        std::lock_guard lk(v->box->mu);
        frame = v->box->frame;
    }
    // The error after the markers ends the call: its frame isn't published.
    check(!frame || frame->markers.empty(), "a frame whose call failed is not shown");

    write(dir / "radar.lua",
          "--@name Radar\n--@permission game.world\n--@permission draw.hud\n"
          "function on_draw()\n"
          "  local wd = game.world()\n"
          "  for _, c in ipairs(wd.crates) do hud.marker(c.x, c.y, c.z, {text = c.kind, shape = 'ring', distance = true, lift = 52}) end\n"
          "end\n");
    run_host(1.3);
    v = view_of("radar.lua");
    if (v && v->box) {
        std::lock_guard lk(v->box->mu);
        frame = v->box->frame;
    }
    check(frame && frame->markers.size() == 2 && frame->markers[0].shape == script::Marker::Ring && frame->markers[0].distance,
          "a frame carries its markers", "%zu", frame ? frame->markers.size() : 0);
    if (frame && frame->markers.size() == 2) {
        check(frame->text(frame->markers[1].str, frame->markers[1].str_len) == "hideout", "with their text");
        check(frame->markers[0].lift == 52 && frame->markers[0].at.z == 0,
              "a lifted marker keeps its point (the distance is to it)", "%g %g", frame->markers[0].lift, frame->markers[0].at.z);
    }

    write(dir / "nope.lua", "--@name Nope\nprint(pcall(game.world))\n");
    run_host(1.3);
    script::turn_on("nope.lua");
    run_host(.2);
    auto nope = view_of("nope.lua");
    check(nope && output_has(*nope, "--@permission game.world"), "game.world needs its permission");

    game::World empty;
    game::world::publish(empty);
    script::step(now());
}

// Every script that ships, run against a made-up match and CoinGecko: each
// one loads, runs its callbacks for a few seconds and draws, with no error.
// A script that runs every frame makes garbage every frame; the collector
// must keep up, so its memory saws up and down around a level instead of
// climbing for as long as the match lasts.
GK_TEST(98, "script host: a shipped script's memory levels off in a match") {
    const fs::path src = fs::path(GK_SOURCE_DIR) / "scripts";
    const fs::path dir = fs::path(folder()) / "scripts-memory";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const char* kFiles[] = {"met-before.lua", "world-radar.lua", "session.lua"};
    for (const char* f : kFiles) fs::copy_file(src / f, dir / f, ec);

    static game::players::Snapshot snap;
    scene::players(snap);
    game::players::fake(&snap);
    static game::World w;
    scene::build(w);
    scene::props(w);
    w.time = now();
    game::world::publish(w);

    script::start_manual(dir.string());
    run_host(.2);
    for (const char* f : kFiles) script::turn_on(f);
    constexpr int kSeconds = 16;
    size_t mem[std::size(kFiles)][kSeconds]{};
    for (int s = 0; s < kSeconds; ++s) {
        run_host(1);
        for (size_t i = 0; i < std::size(kFiles); ++i)
            if (auto v = view_of(kFiles[i])) mem[i][s] = v->memory;
    }
    for (size_t i = 0; i < std::size(kFiles); ++i) {
        // After a few seconds to settle: no second is far above the lowest,
        // and the last stretch is no higher than the one before it.
        size_t low = SIZE_MAX, early = 0, late = 0;
        for (int s = 3; s < kSeconds; ++s) low = std::min(low, mem[i][s]);
        for (int s = 3; s < 9; ++s) early = std::max(early, mem[i][s]);
        for (int s = 10; s < kSeconds; ++s) late = std::max(late, mem[i][s]);
        std::string trace;
        for (int s = 0; s < kSeconds; ++s) trace += std::to_string(mem[i][s] >> 10) + " ";
        check(low > 0 && low != SIZE_MAX && std::max(early, late) <= low + low * 3 / 10 && late <= early + (32 << 10),
              kFiles[i], "KB a second: %s", trace.c_str());
    }
    game::players::fake(nullptr);
    game::World empty;
    game::world::publish(empty);
    run_host(.5);
    script::step(now());
}

GK_TEST(97, "script host: every shipped script runs without an error") {
    const fs::path src = fs::path(GK_SOURCE_DIR) / "scripts";
    const fs::path dir = fs::path(folder()) / "scripts-shipped";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    std::vector<std::string> files;
    for (const auto& e : fs::directory_iterator(src, ec))
        if (e.path().extension() == ".lua") {
            fs::copy_file(e.path(), dir / e.path().filename(), ec);
            files.push_back(e.path().filename().string());
        }
    check(files.size() >= 6, "the shipped scripts are there", "%zu", files.size());

    static game::players::Snapshot snap;
    scene::players(snap);
    game::players::fake(&snap);
    static game::World w;
    scene::build(w);
    scene::props(w);
    static game::properties::Snapshot values;
    scene::abilities(w, values);
    scene::as_haze(w, values);
    game::properties::publish(values);
    w.time = now();
    game::world::publish(w);
    script::net::fake(scene::coingecko);
    // The made-up heroes have no entities to read saves from: none held.
    game::fake_saves(&game::kNoSaves);

    script::start_manual(dir.string());
    run_host(.2);
    for (const std::string& f : files) script::turn_on(f);
    // Long enough for every periodic path: soul-lead samples each 5 s, and
    // crypto's four requests go out one a second.
    run_host(6.5);

    // Every script still running, with nothing reported: no error, and no
    // on_unload error line in its output.
    auto healthy = [&](const char* phase) {
        for (const std::string& f : files) {
            auto v = view_of(f);
            if (!v) { check(false, f.c_str(), "not found"); continue; }
            bool unload_error = false;
            for (const auto& l : v->output) unload_error |= l.find("on_unload:") != std::string::npos;
            check(v->state == script::State::Running && v->errors == 0 && !unload_error, (f + ", " + phase).c_str(),
                  "state %d, %d errors: %s", (int)v->state, v->errors, v->error.c_str());
        }
    };
    healthy("in a match");
    // What each one costs the script thread, and what it holds.
    for (const std::string& f : files)
        if (auto v = view_of(f))
            printf("      %-20s %6.3f ms a second, %5zu KB\n", f.c_str(), v->cost_ms, (size_t)(v->memory >> 10));
    for (const std::string& f : files) {
        auto v = view_of(f);
        if (!v) continue;
        std::shared_ptr<const script::Frame> frame;
        if (v->box) {
            std::lock_guard lk(v->box->mu);
            frame = v->box->frame;
        }
        if (v->header.has(script::Perm::DrawHud))
            check(frame && (!frame->panels.empty() || !frame->markers.empty() || !frame->rings.empty()),
                  (f + " draws").c_str());
        if (!v->output.empty()) printf("      %s: %s\n", f.c_str(), v->output.back().c_str());
    }
    auto crypto = view_of("crypto.lua");
    if (crypto && crypto->box) {
        std::lock_guard lk(crypto->box->mu);
        const auto& fr = crypto->box->frame;
        size_t graphs = 0;
        if (fr)
            for (const auto& op : fr->ops) graphs += op.kind == script::Op::Graph;
        check(graphs >= 3, "crypto: a graph per coin, from the made-up CoinGecko", "%zu", graphs);
    }
    auto radar = view_of("world-radar.lua");
    if (radar && radar->box) {
        std::lock_guard lk(radar->box->mu);
        const auto& fr = radar->box->frame;
        check(fr && !fr->markers.empty(), "world-radar: marks in the world", "%zu", fr ? fr->markers.size() : 0);
    }
    auto dynamo = view_of("dynamo-ult.lua");
    if (dynamo && dynamo->box) {
        std::lock_guard lk(dynamo->box->mu);
        const auto& fr = dynamo->box->frame;
        const bool one = fr && fr->rings.size() == 1;
        check(one && std::fabs(fr->rings[0].radius - 9 * game::properties::kUnitsPerMetre) < .01f &&
                  fr->rings[0].at.x == 640 && fr->text(fr->rings[0].str, fr->rings[0].str_len).find("9.0 m") == 0,
              "dynamo-ult: a ring at Singularity's radius now around the Dynamo", "%zu rings",
              fr ? fr->rings.size() : 0);
    }
    // 505 x (1 - 10 %) = 454.5 kills the enemy Haze's 430 HP with the 10 HP
    // margin; Abrams' 1390 HP doesn't fall, the dormant Vyper isn't counted.
    auto dagger = view_of("lethal-dagger.lua");
    check(dagger && dagger->box, "lethal-dagger ships, and runs");
    if (dagger && dagger->box) {
        std::lock_guard lk(dagger->box->mu);
        const auto& fr = dagger->box->frame;
        const bool one = fr && fr->markers.size() == 1;
        check(one && fr->markers[0].has_icon && fr->markers[0].at.x == 520,
              "lethal-dagger: Sleep Dagger's icon over the one enemy it kills", "%zu marks",
              fr ? fr->markers.size() : 0);
    }
    // The same damage, with Cheat Death ready on everyone: nobody dies to it.
    static constexpr game::Saves cheat_death{0, 0, 1, 0, 0};
    game::fake_saves(&cheat_death);
    run_host(.5);
    if (dagger && dagger->box) {
        std::lock_guard lk(dagger->box->mu);
        const auto& fr = dagger->box->frame;
        check(fr && fr->markers.empty(), "lethal-dagger: no icon over an enemy whose Cheat Death is ready", "%zu marks",
              fr ? fr->markers.size() : 0);
    }
    game::fake_saves(&game::kNoSaves);

    // Reloaded mid-match: on_unload("reload"), then picked up again.
    for (const std::string& f : files) script::reload(f);
    run_host(2.5);
    healthy("after a reload mid-match");

    // The match over: each one's end-of-match path.
    game::players::fake(nullptr);
    game::World empty;
    game::world::publish(empty);
    run_host(2.5);
    healthy("after the match");
    std::vector<nlohmann::json> rows;
    std::string error;
    script::Store met(dir / "data" / "met-before");
    // Each call before the check that prints what it wrote.
    const bool loaded = met.load(error);
    check(loaded && met.get("p:76561190000000002"), "met-before recorded the players", "%s", error.c_str());
    const bool tailed = met.tail("matches", 5, rows, error);
    check(tailed && rows.size() == 1, "and logged the match once, through the reload", "%zu", rows.size());

    script::net::fake(nullptr);
    game::fake_saves(nullptr);
    values = {};
    game::properties::publish(values);
    script::step(now());
}

GK_TEST(99, "script host: game.abilities and rings on the ground") {
    const fs::path dir = fs::path(folder()) / "scripts-abilities";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    static game::World w;
    scene::build(w);
    static game::properties::Snapshot values;
    scene::abilities(w, values);
    game::properties::publish(values);
    w.time = now();
    game::world::publish(w);

    write(dir / "abilities.lua",
          "--@name Abilities\n--@permission game.abilities\n--@permission draw.hud\n"
          "function on_draw()\n"
          "  local hs = game.abilities()\n"
          "  for _, h in ipairs(hs) do\n"
          "    if h.hero == 'Dynamo' then\n"
          "      local u = h.abilities[4]\n"
          "      local r = u.values.VacuumRadius\n"
          "      print('ult', h.enemy, h.me, u.slot, u.id, u.name, u.ready, u.cooldown)\n"
          "      print('radius', string.format('%.2f %.2f', r.value, r.base), r.source, r.current)\n"
          "      print('channel', u.values.AbilityChannelTime.source, u.values.AbilityChannelTime.current)\n"
          "      print('second', h.abilities[2].ready, string.format('%.0f', h.abilities[2].cooldown), h.abilities[2].values)\n"
          "      hud.ring(h.x, h.y, h.z, r.value, { text = 'pull', fill = 0.1, width = 3 })\n"
          "    elseif h.hero == 'Haze' then\n"
          "      print('haze', h.enemy, h.abilities[1].name, h.abilities[1].values)\n"
          "    elseif h.hero == 'Abrams' then\n"
          "      print('abrams', h.abilities[4].locked, h.abilities[4].ready)\n"
          "    end\n"
          "  end\n"
          "  print(pcall(hud.ring, 0, 0, 0, 0))\n"
          "  print(pcall(hud.ring, 0, 0, 0/0, 50))\n"
          "end\n");
    script::start_manual(dir.string());
    run_host(.2);
    script::turn_on("abilities.lua");
    run_host(.4);
    auto v = view_of("abilities.lua");
    check(v != nullptr, "the script is there");
    if (!v) return;
    check(output_has(*v, "ult\tfalse\tfalse\t4\tcitadel_ability_self_vacuum\tSingularity\ttrue\t0"),
          "the ally's ultimate: its slot, id, name, ready");
    check(output_has(*v, "radius\t354.33 275.59\tformula\ttrue"),
          "a number now and its base, from where: another player's ultimate has no entity, the formula's");
    check(output_has(*v, "channel\tbase\tfalse"), "a number with no view is the base, and says so");
    check(output_has(*v, "second\tfalse\t15\tnil"), "a slot cooling down; no values where there is no entity");
    check(output_has(*v, "haze\ttrue\tSleep Dagger\tnil"), "another hero's slot from the kit, no values");
    check(output_has(*v, "abrams\ttrue\tfalse"), "an ultimate not trained yet isn't ready");
    check(output_has(*v, "a radius from 0 to 20000 units") && output_has(*v, "hud.ring: not a position"),
          "a ring needs a radius and a real position");
    std::shared_ptr<const script::Frame> frame;
    if (v->box) {
        std::lock_guard lk(v->box->mu);
        frame = v->box->frame;
    }
    check(frame && frame->rings.size() == 1 && frame->rings[0].width == 3 && std::fabs(frame->rings[0].fill - .1f) < 1e-6f &&
              frame->text(frame->rings[0].str, frame->rings[0].str_len) == "pull",
          "the frame carries the ring", "%zu", frame ? frame->rings.size() : 0);

    write(dir / "nope.lua", "--@name Nope\nprint(pcall(game.abilities))\n");
    run_host(1.3);
    script::turn_on("nope.lua");
    run_host(.2);
    auto nope = view_of("nope.lua");
    check(nope && output_has(*nope, "--@permission game.abilities"), "game.abilities needs its permission");

    values = {};
    game::properties::publish(values);
    game::World empty;
    game::world::publish(empty);
    script::step(now());
}

GK_TEST(99, "script host: a button's key runs the button, and is kept") {
    const fs::path dir = fs::path(folder()) / "scripts-button-key";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    write(dir / "button.lua",
          "--@name Button\nlocal n = 0\n"
          "ui.button('Ping', function() n = n + 1; print('ping', n) end)\n"
          "ui.button('Ping', function() print('second') end)\n");
    script::start_manual(dir.string());
    run_host(.2);
    script::turn_on("button.lua");
    run_host(.3);
    auto v = view_of("button.lua");
    check(v && v->box, "the script is there");
    if (!v || !v->box) return;
    int at = -1, second = -1;
    for (size_t i = 0; i < v->box->widgets.size(); ++i)
        if (v->box->widgets[i]->kind == script::Widget::Button) (at < 0 ? at : second) = (int)i;
    check(at >= 0 && v->box->widgets[(size_t)at]->var && v->box->widgets[(size_t)at]->key == "button:Ping" &&
              second >= 0 && v->box->widgets[(size_t)second]->key == "button:Ping#2",
          "each button has a key setting of its own, two of one name apart");
    if (at < 0) return;
    static_cast<cfg::Key&>(*v->box->widgets[(size_t)at]->var).set(VK_F8);
    script::press(v->box, at);
    run_host(.3);
    v = view_of("button.lua");
    check(v && output_has(*v, "ping\t1") && !output_has(*v, "second"), "its key runs that button's function");

    script::reload("button.lua");
    run_host(.6);
    v = view_of("button.lua");
    const script::Widget* w = v && v->box && at < (int)v->box->widgets.size() ? v->box->widgets[(size_t)at].get() : nullptr;
    check(w && w->var && static_cast<const cfg::Key&>(*w->var).get() == VK_F8, "kept with the script's settings");
    script::turn_off("button.lua");
    run_host(.2);
}

GK_TEST(99, "script host: game.stats, items, the spirit damage formula and icon marks") {
    const fs::path dir = fs::path(folder()) / "scripts-stats";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    static game::World w;
    scene::build(w);
    static game::properties::Snapshot values;
    scene::abilities(w, values);
    scene::as_haze(w, values);
    game::properties::publish(values);
    w.time = now();
    game::world::publish(w);

    write(dir / "stats.lua",
          "--@name Stats\n--@permission game.world\n--@permission game.stats\n--@permission draw.hud\n"
          "function on_draw()\n"
          "  local wd = game.world()\n"
          "  print('me', wd.me.stats.spirit_power, wd.me.stats.spirit_damage, wd.me.stats.barrier, #wd.me.items)\n"
          "  for _, h in ipairs(wd.heroes) do\n"
          "    if h.name == 'Haze' and h.enemy then\n"
          "      local hit = game.spirit_hit(100, h)\n"
          "      print('haze', h.stats.spirit_resist, #h.items, h.items[1].id, h.items[1].name, h.items[1].active)\n"
          "      print('hit', string.format('%.1f %.1f', hit.dealt, hit.to_health), hit.kills)\n"
          "      print('caster', string.format('%.1f', game.spirit_hit(100, h, { stats = { spirit_damage = 50 } }).dealt))\n"
          "      print('unknown', game.spirit_hit(100, h, {}))\n"
          "      hud.marker(h.x, h.y, h.z, { icon = 'ability_sleep_dagger' })\n"
          "      hud.marker(h.x, h.y, h.z, { icon = 'upgrade_target_stun', size = 9 })\n"
          "      hud.marker(h.x, h.y, h.z, { icon = 'Haze' })\n"
          "    elseif h.name == 'Abrams' then\n"
          "      local hit = game.spirit_hit(100, h)\n"
          "      local owns = false\n"
          "      for _, item in ipairs(h.items) do\n"
          "        if item.id == 'upgrade_tech_purge' then owns = true; assert(item.broker_tier == nil) end\n"
          "        if item.broker_tier then print('broker', item.name, item.broker_tier, item.cost) end\n"
          "      end\n"
          "      local t = h.spirit_taken\n"
          "      if t and hit then print('taken', h.health, hit.source, string.format('%.3f %.1f %d %d', t.multiplier,\n"
          "        hit.to_health, t.hits, t.agree))\n"
          "      elseif hit then print('taken', h.health, hit.source) end\n"
          "      if not hit then\n"
          "        if h.stats.barrier == nil then print('missing barrier', hit)\n"
          "        else print('defense', owns, #h.items, 'unknown') end\n"
          "        return\n"
          "      end\n"
          "      print('defense', owns, #h.items, hit.spirit_resist, hit.barrier, hit.absorbed, hit.to_health)\n"
          "      print('abrams', string.format('%.1f %.1f', hit.dealt, hit.to_health), hit.kills, h.stats.barrier)\n"
          "    end\n"
          "  end\n"
          "  print(pcall(hud.marker, 0, 0, 0, { icon = 'no_such_thing' }))\n"
          "end\n");
    script::start_manual(dir.string());
    run_host(.2);
    script::turn_on("stats.lua");
    run_host(.4);
    auto v = view_of("stats.lua");
    check(v != nullptr, "the script is there");
    if (!v) return;
    check(output_has(*v, "me\t200\t0\t0\t0"), "your stats from the calculator, your barrier, your items (none)");
    check(output_has(*v, "haze\t10\t2\tupgrade_target_stun\tKnockdown\ttrue"),
          "an enemy's spirit resist, and the shop items it holds by game and shop name");
    check(output_has(*v, "hit\t90.0 90.0\tfalse"), "100 spirit damage less 10 % resist: 90, short of 430 HP");
    check(output_has(*v, "caster\t135.0"), "a caster with +50 % spirit damage: 150 less 10 %");
    check(output_has(*v, "unknown\tnil"), "a caster with no stats: nil, not a guess");
    check(output_has(*v, "abrams\t75.0 25.0\tfalse\t50"), "25 % resist, then a 50 barrier takes its share first");
    check(output_has(*v, "no ability, item or hero is named \"no_such_thing\""), "an icon must name something");
    std::shared_ptr<const script::Frame> frame;
    if (v->box) {
        std::lock_guard lk(v->box->mu);
        frame = v->box->frame;
    }
    check(frame && frame->markers.size() == 3 && frame->markers[0].has_icon && !frame->markers[0].picture &&
              frame->markers[0].size == 12 && frame->markers[1].picture && frame->markers[1].size == 9 &&
              frame->markers[2].picture,
          "icon marks: an ability's glyph at 12, an item's and a hero's pictures", "%zu",
          frame ? frame->markers.size() : 0);

    // Model inventory snapshots before purchase, while owned and after
    // sale. The shop event does not tell us the effective resistance.
    // Stat samples below are synthetic and change independently of ownership.
    auto* enemy = std::find_if(w.hero, w.hero + w.heroes, [](const game::Hero& h) {
        return h.enemy && !strcmp(h.name, "Abrams");
    });
    const auto* armor = game::items::by_name("upgrade_tech_purge");
    const auto* burn = game::items::by_name("upgrade_spirit_burn");
    float bonus = 0, threshold = 0, conditional = 0;
    int k = 0;
    while (k < game::stats::kForScriptsCount && strcmp(game::stats::kForScripts[k].key, "spirit_resist")) ++k;
    auto* stats = std::find_if(values.hero, values.hero + values.heroes, [&](const auto& h) {
        return enemy != w.hero + w.heroes && h.pawn == enemy->handle;
    });
    const bool ready = stats != values.hero + values.heroes && k < game::stats::kForScriptsCount &&
                       armor && armor->sold && burn && burn->sold &&
                       game::items::property(*armor, "TechResist", bonus) && bonus == 30 &&
                       game::items::property(*armor, "HealthThreshold", threshold) && threshold == 50 &&
                       game::items::property(*armor, "TechResistBelowThreshold", conditional) && conditional == 15;
    check(ready, "Spirit Resilience and the same enemy are present");
    if (ready) {
        auto publish = [&](const char* output, const char* label) {
            values.time = w.time = now();
            game::properties::publish(values);
            game::world::publish(w);
            run_host(.25);
            auto view = view_of("stats.lua");
            check(view && output_has(*view, output), label);
        };
        enemy->items = 0;
        stats->value[k] = 0;
        stats->barrier = 20;
        publish("defense\tfalse\t0\t0\t20\t20\t80", "before purchase, barrier applied once");
        if (const auto* offer = game::items::by_name("upgrade_icicle_rounds")) {
            enemy->item[enemy->items++] = offer->id;
            publish("broker\tIcicle Rounds\t1\t0", "the Broker tier, localized name and actual price");
            enemy->items = 0;
        }
        enemy->item[enemy->items++] = armor->id;
        stats->known &= ~(1u << k);
        publish("defense\ttrue\t1\tunknown", "purchase alone cannot supply missing resistance");
        stats->known |= 1u << k;
        stats->value[k] = bonus;
        publish("defense\ttrue\t1\t30\t20\t20\t50", "after purchase, use the reported resistance");
        enemy->item[enemy->items++] = burn->id;
        publish("defense\ttrue\t2\t30\t20\t20\t50", "buying Spirit Burn preserves Spirit Resilience");
        const int hp = enemy->health;
        enemy->health = enemy->max_health / 4;
        // Do not add the conditional bonus to the reported value again.
        stats->value[k] = 39;
        publish("defense\ttrue\t2\t39\t20\t20\t41", "low health, same inventory, supplied total used once");
        enemy->health = hp;
        stats->value[k] = bonus;
        publish("defense\ttrue\t2\t30\t20\t20\t50", "health recovers without selling either item");
        stats->has_barrier = false;
        publish("missing barrier\tnil", "a missing barrier is not treated as zero");
        stats->has_barrier = true;
        enemy->item[0] = burn->id;
        enemy->item[1] = 0;
        enemy->items = 1;
        stats->value[k] = 0;
        publish("defense\tfalse\t1\t0\t20\t20\t80", "after selling Spirit Resilience, Spirit Burn and the barrier remain");

        // Your own spirit hit, as the server reported it in a recorded
        // match: Spirit Resilience held, the target at 51 % health.
        enemy->item[0] = armor->id;
        enemy->item[1] = burn->id;
        enemy->items = 2;
        stats->value[k] = bonus;
        game::hits::clear();
        game::hits::Hit hit;
        hit.time = now();
        hit.victim = game::hits::index_of(enemy->handle);
        hit.attacker = game::hits::index_of(w.local.pawn);
        hit.type = 2;
        hit.damage = hit.health_lost = 75;
        hit.pre = 133.55096f;
        hit.health_max = 4105;
        hit.health_new = 2023;
        game::hits::add(hit, 2);
        char line[96];
        enemy->health = enemy->max_health * 7 / 10 + 3;
        snprintf(line, sizeof line, "taken\t%d\tmeasured\t0.562 36.2 1 1", enemy->health);
        publish(line, "your measured hit stands in for the resistance reading, the barrier after it");
        enemy->health = enemy->max_health * 2 / 5 - 3;
        snprintf(line, sizeof line, "taken\t%d\tstats", enemy->health);
        publish(line, "below Spirit Resilience's threshold the measurement no longer applies");
        enemy->health = enemy->max_health * 7 / 10 + 5;
        hit.attacker = game::hits::index_of(w.local.pawn) + 1;
        game::hits::clear();
        game::hits::add(hit, 2);
        snprintf(line, sizeof line, "taken\t%d\tstats", enemy->health);
        publish(line, "another player's hit measures nothing for you");
        game::hits::clear();
        enemy->health = hp;
    }

    // Without game.stats: no stats, no items, and no formula.
    write(dir / "plain.lua",
          "--@name Plain\n--@permission game.world\n"
          "function on_tick()\n"
          "  local wd = game.world()\n"
          "  print('plain', wd.me.stats, wd.heroes[1].items)\n"
          "  print(pcall(game.spirit_hit, 1, {}))\n"
          "end\n");
    run_host(1.3);
    script::turn_on("plain.lua");
    run_host(.4);
    auto plain = view_of("plain.lua");
    std::string said;
    if (plain)
        for (const auto& l : plain->output) said += l + " | ";
    check(plain && output_has(*plain, "plain\tnil\tnil") && output_has(*plain, "--@permission game.stats"),
          "game.stats is asked for, not given", "state %d, %s: %s", plain ? (int)plain->state : -1,
          plain ? plain->error.c_str() : "", said.c_str());

    values = {};
    game::properties::publish(values);
    game::World empty;
    game::world::publish(empty);
    script::step(now());
}

GK_TEST(99, "script host: More Birds changes once at postgame") {
    using script::steam::valid_name;
    check(valid_name("5,294,817,603,941,852 more birds") && valid_name("\xF0\x9F\x90\xA6"), "ASCII and UTF-8 names");
    check(!valid_name("") && !valid_name("  ") && !valid_name("a\nb") && !valid_name({"a\0b", 3}) &&
          !valid_name("\xFF") && !valid_name(std::string(33, 'x')), "reject malformed or long names");
    const fs::path dir = fs::path(folder()) / "scripts-birds";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    fs::copy_file(fs::path(GK_SOURCE_DIR) / "scripts/more-birds.lua", dir / "birds.lua", ec);
    static std::string saved;
    static int changes;
    saved = "Old Name";
    changes = 0;
    static const script::steam::Fake fake = [](char* out, const char* desired) {
        if (desired) { saved = desired; ++changes; }
        if (out) strcpy_s(out, 256, saved.c_str());
        return true;
    };
    script::steam::fake(fake);
    write(dir / "phase.lua", R"(--@name Phase
--@permission game.players
ui.window("sample", "Sample", function()
    ui.card("Controls")
    ui.toggle("enabled", "Enabled", true)
    ui.log("messages")
    assert(not pcall(ui.window, "inner", "Nested", function() end))
end)
assert(ui.get("enabled") and not ui.get("sample"))
ui.set("messages", {"first", "second"})
assert(ui.get("messages") == 2)
assert(not pcall(ui.set, "messages", {string.rep("x", 481)}))
assert(not pcall(ui.set, "messages", table.create(257, "x")))
assert(ui.get("messages") == 2)
ui.set("sample", true)
assert(ui.get("sample"))
ui.set("sample", false)
assert(not ui.get("sample"))
timer.every(0.2, function()
    local m = game.match()
    if not m then assert(game.phase() == nil) return end
    assert(m.phase == game.phase())
    if m.phase == "postgame" then
        assert(m.winning_team == 2 and m.paused == false)
    elseif m.phase == "playing" then
        assert(m.paused and m.winning_team == nil)
    end
end)
)");
    static game::players::Snapshot snap;
    snap = {};
    snap.count = 1;
    snap.player[0].local = snap.player[0].playing = true;
    snap.player[0].steam_id = 76561190000000001ull;
    game::players::fake(&snap);
    script::start_manual(dir.string());
    run_host(.2);
    script::turn_on("birds.lua");
    script::turn_on("phase.lua");
    run_host(.4);
    auto history = [&](size_t count, const char* expected) {
        auto view = view_of("birds.lua");
        if (!view || !view->box) return false;
        auto box = view->box;
        auto* window = box->find("history");
        auto* log = box->find("entries");
        if (!window || !window->window || !log || !log->viewer || log->owner < 0 ||
            box->widgets[log->owner].get() != window) return false;
        window->window->show(false);
        for (size_t i = 0; i < box->widgets.size(); ++i)
            if (box->widgets[i]->label == "Show history") script::click(box, (int)i);
        run_host(.3);
        std::lock_guard lock(box->mu);
        return window->window->open && log->lines && log->lines->size() == count &&
               (!count || log->lines->back().find(expected) != std::string::npos);
    };
    check(history(0, ""), "Show history opens a window before the first rename");
    const char* phases[] = {"postgame", "playing", "abandoned", "postgame", "playing", nullptr, "postgame", "highlight"};
    for (const char* phase : phases) {
        snap.match = {phase, phase && !strcmp(phase, "postgame") ? 2 : 0, phase && !strcmp(phase, "playing") ? 1 : 0};
        run_host(1);
    }
    run_host(3.5);
    auto v = view_of("birds.lua");
    const auto phase_view = view_of("phase.lua");
    check(phase_view && phase_view->state == script::State::Running && !phase_view->errors, "match snapshot agrees with phase");
    check(saved.size() == 32 && saved.find(" more birds") == 21 && saved[0] >= '1' && saved[0] <= '9' &&
          std::count(saved.begin(), saved.end(), ',') == 5, "full length bird name");
    check(v && !v->errors && changes == 1 && output_has(*v, saved.c_str()) && v->output.size() == 1,
          "one verified rename after play, none when loaded during results",
          "%s", v ? v->error.c_str() : "missing");
    check(script::steam::set_name("Too soon") && changes == 1, "cooldown covers other scripts too");

    // The page keeps the earlier name for the account, and putting it back
    // sends it and records the change.
    int back = -1;
    if (v && v->box)
        for (size_t i = 0; i < v->box->widgets.size(); ++i)
            if (v->box->widgets[i]->kind == script::Widget::Button && v->box->widgets[i]->label == "Put the old name back")
                back = (int)i;
    check(back >= 0 && v && v->box, "the page has the put-back button");
    script::steam::fake(fake);   // a fresh minute between changes
    if (back >= 0) script::click(v->box, back);
    run_host(.5);
    check(saved == "Old Name" && changes == 2, "put back restores the first name", "%s", saved.c_str());

    // The settings shape the preview: six digits, no commas, its own format.
    if (v && v->box) {
        auto set = [&](const char* key, const char* text) {
            script::Widget* w = v->box->find(key);
            if (w && w->var) w->var->parse(text);
        };
        set("digits", "6");
        set("sep", "false");
        set("format", "{n} birds");
        run_host(.2);
        auto preview = [&]() -> std::string {
            std::lock_guard lk(v->box->mu);
            for (size_t i = 0; i < v->box->widgets.size(); ++i)
                if (v->box->widgets[i]->key == "next") return v->box->stats[i];
            return {};
        };
        std::string next = preview();
        bool six = next.size() == 12 && next.compare(6, 6, " birds") == 0;
        for (size_t i = 0; i < 6 && six; ++i) six &= next[i] >= '0' && next[i] <= '9';
        check(six, "the name settings shape the preview", "%s", next.c_str());
        int skip = -1;
        for (size_t i = 0; i < v->box->widgets.size(); ++i)
            if (v->box->widgets[i]->label == "Try another") skip = (int)i;
        auto* picker = v->box->find("style");
        check(skip >= 0 && picker && picker->names.size() == 24, "all name styles and skip are available");
        set("list", "Finch,Robin,Swift,Wren,Jay");
        if (picker && skip >= 0) for (const auto& style : picker->names) {
            set("style", style.c_str());
            run_host(.25);
            bool ok = true;
            std::string examples;
            for (int sample = 0; sample < 5; ++sample) {
                if (sample) {
                    script::click(v->box, skip);
                    run_host(.15);
                }
                const auto name = preview();
                ok &= valid_name(name) && name.size() <= 32 && name != "Check the bird format" && name != "Add a different name";
                if (style == "Ethereum") ok &= name.starts_with("0x") && name.size() == 32;
                if (style == "SHA style") ok &= name.starts_with("sha256:") && name.size() == 32;
                if (style == "MD5 style") ok &= name.size() == 32 && name.find_first_not_of("0123456789abcdef") == std::string::npos;
                if (style == "Barcode") ok &= name.size() == 32 && name.find_first_not_of("Il|") == std::string::npos;
                if (sample) examples += "  ";
                examples += name;
            }
            check(ok, "five valid previews", "%s = %s", style.c_str(), examples.c_str());
        }
        set("style", "My list");
        set("list", " , Old Name, Finch , Robin, ");
        run_host(.25);
        check(preview() == "Finch", "list skips blanks and current name");
        if (skip >= 0) script::click(v->box, skip);
        run_host(.25);
        check(preview() == "Robin" && changes == 2, "skip only changes the preview");
        auto match = [&] {
            snap.match = {"playing", 0, 1};
            run_host(.3);
            snap.match = {"postgame", 2, 0};
            run_host(.3);
        };
        script::steam::fake(fake);
        set("auto", "false");
        match();
        set("auto", "true");
        run_host(.3);
        check(changes == 2, "enabling after results does not replay a match");
        match();
        check(saved == "Robin" && changes == 3 && preview() == "Old Name", "next match sends preview and wraps list");

    }

    check(history(3, "Old Name  ->  Robin"), "history reopens with the newest transition");
    // Turning them off flushes the store: a record per account and one log
    // line per change.
    script::turn_off("phase.lua");
    script::turn_off("birds.lua");
    run_host(.3);
    script::Store s(dir / "data" / "birds");
    std::string error;
    const bool loaded = s.load(error);
    const nlohmann::json* rec = s.get("account:76561190000000001");
    check(loaded && rec && (*rec)["original"] == "Old Name" && (*rec)["changes"] == 3 &&
              (*rec)["name"] == "Robin" && s.get("last_account") && *s.get("last_account") == "76561190000000001",
          "the account keeps its original, change count and newest name", "%s", error.c_str());
    std::vector<nlohmann::json> rows;
    const bool tailed = s.tail("names", 5, rows, error);
    const std::string bird = rows.size() > 0 ? rows[0]["to"].get<std::string>() : std::string();
    check(tailed && rows.size() == 3 && rows[2]["style"] == "My list" && rows[2]["to"] == "Robin" &&
              rows[0]["account"] == "76561190000000001" && rows[0]["from"] == "Old Name" &&
              rows[0]["why"] == "after a match" && rows[0]["ok"] == true && bird.size() == 32 &&
              rows[1]["to"] == "Old Name" && rows[1]["from"] == bird && rows[1]["why"] == "put back",
          "the log has both match changes and the put back", "%zu", rows.size());

    script::steam::fake(nullptr);
    game::players::fake(nullptr);
    script::step(now());
}
