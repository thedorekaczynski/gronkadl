// features/combat/damage and features/abilities/marks_logic: spirit damage
// in the server's order, and the rules behind the hero cards' marks.
#include "features/abilities/marks_logic.h"
#include "features/combat/damage.h"
#include "tools/tests/test.h"
#include <cmath>

using namespace gk;
using namespace gk::test;
namespace cb = gk::combat;
namespace mk = gk::abilities::marks;

namespace {
bool near(float a, float b, float eps = .01f) { return std::fabs(a - b) <= eps; }
} // namespace

GK_TEST(59, "spirit damage: amplified, resisted, then the barrier") {
    const cb::SpiritHit h = cb::spirit_hit(100, 20, 25, 30);
    check(near(h.dealt, 90), "100 x 1.2 x 0.75 = 90 dealt", "%.2f", h.dealt);
    check(near(h.to_health, 60), "the barrier takes 30 of it", "%.2f", h.to_health);
    const cb::SpiritHit neg = cb::spirit_hit(100, 0, -10, 0);
    check(near(neg.to_health, 110), "a negative resist adds to it", "%.2f", neg.to_health);
    const cb::SpiritHit big = cb::spirit_hit(50, 0, 0, 80);
    check(big.to_health == 0, "a barrier bigger than the hit leaves health alone", "%.2f", big.to_health);
    const cb::SpiritHit damp = cb::spirit_hit(100, -150, 0, 0);
    check(big.to_health == 0 && damp.dealt == 0, "amplification never goes below nothing", "%.2f", damp.dealt);
    check(cb::kills(cb::spirit_hit(100, 0, 0, 0), 90, 10) && !cb::kills(cb::spirit_hit(100, 0, 0, 0), 91, 10),
          "a kill needs the health and the margin");
}

GK_TEST(59, "marks: a missing Owl target retains its own cooldown") {
    mk::OwlHistory history;
    check(history.update(7, 1, 0) && history.update(8, 2, .1), "separate targets");
    check(!history.update(7, 1, .8) && history.update(7, 2, 1), "lethal promotion after a visibility gap");
    check(!history.update(7, 2, 4) && history.update(7 + 0x8000, 2, 4), "only a new serial alerts again");
    check(history.update(7, 2, 12) && !history.update(0, 2, 13), "long gap and missing handle");
    check(mk::owl_gap(cb::spirit_hit(200, 0, 0, 0), 100, 0, 22) < 0, "missing maximum is unknown");
}

GK_TEST(59, "marks: Guided Owl kills, or executes after the hit") {
    // 300 damage into 1000 max: 400 health dies, 520 is left at 220 = 22 %.
    const cb::SpiritHit hit = cb::spirit_hit(300, 0, 0, 0);
    check(mk::owl_gap(hit, 400, 1000, 0) == 100 && mk::owl_gap(hit, 300, 1000, 0) == 0, "base owl buffer");
    check(mk::owl_gap(hit, 520, 1000, 22) == 1 && mk::owl_gap(hit, 519, 1000, 22) == 0, "strict execute gap");
    check(mk::owl_gap(cb::spirit_hit(300, 0, 20, 40), 300, 1000, 0) == 100, "resistance and barrier");
    auto mark = [](int gap, bool ready = true, bool known = true, bool immune = false, bool near = true) {
        return mk::owl_level(gap, 100, ready, known, immune, near);
    };
    check(mark(0) == 2 && mark(100) == 1 && mark(101) == 0, "red, orange and outside buffer");
    check(!mark(0, false) && !mark(0, true, false) && !mark(0, true, true, true) &&
          !mark(0, true, true, false, false), "cooldown, missing data, immune and outside range");
    mk::OwlAlerts alerts;
    check(alerts.update(1, 0) && !alerts.update(1, .1) && alerts.update(2, .2), "immediate lethal promotion");
    check(!alerts.update(1, .3) && !alerts.update(2, .4), "threshold bounce does not repeat the lethal alert");
    check(!alerts.update(0, 1) && !alerts.update(1, 9) && !alerts.update(0, 10) && alerts.update(1, 11),
          "re-entry is throttled, then eligible again");
    check(!alerts.update(0, 11.1) && alerts.update(2, 11.2), "one missed sample cannot hide the lethal update");
    check(alerts.update(1, 0), "a fresh clock forgets old notifications");
    check(!mk::owl(hit, 200, 1000, 22, true, 0).kills, "immune to the direct hit");
    mk::Owl o = mk::owl(hit, 300, 1000, 22, false, 0);
    check(o.kills && !o.executes, "300 health: the hit kills");
    o = mk::owl(hit, 519, 1000, 22, false, 0);
    check(!o.kills && o.executes, "519: 219 left is under 22 %: executed", "%.1f", o.left);
    o = mk::owl(hit, 520, 1000, 22, false, 0);
    check(!o.executes, "520: 220 left is exactly 22 %: the rule is strict");
    o = mk::owl(hit, 519, 1000, 0, false, 0);
    check(!o.executes, "below T3 the threshold is 0: no execute");
    o = mk::owl(hit, 519, 1000, 22, true, 0);
    check(!o.executes, "an invulnerable target isn't executed");
}

