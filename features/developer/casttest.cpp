// features/developer/casttest.cpp - the cast assist measured on the live
// game: an ability cast at enemy heroes, and whether each cast hit.
//
// From outside: write "<slot> <casts>" into <config folder>\casttest.request
// (tools/live.ps1 casttest [slot] [casts]). Each cast:
//   1. the slot armed through the cast assist's test hook
//      (features/abilities/cast_test.h): its key pressed once, its card on
//      in pSilent and Press whatever the card says, so the cast picks its
//      target in the cone, leads it through the cast delay and writes the
//      aim until the cast completes, as the assist does;
//   2. waited for while the ability cools down;
//   3. once the press is out, the target's health watched until the cast
//      delay and the flight have passed, plus 0.4 s: a drop is a hit.
// One log line a cast, with the sure-hit check's verdict on it, and a
// summary split by that verdict: sure casts should all hit.
#include "core/clock.h"
#include "core/log.h"
#include "features/abilities/cast_test.h"
#include "game/command.h"
#include "game/world.h"
#include "platform/config.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace gk::developer {
namespace {

constexpr int kMaxCasts = 30;
constexpr double kWaitReady = 90;    // seconds a cast waits for its cooldown before the test stops
constexpr double kCastTimeout = 6;   // seconds a cast's request may stay open
constexpr double kAfter = .4;        // seconds watched past the flight

enum class Phase { Arm, Casting, Watching };

struct Tally { int casts = 0, hits = 0; };

struct Test {
    int slot = -1, total = 0, done = 0, missed_casts = 0;   // total 0: none running
    Phase phase = Phase::Arm;
    double next_at = 0, waiting_since = 0, cast_since = 0, until = 0;
    int health = 0, lowest = 0;
    Tally sure, unsure, unknown;
} g;
double g_next_check = 0;
Probe p_test{"Abilities", "Cast test"};

bool requested(int& slot, int& casts) {
    const std::string path = std::string(config::folder()) + "\\casttest.request";
    HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    char buf[16] = {};
    DWORD n = 0;
    ReadFile(h, buf, sizeof buf - 1, &n, nullptr);
    CloseHandle(h);
    DeleteFileA(path.c_str());
    slot = casts = 0;
    if (sscanf_s(buf, "%d %d", &slot, &casts) != 2 || slot < 1 || slot > 4 || casts < 1 || casts > kMaxCasts) {
        GK_WARN("[casttest] a request is \"<slot 1 to 4> <casts 1 to %d>\"", kMaxCasts);
        return false;
    }
    return true;
}

const game::Hero* hero_by(const game::World& w, uint32_t handle) {
    for (int i = 0; i < w.heroes; ++i)
        if (w.hero[i].handle == handle) return &w.hero[i];
    return nullptr;
}

void summary() {
    GK_INFO("[casttest] sure: %d casts, %d hit; not sure: %d casts, %d hit; not checked: %d casts, %d hit; "
            "%d presses that didn't cast",
            g.sure.casts, g.sure.hits, g.unsure.casts, g.unsure.hits, g.unknown.casts, g.unknown.hits, g.missed_casts);
    GK_INFO("[casttest] done");
    p_test.set("done: sure %d/%d hit, not sure %d/%d hit", g.sure.hits, g.sure.casts, g.unsure.hits, g.unsure.casts);
    g = {};
}

void stop(const char* why) {
    GK_WARN("[casttest] stopped: %s", why);
    summary();
}

void on_command(game::Command&) {
    const double now = gk::now();
    if (!g.total) {
        if (now < g_next_check) return;
        g_next_check = now + .5;
        int slot = 0, casts = 0;
        if (!requested(slot, casts)) return;
        g = {};
        g.slot = slot - 1;
        g.total = casts;
        g.waiting_since = now;
        GK_INFO("[casttest] %d casts of slot %d", casts, slot);
        p_test.set("running: %d casts of slot %d", casts, slot);
    }
    const game::World& w = game::world::for_command();
    if (!w.in_match || !w.local.entity) return stop("not in a match");
    if (g.done >= g.total) return summary();
    const abilities::CastTest& st = abilities::test_state();

    switch (g.phase) {
    case Phase::Arm: {
        if (now < g.next_at) return;
        const char* why = "";
        if (!abilities::test_cast(g.slot, &why)) {
            if (now - g.waiting_since > kWaitReady) return stop(why);
            g.next_at = now + .5;
            return;
        }
        g.phase = Phase::Casting;
        g.cast_since = now;
        return;
    }
    case Phase::Casting: {
        if (st.running) {
            if (now - g.cast_since > kCastTimeout) return stop("the cast's request stayed open");
            return;
        }
        if (!st.cast) {
            // Not ready yet: wait for its cooldown. Anything else is a press
            // that found nothing to cast at.
            const bool cooling = std::string(st.why).find("isn't ready") != std::string::npos;
            if (!cooling) {
                ++g.missed_casts;
                GK_INFO("[casttest] no cast: %s", st.why);
                if (g.missed_casts > g.total * 3) return stop("no target to cast at");
            } else if (now - g.waiting_since > kWaitReady) {
                return stop(st.why);
            }
            g.phase = Phase::Arm;
            g.next_at = now + (cooling ? 1 : .5);
            return;
        }
        const game::Hero* h = hero_by(w, st.target);
        g.health = g.lowest = h ? h->health : 0;
        g.until = st.pressed + st.delay + (st.flight > 0 ? st.flight : 0) + kAfter;
        g.phase = Phase::Watching;
        return;
    }
    case Phase::Watching: {
        if (const game::Hero* h = hero_by(w, st.target); h && h->health < g.lowest) g.lowest = h->health;
        if (now < g.until) return;
        const bool hit = g.lowest < g.health;
        Tally& t = !st.sure_known ? g.unknown : st.sure ? g.sure : g.unsure;
        ++t.casts;
        t.hits += hit;
        GK_INFO("[casttest] cast %d %s at %s: %s; %.0f u away moving %.0f u/s, delay %.2f s, %.0f ms of flight; "
                "%s; health %d -> %d",
                g.done + 1, st.ability, st.target_name, hit ? "HIT" : "missed", st.distance, st.speed, st.delay,
                st.flight > 0 ? st.flight * 1000 : 0.0,
                !st.sure_known ? "sure-hit check couldn't tell"
                : st.sure      ? "sure"
                               : "not sure",
                g.health, g.lowest);
        ++g.done;
        g.phase = Phase::Arm;
        g.next_at = now + .5;
        g.waiting_since = now;
        return;
    }
    }
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::late);

} // namespace
} // namespace gk::developer
