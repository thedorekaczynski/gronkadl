// features/midboss/midboss.cpp - the Mid-Boss alert.
//
// The worker reads the Mid-Boss out of this tick's world (game/world keeps
// it while it is out of view and never drops it for nearer units), where
// every hero stands, and hands that to the Watch (features/midboss/logic).
// Each alert is a notice and, when on, a chime (platform/chime).
//
// Where it roars for the enemy team is the game's own function
// (game/midboss), called on the game's thread twice a second for the boss
// the worker last saw.
#include "core/clock.h"
#include "features/midboss/logic.h"
#include "features/midboss/settings.h"
#include "game/command.h"
#include "game/entities.h"
#include "game/midboss.h"
#include "game/roster.h"
#include "game/world.h"
#include "platform/chime.h"
#include "platform/events.h"
#include "platform/notice.h"
#include "platform/probe.h"
#include <atomic>
#include <cmath>
#include <cstdio>

namespace gk::midboss {
namespace {

std::atomic<uint32_t> g_boss{0};     // writer: the worker; reader: the game thread
std::atomic<int> g_enemy_team{0};
std::atomic<float> g_roar{-1};       // writer: the game thread

Watch g_watch;                       // the worker's
Probe p_boss{"Mid-Boss", "Boss"};
Probe p_watch{"Mid-Boss", "Alert"};

float dist2(V3 a, V3 b) {
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

int percent(float f) { return (int)std::lround(f * 100); }

void alert(Say say, const Look& l, float roar) {
    const float frac = float(l.health) / float(l.max_health);
    if (say == Say::Started) {
        if (roar > 0)
            notice::post(notice::Kind::Warn, "Enemy team is on the Mid-Boss: %d%% health, it roars at %d%%.",
                         percent(frac), percent(roar));
        else
            notice::post(notice::Kind::Warn, "Enemy team is on the Mid-Boss: %d%% health.", percent(frac));
    } else {
        notice::post(notice::Kind::Warn, "Mid-Boss at %d%%: it roars at %d%%.", percent(frac), percent(roar));
    }
    if (chime.get()) chime::play(volume.get() / 100.f);
}

const char* who_text(Who w) {
    return w == Who::Enemy ? "the enemy team" : w == Who::Yours ? "your team" : "nobody";
}

void tick(const ev::Tick& t) {
    if (!enabled.get()) {
        g_boss = 0;
        feature.set(Health::Off);
        return;
    }
    game::roster::want(game::roster::Kind::MidBoss);
    const game::World& w = game::world::for_worker();
    Look l;
    l.time = t.time;
    const game::Unit* boss = nullptr;
    if (t.in_match)
        for (int i = 0; i < w.units && !boss; ++i)
            if (w.unit[i].kind == game::UnitKind::MidBoss) boss = &w.unit[i];
    if (boss) {
        l.found = true;
        l.handle = boss->handle;
        l.alive = boss->alive;
        l.dormant = boss->dormant;
        l.health = boss->health;
        l.max_health = boss->max_health;
        l.roared = boss->state == 1;
        const float near2 = kNear * kNear;
        const game::LocalPlayer& me = w.local;
        l.ally_near = me.valid && me.health > 0 && dist2(me.origin, boss->origin) <= near2;
        for (int i = 0; i < w.heroes; ++i) {
            const game::Hero& h = w.hero[i];
            if (!h.alive || h.dormant || dist2(h.origin, boss->origin) > near2) continue;
            (h.enemy ? l.enemy_near : l.ally_near) = true;
        }
    }
    const int enemy_team = w.local.valid && (w.local.team == 2 || w.local.team == 3) ? 5 - w.local.team : 0;
    g_enemy_team = enemy_team;
    g_boss = boss && boss->alive ? boss->handle : 0;
    const float roar = boss && enemy_team ? g_roar.load() : -1;

    const Say say = g_watch.step(l, roar);
    if (say != Say::None) alert(say, l, roar);

    if (!t.in_match) {
        feature.set(Health::Waiting, "waiting for a match");
        p_boss.set("no match");
        p_watch.clear();
        return;
    }
    if (!boss) {
        feature.set(Health::Waiting, "no Mid-Boss: not spawned, or not sent to this client");
        p_boss.set("none in the world");
        p_watch.clear();
        return;
    }
    feature.set(game::midboss::located() || roar > 0 ? Health::Ok : Health::Degraded,
                roar > 0 ? "" : "where it roars isn't known");
    char at[24] = "unknown";
    if (roar > 0) std::snprintf(at, sizeof at, "%d%%", percent(roar));
    p_boss.set("%s, %d / %d (%d%%), %s, roars at %s for the enemy%s", l.alive ? "alive" : "dead", l.health,
               l.max_health, l.max_health > 0 ? percent(float(l.health) / l.max_health) : 0,
               l.dormant ? "out of view (as last seen)" : "in view", at, l.roared ? ", has roared" : "");
    p_watch.set("losing %.1f%% over %.0f s; near it: %s%s; hitting it: %s%s", g_watch.loss() * 100, kWindow,
                l.ally_near ? "your team" : "", l.enemy_near ? (l.ally_near ? " and enemies" : "enemies") : (l.ally_near ? "" : "nobody seen"),
                who_text(g_watch.who()), g_watch.warned() ? ", warned of the roar" : "");
}
GK_SUBSCRIBE(ev::tick, tick, ev::order::late);

// The roar fraction for the enemy team, twice a second.
void on_command(game::Command&) {
    static double next = 0;
    const double t = now();
    if (t < next) return;
    next = t + .5;
    const uint32_t h = g_boss.load();
    const int team = g_enemy_team.load();
    if (!h || !team) {
        g_roar = -1;
        return;
    }
    const uintptr_t e = game::ents::from_handle(h);
    g_roar = e ? game::midboss::roar_at(e, team) : -1.f;
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::late);

void shutdown() { chime::stop(); }
GK_SUBSCRIBE(ev::shutdown, shutdown, ev::order::first);

} // namespace
} // namespace gk::midboss