GK_TEST(59, "marks: Killing Blow's threshold") {
    check(mk::executable(17, 100, 18, false), "17 % under 18 %: executed");
    check(!mk::executable(18, 100, 18, false), "18 % is not under 18 %");
    check(!mk::executable(10, 100, 18, true), "immune: never");
    check(!mk::executable(10, 0, 18, false), "an unknown max health: never");
    check(mk::executable(259, 1000, 26, false), "T3's 26 %: 25.9 % is in");
}

GK_TEST(59, "marks: Assassinate's charge and the charge a kill needs") {
    check(mk::clear_contact(true, 100, 100, 0, 2) && mk::clear_contact(true, 80, 100, 2, 2) &&
          !mk::clear_contact(true, 80, 100, 3, 2) && !mk::clear_contact(false, 100, 100, 0, 2) &&
          !mk::clear_contact(true, 100, 100, 0, 0), "clear path to a swept target, earlier cover and missing traces");
    mk::LethalWindow window;
    check(!window.ready(1, 0) && !window.ready(1, .039) && window.ready(1, .04) &&
          !window.ready(2, .05) && !window.ready(0, .1) && !window.ready(2, .11),
          "automatic shots wait for one lethal target and reset on loss");
    mk::Snipe s;
    s.damage = 200;
    s.min_charge = .5f;
    s.full_time = 1;
    s.headshot = 20;
    check(mk::charge(s, 0, 50) == 0, "not scoped: no charge");
    check(near(mk::charge(s, 10, 10), .5f), "at the scope: the minimum");
    check(near(mk::charge(s, 10, 10.5f), .75f), "half way: 75 %");
    check(near(mk::charge(s, 10, 13), 1), "past full: 100 %");
    check(near(mk::snipe_damage(90, 90, 50, 499, 1000), 180) && near(mk::snipe_damage(90, 90, 50, 500, 1000), 90),
          "the low-health bonus only under the threshold (strict)");
    check(mk::snipe_damage(90, 90, 50, 490, 1000, 15) == 90, "regeneration margin crosses bonus threshold");
    check(mk::kill_charge(s, 0, 0, 0, 189, 0) == .95f && mk::kill_charge(s, 0, 0, 0, 190, 0) == .95f,
          "a 95 percent mark covers 94.5 and 95 percent kills");
    s.min_scope = .25f;
    check(!mk::scope_ready(s, 10, 10.2f, 0) && mk::scope_ready(s, 10, 10.25f, 0) &&
          !mk::scope_ready(s, 10, 11, .2), "green and automatic fire share scope time and freshness");
    s.min_scope = 0;
    const float body = mk::charge_needed(s, false, 0, 0, 0, 150, 0);
    check(near(body, .75f), "150 health from 200: 75 %", "%.3f", body);
    const float head = mk::charge_needed(s, true, 0, 0, 0, 150, 0);
    check(near(head, .625f), "on the head: 62.5 %", "%.3f", head);
    const float resisted = mk::charge_needed(s, false, 0, 25, 30, 120, 0);
    check(near(resisted, 1), "25 % resist and a 30 barrier: (120 + 30) / 150", "%.3f", resisted);
    check(near(mk::time_for(s, .75f), .5f) && mk::time_for(s, .4f) == 0 && std::isinf(mk::time_for(s, 1.2f)),
          "the scope time a charge takes");
    // The server's order: the barrier comes off before what is taken past it
    // is reduced.
    mk::Snipe raw;
    raw.damage = 200;
    const float plain = mk::charge_needed(raw, false, 0, 0, 30, 150, 0);
    const float reduced = mk::charge_needed(raw, false, 0, 0, 30, 150, 0, {1, .75f});
    const float weaker = mk::charge_needed(raw, false, 0, 0, 30, 150, 0, {.75f, 1});
    check(near(plain, .9f) && near(reduced, 1.15f), "a 25 % reduction past the barrier: 1.15, no charge kills",
          "%.3f / %.3f", plain, reduced);
    check(near(weaker, .9f / .75f), "a 0.75 multiplier before it scales the need by 1 / 0.75", "%.3f", weaker);
    check(std::isinf(mk::charge_needed(raw, false, 0, 0, 30, 150, 0, {1, 0})), "no damage past the barrier: never");
    s.min_scope = .2f;
    check(near(mk::charge(s, 10, 10.1f), .5f), "MinScopeTimeToShoot 0.2: the minimum at 0.1 s");
    check(near(mk::charge(s, 10, 10.7f), .75f), "and 75 % at 0.7 s");
    check(near(mk::time_for(s, .75f), .7f) && near(mk::time_for(s, .4f), .2f), "its wait comes first");
}

