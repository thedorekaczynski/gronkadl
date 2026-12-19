// features/combat/guards: each protective ability's entry, the cover from
// its values, and what its grant stops in the counter decision.
#include "features/combat/counter.h"
#include "features/combat/guards.h"
#include "features/combat/threats.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace co = gk::combat::counter;
namespace gd = gk::combat::guards;
namespace th = gk::combat::threats;
namespace T = gk::game::threats;

namespace {
// Dust Devil's values as the evaluator gave them in a match.
bool devil_values(void*, const char* name, float& out) {
    if (!strcmp(name, "AbilityCastDelay")) out = .1f;
    else if (!strcmp(name, "AbilityCastRange")) out = 787.402f;
    else if (!strcmp(name, "TornadoSpeed")) out = 944.882f;
    else return false;
    return true;
}
bool no_speed(void* ctx, const char* name, float& out) {
    return strcmp(name, "TornadoSpeed") && devil_values(ctx, name, out);
}
} // namespace

GK_SIM_TEST(111, "guards: record observed protection, discard interruptions and partial windows") {
    gd::ProtectionRun run;
    auto sample = [&](int frame, bool on, bool known = true, uint32_t pawn = 7) {
        return run.observe(pawn, 10 + frame / 64.f, 1.f / 64, known, on);
    };
    check(!sample(0, true) && !sample(1, false), "already protected at first observation");
    check(!sample(2, true) && !sample(2, true) && !sample(3, true) && sample(4, false) == 2,
          "count each simulation tick once through early exit");
    check(!sample(5, true) && !sample(7, false), "missed tick discards the interval");
    check(!sample(8, true) && !sample(9, false, false) && !sample(10, false), "unreadable state");
    check(!sample(11, true) && !run.observe(7, 10 + 12.f / 64, 1.f / 32, true, false),
          "changing tick length invalidates a partial measurement");
    sample(10, false);
    check(!sample(11, true) && !sample(12, false, true, 8), "different hero cannot complete a previous run");
}

GK_SIM_TEST(111, "guards: Dust Devil covers its trip, Stone Form its flight, each by what it grants") {
    const gd::Guard* devil = gd::find("mirage_tornado");
    const gd::Guard* stone = gd::find("citadel_ability_tengu_stone_form");
    check(devil && stone && gd::count() == 7, "all seven entries");
    if (!devil || !stone) return;
    check(devil->grants == (co::Grant::Invulnerable | co::Grant::Unstoppable) && !strcmp(devil->hero, "Mirage"),
          "Dust Devil: invulnerable and unstoppable, Mirage's");
    check(stone->grants == co::Grant::Invulnerable && gd::index_of("citadel_ability_tengu_stone_form") == 0,
          "Stone Form: invulnerable, first");
    check(!gd::find("citadel_ability_dash") && gd::index_of(nullptr) < 0, "the dash isn't a guard");

    // The trip: 787.4 u at 944.9 u/s is the 0.83 s measured in a match.
    co::Cover c;
    const auto* shadow = gd::find("citadel_ability_infinity_slash");
    const auto channel = [](void*, const char* key, float& value) {
        value = 1.5f;
        return !strcmp(key, "AbilityChannelTime");
    };
    check(shadow && shadow->cover(channel, nullptr, c) && c.lasts > 1.4f && c.starts + c.lasts <= 1.5f,
          "Shadow Transformation covers only the channel");
    check(shadow && !shadow->cover(devil_values, nullptr, c), "no channel value, no ultimate");
    const auto phase = [](void*, const char* key, float& value) {
        if (!strcmp(key, "AbilityChannelTime")) value = 3;
        else if (!strcmp(key, "AbilityCastDelay")) value = .15f;
        else if (!strcmp(key, "AbilityDuration")) value = .65f;
        else return false;
        return true;
    };
    for (int i = 0; i < gd::count(); ++i) {
        const auto& guard = gd::at(i);
        if (i < 3) continue;
        check(guard.cover(phase, nullptr, c) && c.grants == guard.grants, "reads protective phase", "%s", guard.name);
        if (i == 3) check(c.lasts > 2.9f && c.lasts < 3, "Calico channel");
        if (i == 4) check(c.starts > .15f && c.starts < .18f, "Pocket waits for cast delay");
        if (i >= 5) check(c.lasts > .6f && c.lasts < .65f, "teleport duration");
    }
    check(devil->cover(devil_values, nullptr, c), "Dust Devil's cover from its values");
    check(std::fabs(c.starts - (.1f + 2 / 64.f)) < 1e-4f, "starts after its cast delay, from the next tick");
    check(c.lasts > .78f && c.starts + c.lasts < .1f + .833f, "ends before the trip finishes", "%.3f s", c.lasts);
    check(c.grants == devil->grants, "carries its grant");
    check(!devil->cover(no_speed, nullptr, c), "no speed, no cover");
    check(gd::travel(.1f, 787.f, 0, co::Grant::Invulnerable).lasts == 0, "a speed of 0 makes no trip");
    check(stone->cover(devil_values, nullptr, c) && std::fabs(c.lasts - 1.8f) < 1e-4f, "Stone Form: 1.8 s");

    // Unstoppable alone stops the disables, not the damage.
    const T::Threat* lift = T::by_id("citadel_ability_psychic_lift");
    const T::Threat* catalyst = T::by_id("ability_incendiary_projectile");
    const T::Threat* dance = T::by_id("ability_bullet_flurry");
    if (!lift || !catalyst || !dance) return skip("the table lacks Telekinesis, Catalyst or Bullet Dance");
    check(co::stops(*lift, co::Grant::Unstoppable) && co::stops(*lift, co::Grant::Invulnerable), "a lift: both");
    check(!co::stops(*catalyst, co::Grant::Unstoppable) && co::stops(*catalyst, co::Grant::Invulnerable),
          "Catalyst's damage: invulnerability only");
    check(!co::stops(*dance, co::Grant::Invulnerable | co::Grant::Unstoppable), "Bullet Dance: neither");

    // Against Telekinesis: Dust Devil goes just before the lift.
    co::Cover cover;
    devil->cover(devil_values, nullptr, cover);
    th::Danger d{};
    d.threat = lift;
    d.stoppable = true;
    d.earliest = d.latest = .8f;
    check(co::decide(&d, 1, cover, .08f, co::Against::Disables) < 0, "0.8 s out: not yet");
    d.earliest = d.latest = .2f;
    check(co::decide(&d, 1, cover, .08f, co::Against::Disables) == 0, "0.2 s out: now");
    // A cover that only makes you unstoppable doesn't answer Catalyst.
    th::Danger x{};
    x.threat = catalyst;
    x.stoppable = true;
    x.earliest = x.latest = .2f;
    const co::Cover unstoppable{cover.starts, cover.lasts, co::Grant::Unstoppable};
    check(co::decide(&x, 1, unstoppable, .08f, co::Against::Everything) < 0, "unstoppable: not against damage");
    check(co::decide(&x, 1, cover, .08f, co::Against::Everything) == 0, "invulnerable: yes");
}

