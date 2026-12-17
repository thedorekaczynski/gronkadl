// features/developer/backtest.cpp - the server's rewind tested on the live
// game: shots at where a moving enemy hero was a few ticks ago, with the
// command's tick moved back to then ("back") and without ("plain").
//
// From outside: write a shot count into <config folder>\backtest.request
// (tools/live.ps1 backtest [shots]). Each shot, on the command the game just
// built:
//   1. the visible enemy hero closest to the crosshair, within 30 degrees;
//      k = lagcomp::deepest ticks back; its flight F ticks from the gun;
//   2. once the hero has moved far enough in k ticks that a shot at the old
//      spot would miss it now (kApart), the chest as it was shown on command
//      tick (now + F - k) (combat/history);
//   3. the attack held for kPress commands, re-aimed each at that tick's
//      record; on a "back" shot every command until the bullet has landed
//      says its tick less k;
//   4. watched until the bullet has flown plus a quarter second: the gun's
//      shot counter says it fired, the hero's health says it was hit.
// Back and plain shots alternate; one log line a shot and a summary.
#include "core/clock.h"
#include "core/log.h"
#include "core/mem.h"
#include "features/combat/history.h"
#include "features/combat/lead.h"
#include "features/combat/sight.h"
#include "features/combat/targets.h"
#include "game/command.h"
#include "game/fields.h"
#include "game/lagcomp.h"
#include "game/weapon.h"
#include "game/world.h"
#include "platform/config.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace gk::developer {
namespace {

namespace f = game::fields;
namespace hist = combat::history;

constexpr int kMaxShots = 60;
constexpr double kGap = .45;         // seconds between shots
constexpr double kGiveUp = 20;       // seconds without a chance before stopping
constexpr int kPress = 3;            // commands the attack is held for (firetest)
constexpr float kApart = 100;        // units the old chest must be from the new one: past a hero's width

struct Tally { int shots = 0, fired = 0, hits = 0; };

struct Test {
    int total = 0, done = 0;
    double next_at = 0, last_chance = 0;
    int press_left = 0, shift_left = 0;
    bool watching = false, back = false;
    int k = 0, flight_ticks = 0;
    uint32_t handle = 0;
    int health = 0, lowest = 0;
    uint32_t shots_before = 0;
    uintptr_t gun = 0;
    double until = 0;
    float apart = 0, speed = 0;
    Tally kind[2];                   // [0] plain, [1] back
} g;
double g_next_check = 0;
Probe p_test{"Aim", "Backtrack test"};

int requested() {
    const std::string path = std::string(config::folder()) + "\\backtest.request";
    HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return 0;
    char buf[8] = {};
    DWORD n = 0;
    ReadFile(h, buf, sizeof buf - 1, &n, nullptr);
    CloseHandle(h);
    DeleteFileA(path.c_str());
    const int v = atoi(buf);
    return v >= 1 && v <= kMaxShots ? v : -1;
}

const game::Hero* hero_by(const game::World& w, uint32_t handle) {
    for (int i = 0; i < w.heroes; ++i)
        if (w.hero[i].handle == handle) return &w.hero[i];
    return nullptr;
}

void summary() {
    for (int k = 1; k >= 0; --k) {
        const Tally& t = g.kind[k];
        GK_INFO("[backtest] %s: %d shots, %d fired, %d hit (%.0f%% of fired)", k ? "back" : "plain", t.shots, t.fired,
                t.hits, t.fired ? 100.0 * t.hits / t.fired : 0.0);
    }
    GK_INFO("[backtest] done");
    p_test.set("done: back %d/%d hit, plain %d/%d hit", g.kind[1].hits, g.kind[1].fired, g.kind[0].hits, g.kind[0].fired);
    g = {};
}

void finish() {
    const uint32_t after = g.gun ? mem::rv<uint32_t>(g.gun + f::weapon::shot_number) : g.shots_before;
    const bool fired = after != g.shots_before;
    const bool hit = g.lowest < g.health;
    Tally& t = g.kind[g.back];
    ++t.shots;
    t.fired += fired;
    t.hits += fired && hit;
    GK_INFO("[backtest] shot %d %s: %s, %s; %d ticks back, %d of flight, old chest %.0f u from the new, moving %.0f u/s; "
            "health %d -> %d",
            g.done + 1, g.back ? "back" : "plain", fired ? "fired" : "DIDN'T FIRE", hit ? "HIT" : "missed", g.k,
            g.flight_ticks, g.apart, g.speed, g.health, g.lowest);
    ++g.done;
    g.watching = false;
}

void on_command(game::Command& c) {
    const double now = gk::now();
    // A back shot's tick stays moved until its bullet has landed.
    bool shifted = false;
    if (g.shift_left > 0) {
        shifted = c.set_tick(c.tick - g.k);
        if (!shifted) GK_WARN("[backtest] the command's tick couldn't be written");
        --g.shift_left;
    }
    const game::World& w = game::world::for_command();
    if (!g.total) {
        if (now < g_next_check) return;
        g_next_check = now + .5;
        const int n = requested();
        if (n < 0) GK_WARN("[backtest] a shot count is 1 to %d", kMaxShots);
        if (n <= 0) return;
        g = {};
        g.total = n;
        g.last_chance = now;
        GK_INFO("[backtest] %d shots", n);
        p_test.set("running: %d shots", n);
    }
    if (!w.in_match || !w.local.entity || !c.has_eye) {
        GK_WARN("[backtest] stopped: not in a match");
        g = {};
        return;
    }
    if (g.watching) {
        if (const game::Hero* h = hero_by(w, g.handle); h && h->health < g.lowest) g.lowest = h->health;
        if (now >= g.until && g.shift_left <= 0) finish();
        return;
    }
    if (g.done >= g.total) return summary();
    const bool first = g.press_left == 0;
    if (first && now < g.next_at) return;
    if (first) {
        const uintptr_t gun = game::weapon::active(w.local.entity);
        if (gun && (mem::rv<int>(gun + f::weapon::clip) <= 0 || mem::rv<uint8_t>(gun + f::weapon::in_reload))) {
            g.last_chance = now;
            return;
        }
    }
    // The tick this command would have said before any shift (set above).
    const int tick = shifted ? c.tick + g.k : c.tick;

    combat::Filter flt;
    flt.point = combat::Chest;
    flt.half_fov = first ? 30.f : 180.f;
    combat::want(flt);
    const game::Angles cam{c.pitch, c.yaw};
    combat::Target t[64];
    const int n = combat::sight::filter(w, t, combat::gather(w, c.eye, cam, flt, t, 64), flt.point,
                                        {true, combat::sight::Without::Refuse});
    int best = -1;
    for (int i = 0; i < n; ++i) {
        if (t[i].kind != combat::Kind::Hero) continue;
        if (first ? best < 0 || t[i].off < t[best].off : t[i].handle == g.handle) best = i;
    }
    const auto give_up = [&] {
        if (now - g.last_chance > kGiveUp) {
            GK_WARN("[backtest] stopped: no moving visible enemy hero for %.0f s", kGiveUp);
            summary();
        }
    };
    if (best < 0) {
        if (!first) { g.press_left = 0, g.watching = true, g.until = now + .4; }
        else give_up();
        return;
    }
    const combat::Target& tg = t[best];
    const game::Hero& h = w.hero[tg.index];
    const combat::Gun& gun = combat::local_gun(w);
    const game::lagcomp::Rules rules = game::lagcomp::rules(tick);
    const int k = first ? game::lagcomp::deepest(rules) : g.k;
    if (k < 2) {
        if (first) {
            static double told = 0;
            if (now > told) { told = now + 2; GK_WARN("[backtest] waiting: %s", rules.known ? "no depth" : rules.why); }
            give_up();
        }
        return;
    }
    float flight = 0;
    V3 led = tg.point;
    if (gun.known) {
        combat::Lead ld;
        if (combat::lead(w, tg, c.eye, gun.flight, ld)) flight = (float)ld.time, led = ld.aim;
    }
    const int flight_ticks = first ? (int)std::ceil(flight / rules.interval) : g.flight_ticks;
    if (flight_ticks > k) { if (first) give_up(); return; }
    hist::Record r;
    if (!hist::at(tg.handle, tick + flight_ticks - k, r)) { if (first) give_up(); return; }
    const V3 old = hist::moved(tg.point, h, r);
    if (first) {
        const float apart = distance(old, led);
        if (apart < kApart) { give_up(); return; }
        // No teleport between then and now (whether the server rewinds
        // across one isn't known).
        if (!hist::continuous(tg.handle, r.tick, tick)) { give_up(); return; }
        g.back = g.done % 2 == 0;
        g.k = k;
        g.flight_ticks = flight_ticks;
        g.apart = apart;
        g.speed = std::hypot(h.velocity.x, h.velocity.y);
        g.handle = tg.handle;
        g.health = g.lowest = h.health;
        g.gun = game::weapon::active(w.local.entity);
        g.shots_before = g.gun ? mem::rv<uint32_t>(g.gun + f::weapon::shot_number) : 0;
        g.next_at = now + kGap;
        g.press_left = kPress;
        g.last_chance = now;
        p_test.set("shot %d of %d", g.done + 1, g.total);
        if (g.back) {
            g.shift_left = kPress + flight_ticks + 4;
            if (!c.set_tick(c.tick - k)) GK_WARN("[backtest] the command's tick couldn't be written");
            --g.shift_left;
        }
    }
    game::Angles a;
    if (!game::angles_to(c.eye, old, a)) return;
    a.pitch += gun.known ? gun.vertical_bias : 0;
    if (!c.set_angles(a.pitch, a.yaw) || !c.press_attack()) {
        GK_WARN("[backtest] stopped: the command couldn't be written");
        return summary();
    }
    if (--g.press_left > 0) return;
    g.watching = true;
    g.until = now + flight + .25;
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::late);

} // namespace
} // namespace gk::developer