GK_TEST(59, "marks: Assassinate's sweep against a hero's bones") {
    const game::Segment spine{{100, 0, 0}, {100, 0, 60}};
    const V3 x{1, 0, 0};
    const float centre = mk::sweep_contact({0, 0, 30}, x, 1000, &spine, 1, 4, {});
    check(near(centre, 100), "through the spine: contact 100 u out", "%.2f", centre);
    check(mk::sweep_contact({0, 10, 30}, x, 1000, &spine, 1, 4, {}) < 0,
          "10 u to the side, inside the body: no contact");
    check(mk::sweep_contact({0, 3, 30}, x, 1000, &spine, 1, 4, {}) > 0, "3 u off a standing hero: contact");
    check(mk::sweep_contact({0, 3, 30}, x, 1000, &spine, 1, 4, {0, -400.f / 64, 0}) < 0,
          "3 u off one running 400 u/s across: a tick back it is out of reach");
    const game::Segment behind{{-100, 0, 0}, {-100, 0, 60}};
    check(mk::sweep_contact({0, 0, 30}, x, 1000, &behind, 1, 4, {}) < 0, "behind the eye: none");
    check(mk::sweep_contact({0, 0, 30}, x, 50, &spine, 1, 4, {}) < 0, "past the range: none");
    check(mk::sweep_contact({0, 0, 30}, x, 1000, nullptr, 0, 4, {}) < 0, "no bones: none");
    const game::Segment two[2] = {{{300, 0, 0}, {300, 0, 60}}, spine};
    check(near(mk::sweep_contact({0, 0, 30}, x, 1000, two, 2, 4, {}), 100), "the nearest bone counts");
    float along = 0;
    check(near(mk::segment_gap({0, 0, 0}, {10, 0, 0}, {0, 2, 0}, {10, 2, 0}, along), 2), "parallel: 2 apart");
}

GK_TEST(59, "marks: Stone Form's flight and reach") {
    mk::Flight f;
    f.lift_height = 180;
    f.lift_time = 1;
    f.rising_time = .5f;
    f.speed = 314.96f;
    const float flat = mk::airtime(f, 0);
    check(near(flat, 1.2495f, .002f), "flat ground: about 1.25 s in the air", "%.4f", flat);
    check(near(mk::reach(f, 0), 393.5f, 1), "about 394 u along the ground", "%.1f", mk::reach(f, 0));
    check(mk::airtime(f, 100) > flat && mk::airtime(f, -100) < flat, "a lower landing is a longer fall");
    check(mk::airtime(f, -400) == 0, "a landing above the rise can't be reached");
}
