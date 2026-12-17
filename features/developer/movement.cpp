// features/developer/movement.cpp - each hero's movement stats as the game's
// stat calculator gives them (game/properties, stat), the numbers the
// sure-hit gate (features/combat/sure) takes as how far a target can run.
//
// Your own top speed from the stats next to the fastest your hero actually
// ran on the ground in the last three seconds: running flat out with sprint,
// the two agree (the stats are in units a second).
#include "core/clock.h"
#include "core/mem.h"
#include "game/command.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/properties.h"
#include "game/stats.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <cmath>
#include <cstdio>

namespace gk::developer {
namespace {

namespace pr = game::properties;

Probe p_you{"Movement", "Your top speed"};
Probe p_them{"Movement", "Others' top speed"};

struct Sample {
    double t = 0;
    float speed = 0;
};
Sample g_samples[256];
int g_next = 0;
double g_report = 0;

void on_command(game::Command&) {
    const double t = now();
    const game::World& w = game::world::for_command();
    if (!w.in_match || !w.local.valid) return;
    // Your flat speed on the ground, every command (`local` is you; the
    // heroes are the others).
    const bool ground = w.local.entity && (mem::rv<uint32_t>(w.local.entity + game::fields::entity::flags) & 1) != 0;
    if (ground) g_samples[g_next++ % 256] = {t, std::hypot(w.local.velocity.x, w.local.velocity.y)};
    if (t < g_report) return;
    g_report = t + 1;
    if (!pr::stat_ready()) {
        p_you.set("not read: %s", pr::stat_status());
        p_them.clear();
        return;
    }
    float fastest = 0;
    for (const Sample& s : g_samples)
        if (t - s.t < 3) fastest = std::fmax(fastest, s.speed);
    {
        float run = 0, sprint = 0, accel = 0;
        const uintptr_t pawn = w.local.entity;
        if (pawn && pr::stat(pawn, game::stats::max_move_speed, run) && pr::stat(pawn, game::stats::sprint_speed, sprint) &&
            pr::stat(pawn, game::stats::move_acceleration, accel))
            p_you.set("stats %.0f + %.0f sprint = %.0f u/s, acceleration %.1f; fastest on the ground in 3 s: %.0f u/s",
                      run, sprint, run + sprint, accel, fastest);
        else
            p_you.set("your stats can't be read");
    }
    char them[256] = "";
    size_t at = 0;
    for (int i = 0; i < w.heroes; ++i) {
        const game::Hero& h = w.hero[i];
        const uintptr_t pawn = game::ents::from_handle(h.handle);
        float run = 0, sprint = 0, accel = 0;
        const bool ok = pawn && pr::stat(pawn, game::stats::max_move_speed, run) &&
                        pr::stat(pawn, game::stats::sprint_speed, sprint) &&
                        pr::stat(pawn, game::stats::move_acceleration, accel);
        if (at < sizeof them - 48) {
            at += ok ? (size_t)snprintf(them + at, sizeof them - at, "%s%s %.0f u/s", at ? ", " : "", h.name, run + sprint)
                     : (size_t)snprintf(them + at, sizeof them - at, "%s%s ?", at ? ", " : "", h.name);
        }
    }
    p_them.set("%s", at ? them : "no other heroes");
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::late);

} // namespace
} // namespace gk::developer