GK_SIM_TEST(111, "guards: every defensive window has a hard beginning and end") {
    const auto inputs = [](void* ctx, const char* name, float& value) {
        if (devil_values(ctx, name, value)) return true;
        if (strcmp(name, "AbilityDuration") && strcmp(name, "AbilityChannelTime")) return false;
        value = .65f;
        return true;
    };
    th::Danger d[2]{};
    d[0].threat = T::by_id("upgrade_glitch");
    d[0].stoppable = true;
    for (int i = 0; i < gd::count(); ++i) {
        const auto& guard = gd::at(i);
        co::Cover c;
        check(guard.cover(inputs, nullptr, c), "window read", "%s", guard.name);
        const auto pick = [&] { return co::decide(d, 1, c, .2f, co::Against::TrackedItems); };
        d[0].earliest = d[0].latest = c.starts - .001f;
        check(pick() < 0, "before protection", "%s", guard.name);
        d[0].earliest = c.starts;
        d[0].latest = c.starts + c.lasts;
        check(pick() == 0, "exact fit", "%s", guard.name);
        d[0].latest += .001f;
        check(pick() < 0, "outlasts protection", "%s", guard.name);
        d[1] = d[0];
        d[1].earliest = d[1].latest = c.starts + .05f;
        check(co::decide(d, 2, c, .2f, co::Against::TrackedItems) == 1, "second threat covered", "%s", guard.name);
    }
}

GK_SIM_TEST(111, "guards: Quantum Entanglement and Stone Form coverage boundaries") {
    constexpr float tick = 1 / 64.f;
    const auto duration = [](void* ctx, const char* key, float& out) {
        if (!ctx || strcmp(key, "AbilityDuration")) return false;
        out = *static_cast<float*>(ctx);
        return true;
    };
    for (const char* id : {"citadel_ability_void_sphere", "citadel_ability_tengu_stone_form"}) {
        const auto* guard = gd::find(id);
        check(guard != nullptr, "guard exists", "%s", id);
        if (!guard) continue;
        const bool quantum = !strcmp(id, "citadel_ability_void_sphere");
        co::Cover cover{};
        if (quantum) {
            check(!guard->cover(duration, nullptr, cover), "missing duration stays unknown");
            for (float invalid : {-1.f, 0.f, tick, 2 * tick, 9999.f})
                check(!guard->cover(duration, &invalid, cover), "invalid or empty protection interval");
        }
        for (float seconds : {1.4f, 1.61f}) {
            if (!guard->cover(duration, &seconds, cover)) {
                check(false, "read duration", "%s", guard->name);
                continue;
            }
            const float start = quantum ? tick : 2 * tick;
            const float end = quantum ? seconds - tick : start + 1.8f;
            check(std::fabs(cover.starts - start) < 1e-5f &&
                  std::fabs(cover.starts + cover.lasts - end) < 1e-5f, "protected interval", "%s", guard->name);
            th::Danger d{};
            d.stoppable = true;
            auto covered = [&](float first, float last) {
                d.earliest = first;
                d.latest = last;
                return co::decide(&d, 1, cover, .125f, co::Against::Everything) == 0;
            };
            check(!covered(start - tick, start), "one tick too early");
            check(covered(start, start), "first protected tick");
            check(covered(start, end - tick), "uncertainty inside coverage");
            check(!covered(start, end + tick), "uncertainty crosses expiry");
            check(!covered(start + tick, start), "reversed interval");
            d.stoppable = false;
            check(!covered(start, start), "unpreventable effect");
        }
    }
}
