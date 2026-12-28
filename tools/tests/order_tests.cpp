// features/dodge/order and Counterspell's place among the defenses: the
// saved order, who steps aside for whom, and what Counterspell answers by
// default (features/parry/logic: spell_can, spell_takes).
#include "features/combat/counter.h"
#include "features/combat/threats.h"
#include "features/dodge/order.h"
#include "features/parry/logic.h"
#include "game/threats.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace co = gk::combat::counter;
namespace th = gk::combat::threats;
using gk::dodge::Defense;

namespace {

constexpr float kTick = 1 / 64.f;

GK_TEST(103, "dodge: the defense order reads back from its saved text") {
    char s[64];
    const dodge::Order def = dodge::parse_order("");
    dodge::format_order(def, s, sizeof s);
    check(!strcmp(s, "dash,counterspell,hero"), "empty: the default order", "%s", s);
    const dodge::Order o = dodge::parse_order("hero,dash");
    dodge::format_order(o, s, sizeof s);
    check(!strcmp(s, "hero,dash,counterspell"), "the missing one goes last", "%s", s);
    const dodge::Order odd = dodge::parse_order("counterspell, counterspell,stone,dash");
    dodge::format_order(odd, s, sizeof s);
    check(!strcmp(s, "counterspell,dash,hero"), "a repeat and an unknown word are dropped", "%s", s);
    check(o.rank(Defense::Hero) == 0 && o.rank(Defense::Counterspell) == 2, "rank is the place, 0 first");
}

GK_TEST(103, "dodge: a defense steps aside only for one above it that can take the attack") {
    const dodge::Order o = dodge::parse_order("counterspell,hero,dash");
    Defense who = Defense::Dash;
    bool able[dodge::kDefenses] = {};
    check(!dodge::above(o, Defense::Dash, able, &who), "nobody above can: the dash takes it");
    able[(int)Defense::Hero] = true;
    check(dodge::above(o, Defense::Dash, able, &who) && who == Defense::Hero, "the hero ability above the dash can");
    check(!dodge::above(o, Defense::Hero, able), "a defense never steps aside for itself");
    check(!dodge::above(o, Defense::Counterspell, able), "the first never steps aside");
    able[(int)Defense::Counterspell] = true;
    check(dodge::above(o, Defense::Dash, able, &who) && who == Defense::Counterspell, "the first above that can is named");
    able[(int)Defense::Counterspell] = able[(int)Defense::Hero] = false;
    able[(int)Defense::Dash] = true;
    check(!dodge::above(o, Defense::Hero, able), "one below that can doesn't matter");
}

GK_SIM_TEST(103, "parry: Counterspell answers by default ultimates, disables, tracked items, bombs and blasts") {
    const uint8_t rule = co::Against::Ultimates | co::Against::Disables | co::Against::TrackedItems |
                         co::Against::Delayed;
    auto answers = [&](const char* id) {
        const auto* t = game::threats::by_id(id);
        return t && parry::spell_can(*t) && co::by_rule(*t, rule);
    };
    for (const char* id : {"citadel_ability_sticky_bomb", "ability_familiar_ability02", "upgrade_target_stun",
                           "ability_doorman_hotel", "citadel_ability_lash_ultimate", "ability_familiar_ability01",
                           "ability_sleep_dagger", "citadel_ability_hornet_chain", "upgrade_ultimate_burst",
                           "ability_artist_tether"})
        check(answers(id), "answered by default", "%s", id);
    const auto* sticky = game::threats::by_id("citadel_ability_sticky_bomb");
    check(sticky && !co::by_rule(*sticky, co::Against::Ultimates | co::Against::Disables) &&
              co::by_rule(*sticky, co::Against::Delayed),
          "Sticky Bomb counts as a bomb, not a disable");
    // Lightning Scroll: a stun on a timer its item leaves on you, which a
    // hero's guard answers too and the dash never can.
    const auto* scroll = game::threats::by_id("upgrade_ultimate_burst");
    check(scroll && scroll->prediction == game::threats::Prediction::Timer && scroll->after == 3 &&
              scroll->does(game::threats::Effect::Stun) && scroll->has(game::threats::Flag::Item) &&
              !scroll->dashable() && scroll->spell_blockable() && !scroll->through_invulnerable() &&
              co::by_rule(*scroll, co::Against::Disables),
          "Lightning Scroll: a 3 s timer to a stun, a disable, blockable, not dashable");
    // Still Life: the stun lands on its one victim when the channel ends,
    // timed from the buildup on you; a guard answers it too, the dash never.
    const auto* still = game::threats::by_id("ability_artist_tether");
    check(still && still->prediction == game::threats::Prediction::Timer && std::fabs(still->after - 2.6f) < 1e-4f &&
              still->delivery == game::threats::Delivery::Unit && still->has(game::threats::Flag::Channelled) &&
              !still->has(game::threats::Flag::Item) && still->does(game::threats::Effect::Stun) &&
              !still->does(game::threats::Effect::Pull) && !still->dashable() && still->spell_blockable() &&
              !still->through_invulnerable() && co::by_rule(*still, co::Against::Disables),
          "Still Life: the channel's timer to a stun, a disable, blockable, not dashable");
}

GK_SIM_TEST(103, "parry: Counterspell can take an attack when its window fits the span") {
    th::Danger d{};
    d.threat = game::threats::by_id("citadel_ability_hornet_chain");
    d.stage = th::Stage::Impact;
    d.area = d.sure = true;
    d.source = 5;
    d.earliest = 1.2f;
    d.latest = 1.25f;
    check(d.threat && parry::spell_takes(d, kTick, .8f), "a Stake landing, later than the window, still in time");
    d.latest = 1.8f;
    check(!parry::spell_takes(d, kTick, .8f), "a landing spread past half the window");
    d.latest = 1.25f;
    d.sure = false;
    check(!parry::spell_takes(d, kTick, .8f), "a landing not traced to the end");
    d.sure = true;
    d.earliest = 0;
    check(!parry::spell_takes(d, kTick, .8f), "too late: it lands this tick");
    d.earliest = 1.2f;
    check(!parry::spell_takes(d, kTick, 0), "the window unread");
}

GK_SIM_TEST(103, "dodge: a guard covers an attack its cover starts before and outlasts") {
    th::Danger d{};
    d.threat = game::threats::by_id("ability_sleep_dagger");
    d.stage = th::Stage::Flying;
    d.line = d.sure = d.stoppable = true;
    d.earliest = .6f;
    d.latest = .62f;
    co::Cover c;
    c.starts = .1f;
    c.lasts = 1.f;
    const co::Wants w{co::Against::Ultimates | co::Against::Disables};
    check(d.threat && co::covers(d, c, w), "a sleep in flight, inside the cover");
    check(co::decide(&d, 1, c, 2 * kTick, w) < 0, "covered, but not pressed yet: it lands later");
    c.starts = .7f;
    check(!co::covers(d, c, w), "it lands before the cover");
    c.starts = .1f;
    c.lasts = .4f;
    check(!co::covers(d, c, w), "it outlasts the cover");
    c.lasts = 1.f;
    d.shielded = true;
    check(!co::covers(d, c, w), "a body in front takes it");
}

} // namespace
