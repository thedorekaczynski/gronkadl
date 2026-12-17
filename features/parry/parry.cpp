// features/parry/parry.cpp - auto parry: presses parry (the held-ability
// button, IN_ABILITY_HELD) on the game thread as the command is built, when
// a melee or a Puddle Punch will connect (features/combat/incoming).
//
// Every enemy's melee state is the server's (the client is sent only its
// own), so this needs the match's server in this process: a match the game
// hosts (the sandbox, a map loaded from the console). Every enemy pawn is
// read the same way.
// Our own parry is read from the client, in the server's time. A press
// that starts no parry within kRetry is pressed again.
#include "core/clock.h"
#include "features/combat/incoming.h"
#include "features/parry/logic.h"
#include "features/parry/settings.h"
#include "game/command.h"
#include "game/enums.h"
#include "game/melee.h"
#include "game/server.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <cmath>

namespace gk::parry {
namespace {
namespace inc = combat::incoming;

// The button the game's parry key sends (+in_ability_held).
game::enums::Value held_key{"IN_", "ABILITY_HELD", 1ll << 42};

constexpr float kRetry = .12f;   // seconds before a press that started no parry is pressed again
constexpr int kMaxDangers = 8;

float g_pressed_at = -1;
int g_presses = 0, g_parries = 0;
float g_last_start = 0;

Probe p_parry{"Parry", "Auto parry"};
Probe p_seen{"Parry", "Incoming"};
double g_next_probe = 0;

void say(const char* fmt, auto... args) {
    const double t = now();
    if (t < g_next_probe) return;
    g_next_probe = t + .2;
    p_parry.set(fmt, args...);
}

void on_command(game::Command& c) {
    if (!enabled.get()) {
        feature.set(Health::Off);
        return;
    }
    const game::World& w = game::world::for_command();
    if (!w.in_match || !w.local.valid || !w.local.entity) {
        feature.set(Health::Waiting, "waiting for a match");
        return;
    }
    if (!game::server::ready()) {
        feature.set(Health::Waiting, "needs a match your game hosts (the sandbox, or a map you loaded)");
        return say("server: %s", game::server::status());
    }
    if (!held_key.usable()) {
        feature.set(Health::Failed, "the parry button isn't in the game's button list");
        return;
    }
    feature.set(Health::Ok);

    const float now_s = game::server::time(), tick = game::server::interval();
    if (!std::isfinite(now_s) || !(tick > 0)) return say("the server's clock doesn't read");

    game::melee::Parry mine;
    Own own;
    if (game::melee::parry(w.local.entity, mine)) {
        own = {true, mine.start, mine.active, mine.cooldown_end};
        if (mine.start > g_last_start) {
            if (g_last_start > 0 && g_pressed_at >= 0 && mine.start >= g_pressed_at - tick) ++g_parries;
            g_last_start = mine.start;
        }
    }

    inc::Danger dangers[kMaxDangers];
    int seen = 0;
    int n = inc::scan(w, dangers, kMaxDangers, &seen);
    if (!puddle_punch.get()) {
        int k = 0;
        for (int i = 0; i < n; ++i)
            if (dangers[i].from != inc::From::Punch) dangers[k++] = dangers[i];
        n = k;
    }
    const Decision d = decide(dangers, n, own, now_s, tick, g_pressed_at, kRetry);
    if (d.danger.coming())
        p_seen.set("%s %s from 0x%X: in %.3f to %.3f s%s", inc::from_name(d.danger.from), game::melee::kind_name(d.danger.kind),
                   d.danger.attacker, d.danger.earliest, d.danger.latest, d.danger.sure ? ", queued on you" : "");

    if (d.act != Act::Press)
        return say("%s; %d melee read, %d coming; %d pressed, %d parries started", act_name(d.act), seen, n, g_presses,
                   g_parries);
    if (!c.press_key((uint64_t)held_key.wide())) return say("the press didn't write");
    g_pressed_at = now_s;
    ++g_presses;
    g_next_probe = 0;
    say("pressed for %s %s, landing in %.3f to %.3f s", inc::from_name(d.danger.from),
        game::melee::kind_name(d.danger.kind), d.danger.earliest, d.danger.latest);
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::late + 12);

} // namespace
} // namespace gk::parry
