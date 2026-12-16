// features/developer/firetest.cpp - aim's lead measured on the live game:
// shots fired at a hero, led and aimed straight at it in turn, and what each
// shot did.
//
// From outside: write a shot count into <config folder>\firetest.request
// (tools/live.ps1 firetest [shots]). Each shot, on the command the game just
// built:
//   1. the visible enemy hero closest to the crosshair, within 30 degrees,
//      its chest;
//   2. the angles: to the lead (combat/lead) on even shots, straight at the
//      chest on odd ones;
//   3. those angles written and the attack held for kPress commands,
//      re-aimed on each (one command alone fires nothing);
//   4. then watched until the bullet has flown plus a quarter second: the
//      gun's shot counter (m_nShotNumber) says it fired, the hero's health
//      says it was hit.
// One log line a shot and a summary per kind; the camera never moves.
#include "core/clock.h"
#include "core/log.h"
#include "core/mem.h"
#include "features/combat/lead.h"
#include "features/combat/sight.h"
#include "features/combat/targets.h"
#include "game/command.h"
#include "game/fields.h"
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

constexpr int kMaxShots = 60;
constexpr double kGap = .45;         // seconds between shots: past every gun's cycle
constexpr double kGiveUp = 10;       // seconds without a target before stopping
// Commands the attack is held for, aimed on each. One command alone fires
// nothing; two or more fire one shot (measured with the hold check).
constexpr int kPress = 3;

struct Tally { int shots = 0, fired = 0, hits = 0; double flight = 0; };

struct Test {
    int total = 0, done = 0;          // 0 total: none running
    double next_at = 0, started = 0, last_target = 0;
    // The shot being pressed (press_left commands still to go), then watched.
    int press_left = 0;
    bool watching = false;
    bool reloading = false;
    bool led = false;
    uint32_t handle = 0;
    int health = 0, lowest = 0;
    uint32_t shots_before = 0;
    uintptr_t gun = 0;
    double fired_at = 0, until = 0, flight = 0;
    float speed = 0, distance = 0;
    Tally kind[2];                    // [0] straight, [1] led
} g;
double g_next_check = 0;
Probe p_test{"Aim", "Fire test"};

// "h<n>": the hold check instead. Attack held for n commands where the
// camera points, nothing aimed: whether a written attack fires at all.
struct Hold { int left = 0, total = 0; uintptr_t gun = 0; uint32_t before = 0; } g_hold;

int requested() {
    const std::string path = std::string(config::folder()) + "\\firetest.request";
    HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return 0;
    char buf[8] = {};
    DWORD n = 0;
    ReadFile(h, buf, sizeof buf - 1, &n, nullptr);
    CloseHandle(h);
    DeleteFileA(path.c_str());
    if (buf[0] == 'h') {
        const int v = atoi(buf + 1);
        if (v < 1 || v > 640) return -1;
        g_hold = {};
        g_hold.left = g_hold.total = v;
        return 0;
    }
    const int v = atoi(buf);
    return v >= 1 && v <= kMaxShots ? v : -1;
}

// One command of the hold check.
void hold_step(game::Command& c, const game::World& w) {
    if (!g_hold.gun) {
        g_hold.gun = w.local.entity ? game::weapon::active(w.local.entity) : 0;
        g_hold.before = g_hold.gun ? mem::rv<uint32_t>(g_hold.gun + f::weapon::shot_number) : 0;
        GK_INFO("[firetest] hold for %d commands: shot counter %u, keys %llx", g_hold.total, g_hold.before,
                (unsigned long long)c.buttons);
    }
    const bool ok = c.press_attack();
    if (--g_hold.left > 0 && ok) return;
    const uint32_t after = g_hold.gun ? mem::rv<uint32_t>(g_hold.gun + f::weapon::shot_number) : 0;
    GK_INFO("[firetest] hold %s after %d commands: shot counter %u -> %u: %s", ok ? "done" : "STOPPED (write failed)",
            g_hold.total - g_hold.left, g_hold.before, after, after != g_hold.before ? "FIRED" : "nothing fired");
    GK_INFO("[firetest] done");
    g_hold = {};
}

const game::Hero* hero_by(const game::World& w, uint32_t handle) {
    for (int i = 0; i < w.heroes; ++i)
        if (w.hero[i].handle == handle) return &w.hero[i];
    return nullptr;
}

void summary() {
    for (int k = 1; k >= 0; --k) {
        const Tally& t = g.kind[k];
        GK_INFO("[firetest] %s: %d shots, %d fired, %d hit (%.0f%% of fired), %.0f ms of flight on average",
                k ? "led" : "straight", t.shots, t.fired, t.hits, t.fired ? 100.0 * t.hits / t.fired : 0.0,
                t.shots ? 1000 * t.flight / t.shots : 0.0);
    }
    GK_INFO("[firetest] done");
    p_test.set("done: led %d/%d hit, straight %d/%d hit", g.kind[1].hits, g.kind[1].fired, g.kind[0].hits,
               g.kind[0].fired);
    g = {};
}

