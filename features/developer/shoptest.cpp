// features/developer/shoptest.cpp - the live test's shop: buys an item (or,
// with sv_cheats on, gives it) through the game's own console command
// (game/console), then reports whether you hold it, your souls, and your
// gun's bullet speed before and after (the speed with your items).
//
// From outside: one line in <config folder>\shop.request (tools/live.ps1
// shop):
//   buy <item>     buyitem: the server's rules apply (in the shop's zone or
//                  dead, out of combat, enough souls, room for it)
//   give <item>    giveitem: needs sv_cheats
// <item> is the internal name (upgrade_high_velocity_mag) or the shop's name
// (High-Velocity Rounds), from game/items. Souls and sv_cheats are console
// lines (tools/live.ps1 console "sv_cheats 1" "givegold 20000").
#include "core/clock.h"
#include "core/log.h"
#include "core/mem.h"
#include "game/abilities.h"
#include "game/command.h"
#include "game/console.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/items.h"
#include "game/properties.h"
#include "game/weapon.h"
#include "game/world.h"
#include "platform/config.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <windows.h>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>

namespace gk::developer {
namespace {
namespace f = game::fields;
namespace items = game::items;

constexpr double kPoll = .25, kWait = 5, kSettle = .3;

struct Pending {
    bool on = false;
    const items::Item* item = nullptr;
    double sent_at = 0, held_at = 0;
    float speed_before = 0;
    int souls_before = -1;
    int price = -1;           // what the table says it costs with what you hold (items::cost_with)
} g;
double g_next_poll = 0;
Probe p_shop{"Developer", "Shop"};

std::string read_request() {
    const std::string path = std::string(config::folder()) + "\\shop.request";
    HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    char buf[128] = {};
    DWORD n = 0;
    ReadFile(h, buf, sizeof buf - 1, &n, nullptr);
    CloseHandle(h);
    DeleteFileA(path.c_str());
    std::string s(buf, n);
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    return s;
}

// By internal name, or the shop's name with any case.
const items::Item* find_item(const std::string& name) {
    if (const items::Item* i = items::by_name(name)) return i;
    for (const items::Item& i : items::all()) {
        if (!*i.display || strlen(i.display) != name.size()) continue;
        bool same = true;
        for (size_t k = 0; k < name.size() && same; ++k)
            same = std::tolower((unsigned char)i.display[k]) == std::tolower((unsigned char)name[k]);
        if (same) return &i;
    }
    return nullptr;
}

uintptr_t controller_of(uintptr_t pawn) {
    return pawn ? game::ents::from_handle(mem::rv<uint32_t>(pawn + f::pawn::controller)) : 0;
}

bool holds(uintptr_t pawn, const items::Item* item) {
    const items::Item* held[64];
    const int n = items::held(pawn, held, 64);
    for (int i = 0; i < n; ++i)
        if (held[i] == item) return true;
    return false;
}

int souls(uintptr_t controller) {
    return controller && f::player_data::unspent.usable()
               ? mem::rv<int32_t>(controller + f::controller::player_data + f::player_data::unspent)
               : -1;
}

// The gun in hand's bullet speed with your items; 0 when it doesn't read.
float speed(const game::World& w) {
    const uintptr_t gun = w.local.entity ? game::weapon::active(w.local.entity) : 0;
    game::weapon::Bullet b;
    if (!gun || !game::weapon::bullet(gun, "primary", b) || !game::weapon::with_items(w.local.pawn, b)) return 0;
    return b.speed;
}

void done(const char* fmt, auto... args) {
    GK_INFO(fmt, args...);
    GK_INFO("[shop] done");
    g = {};
}

void start(const std::string& request, const game::World& w, uintptr_t controller) {
    const size_t sp = request.find(' ');
    const std::string verb = request.substr(0, sp), arg = sp == std::string::npos ? "" : request.substr(sp + 1);
    if (verb != "buy" && verb != "give") return done("[shop] unknown request \"%s\" (buy, give)", request.c_str());
    const items::Item* item = find_item(arg);
    if (!item) return done("[shop] no item named \"%s\"", arg.c_str());
    if (holds(w.local.entity, item)) return done("[shop] %s (%s): already held", item->name, item->display);
    g.on = true;
    g.item = item;
    g.speed_before = speed(w);
    g.souls_before = souls(controller);
    const items::Item* held[64];
    const int n = items::held(w.local.entity, held, 64);
    g.price = n >= 0 ? items::cost_with(*item, held, n) : -1;
    // The name is the table's own (lowercase letters, digits, '_').
    const std::string line = (verb == "buy" ? "buyitem " : "giveitem ") + std::string(item->name);
    if (!items::plausible_name(item->name) || !game::console::post(line))
        return done("[shop] %s: not sent (%s)", item->name, game::console::status());
    g.sent_at = now();
    GK_INFO("[shop] %s %s (%s, tier %d, %d souls, %d with what you hold): sent; souls %d, bullet speed %.0f u/s",
            verb.c_str(), item->name, item->display, item->tier, item->cost, g.price, g.souls_before, g.speed_before);
}

void on_command(game::Command&) {
    const double t = now();
    const game::World& w = game::world::for_command();
    const uintptr_t controller = w.in_match ? controller_of(w.local.entity) : 0;
    if (!g.on) {
        if (t < g_next_poll) return;
        g_next_poll = t + kPoll;
        const std::string request = read_request();
        if (request.empty()) return;
        if (!controller) return done("[shop] %s: not in a match", request.c_str());
        return start(request, w, controller);
    }
    if (!controller) return done("[shop] %s: the match ended", g.item->name);
    if (!g.held_at) {
        if (holds(w.local.entity, g.item)) g.held_at = t;
        else if (t - g.sent_at > kWait) {
            game::abilities::Held all[game::abilities::kMax];
            const int n = game::abilities::list(w.local.entity, all, game::abilities::kMax);
            GK_INFO("[shop] the pawn holds %d abilities:", n);
            for (int i = 0; i < n; ++i)
                GK_INFO("[shop]   %s (%s), subclass %08X", all[i].name, all[i].cls,
                        f::weapon::subclass.usable() ? mem::rv<uint32_t>(all[i].entity + f::weapon::subclass) : 0u);
            return done("[shop] %s: not held after %.0f s (the server refuses outside the shop, in combat or short of "
                        "souls; give needs sv_cheats)", g.item->name, kWait);
        }
        return;
    }
    if (t - g.held_at < kSettle) return;   // its modifiers land with the item
    float percent = 0;
    const bool has_speed = items::property(*g.item, "BonusBulletSpeedPercent", percent);
    const float after = speed(w);
    p_shop.set("%s: held; bullet speed %.0f -> %.0f u/s", g.item->name, g.speed_before, after);
    char item_speed[64] = "";
    if (has_speed) snprintf(item_speed, sizeof item_speed, "; the item's BonusBulletSpeedPercent %.0f", percent);
    const int souls_after = souls(controller);
    done("[shop] %s (%s): held after %.2f s; souls %d -> %d (paid %d, the table's price %d); bullet speed %.0f -> %.0f "
         "u/s%s",
         g.item->name, g.item->display, g.held_at - g.sent_at, g.souls_before, souls_after,
         g.souls_before >= 0 && souls_after >= 0 ? g.souls_before - souls_after : -1, g.price, g.speed_before, after,
         item_speed);
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::late + 30);

} // namespace
} // namespace gk::developer
