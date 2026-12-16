// features/developer/bullets.cpp - every hero's gun speed as the game's
// resolver gives it (game/bullet_speed), next to its weapon's own: where
// items and buffs show.
//
// Once a second on the game's thread: each hero the server sends, its gun's
// record speed and the speed it fires at now. The probe (Aim / Hero bullets)
// names the ones that differ; the log gets a line each time one changes.
// Target dummies carry no gun, and the probe says so.
#include "core/clock.h"
#include "core/log.h"
#include "game/abilities.h"
#include "game/command.h"
#include "game/entities.h"
#include "game/weapon.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <cmath>
#include <cstdio>

namespace gk::developer {
namespace {

Probe p_bullets{"Aim", "Hero bullets"};
double g_next = 0;
struct Seen { uint32_t handle; float speed; };
Seen g_seen[64];
int g_seen_n = 0;

float& seen(uint32_t handle) {
    for (int i = 0; i < g_seen_n; ++i)
        if (g_seen[i].handle == handle) return g_seen[i].speed;
    if (g_seen_n == 64) g_seen_n = 0;
    g_seen[g_seen_n] = {handle, 0};
    return g_seen[g_seen_n++].speed;
}

void on_command(game::Command&) {
    const double now = gk::now();
    if (now < g_next) return;
    g_next = now + 1;
    const game::World& w = game::world::for_command();
    if (!w.in_match) return;
    char text[256], gunless[64];
    int at = 0, read = 0, base = 0, sent = 0, no_gun = 0, no_record = 0, no_answer = 0;
    text[0] = gunless[0] = 0;
    for (int i = 0; i < w.heroes; ++i) {
        const game::Hero& h = w.hero[i];
        if (h.dormant) continue;
        ++sent;
        const uintptr_t pawn = game::ents::from_handle(h.handle);
        const uintptr_t gun = pawn ? game::weapon::active(pawn) : 0;
        game::weapon::Bullet b;
        if (!gun) {
            if (!no_gun++) {   // the first, to tell a target dummy (no gun among its abilities) from a misread
                game::abilities::Held held[game::abilities::kMax];
                snprintf(gunless, sizeof gunless, "%s with %d abilities", h.name,
                         pawn ? game::abilities::list(pawn, held, game::abilities::kMax) : -1);
            }
            continue;
        }
        if (!game::weapon::bullet(gun, "primary", b)) { ++no_record; continue; }
        const float record = b.speed;
        if (!game::weapon::with_items(h.handle, b)) { ++no_answer; continue; }
        ++read;
        float& last = seen(h.handle);
        if (std::fabs(b.speed - last) > .5f) {
            GK_INFO("[bullet speed] %s: %.0f u/s (the weapon's %.0f)", h.name, b.speed, record);
            last = b.speed;
        }
        if (std::fabs(b.speed - record) <= .5f) { ++base; continue; }
        if (at < (int)sizeof text - 1)
            at += snprintf(text + at, sizeof text - at, "%s%s %.0f (%.0f)", at ? ", " : "", h.name, b.speed, record);
    }
    if (!read)
        p_bullets.set("none of %d heroes read: %d without a gun (%s), %d without its record, %d unanswered", sent,
                      no_gun, gunless, no_record, no_answer);
    else if (base == read) p_bullets.set("%d heroes, all at their weapon's speed", read);
    else p_bullets.set("%d of %d faster or slower: %s", read - base, read, text);
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::late);

} // namespace
} // namespace gk::developer