// The shot watched to its end: what it did.
void finish(const game::World& w) {
    const uint32_t after = g.gun ? mem::rv<uint32_t>(g.gun + f::weapon::shot_number) : g.shots_before;
    const bool fired = after != g.shots_before;
    const bool hit = g.lowest < g.health;
    Tally& t = g.kind[g.led];
    ++t.shots;
    t.fired += fired;
    t.hits += fired && hit;
    t.flight += g.flight;
    GK_INFO("[firetest] shot %d %s: %s, %s; %.0f u away moving %.0f u/s, %.0f ms of flight; health %d -> %d",
            g.done + 1, g.led ? "led" : "straight", fired ? "fired" : "DIDN'T FIRE", hit ? "HIT" : "missed",
            g.distance, g.speed, g.flight * 1000, g.health, g.lowest);
    ++g.done;
    g.watching = false;
    (void)w;
}

void on_command(game::Command& c) {
    const double now = gk::now();
    const game::World& w = game::world::for_command();
    if (g_hold.left > 0) return hold_step(c, w);
    if (!g.total) {
        if (now < g_next_check) return;
        g_next_check = now + .5;
        const int n = requested();
        if (n < 0) GK_WARN("[firetest] a shot count is 1 to %d, or h<commands> to hold", kMaxShots);
        if (n <= 0) return;
        g = {};
        g.total = n;
        g.started = g.last_target = now;
        GK_INFO("[firetest] %d shots", n);
        p_test.set("running: %d shots", n);
    }
    if (!w.in_match || !w.local.entity || !c.has_eye) {
        GK_WARN("[firetest] stopped: not in a match");
        g = {};
        return;
    }
    if (g.watching) {
        if (const game::Hero* h = hero_by(w, g.handle); h && h->health < g.lowest) g.lowest = h->health;
        if (now >= g.until) finish(w);
        return;
    }
    if (g.done >= g.total) return summary();
    const bool first = g.press_left == 0;
    if (first && now < g.next_at) return;
    // An empty magazine reloads on its own: wait for it rather than count a
    // shot that couldn't go.
    if (first) {
        const uintptr_t gun = game::weapon::active(w.local.entity);
        if (gun && (mem::rv<int>(gun + f::weapon::clip) <= 0 || mem::rv<uint8_t>(gun + f::weapon::in_reload))) {
            if (!g.reloading) GK_INFO("[firetest] reloading");
            g.reloading = true;
            g.last_target = now;   // not a lost target
            return;
        }
        g.reloading = false;
    }

    combat::Filter flt;
    flt.point = combat::Chest;
    flt.half_fov = first ? 30.f : 180.f;   // once chosen, kept wherever it goes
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
    if (best < 0) {
        if (!first) {   // lost mid-press: watch what was fired
            g.press_left = 0;
            g.watching = true;
            g.until = now + g.flight + .25;
            return;
        }
        if (now - g.last_target > kGiveUp) {
            GK_WARN("[firetest] stopped: no visible enemy hero within 30 degrees for %.0f s", kGiveUp);
            summary();
        }
        return;
    }
    g.last_target = now;
    const combat::Target& tg = t[best];
    const game::Hero& h = w.hero[tg.index];
    const combat::Gun& gun = combat::local_gun(w);
    if (first) g.led = g.done % 2 == 0;
    V3 aim = tg.point;
    g.flight = 0;
    if (gun.known) {
        combat::Lead ld;
        if (combat::lead(w, tg, c.eye, gun.flight, ld)) {
            g.flight = ld.time;
            if (g.led) aim = ld.aim;
        }
    }
    game::Angles a;
    if (!game::angles_to(c.eye, aim, a)) return;
    a.pitch += gun.known ? gun.vertical_bias : 0;
    if (first) {
        g.handle = tg.handle;
        g.health = g.lowest = h.health;
        g.gun = game::weapon::active(w.local.entity);
        g.shots_before = g.gun ? mem::rv<uint32_t>(g.gun + f::weapon::shot_number) : 0;
        g.fired_at = now;
        g.next_at = now + kGap;
        g.speed = std::hypot(h.velocity.x, h.velocity.y);
        g.distance = distance(c.eye, tg.point);
        g.press_left = kPress;
        p_test.set("shot %d of %d", g.done + 1, g.total);
    }
    if (!c.set_angles(a.pitch, a.yaw) || !c.press_attack()) {
        GK_WARN("[firetest] stopped: the command couldn't be written");
        return summary();
    }
    if (--g.press_left > 0) return;
    g.watching = true;
    g.until = now + g.flight + .25;
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::late);

} // namespace
} // namespace gk::developer
