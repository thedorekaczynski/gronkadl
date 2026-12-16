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

GK_TEST(111, "guards: Dust Devil covers its trip, Stone Form its flight, each by what it grants") {
    const gd::Guard* devil = gd::find("mirage_tornado");
    const gd::Guard* stone = gd::find("citadel_ability_tengu_stone_form");
    check(devil && stone && gd::count() == 2, "both entries");
    if (!devil || !stone) return;
    check(devil->grants == (co::Grant::Invulnerable | co::Grant::Unstoppable) && !strcmp(devil->hero, "Mirage"),
          "Dust Devil: invulnerable and unstoppable, Mirage's");
    check(stone->grants == co::Grant::Invulnerable && gd::index_of("citadel_ability_tengu_stone_form") == 0,
          "Stone Form: invulnerable, first");
    check(!gd::find("citadel_ability_dash") && gd::index_of(nullptr) < 0, "the dash isn't a guard");

    // The trip: 787.4 u at 944.9 u/s is the 0.83 s measured in a match.
    co::Cover c;
    check(devil->cover(devil_values, nullptr, c), "Dust Devil's cover from its values");
    check(std::fabs(c.starts - (.1f + 2 / 64.f)) < 1e-4f, "starts after its cast delay, from the next tick");
    check(c.lasts > .8f && c.lasts < .833f, "lasts the trip, a tick short", "%.3f s", c.lasts);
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
