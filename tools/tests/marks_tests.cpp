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

GK_TEST(59, "marks: Guided Owl kills, or executes after the hit") {
    // 300 damage into 1000 max: 400 health dies, 520 is left at 220 = 22 %.
    const cb::SpiritHit hit = cb::spirit_hit(300, 0, 0, 0);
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
    const float body = mk::charge_needed(s, false, 0, 0, 0, 150, 0);
    check(near(body, .75f), "150 health from 200: 75 %", "%.3f", body);
    const float head = mk::charge_needed(s, true, 0, 0, 0, 150, 0);
    check(near(head, .625f), "on the head: 62.5 %", "%.3f", head);
    const float resisted = mk::charge_needed(s, false, 0, 25, 30, 120, 0);
    check(near(resisted, 1), "25 % resist and a 30 barrier: (120 + 30) / 150", "%.3f", resisted);
    check(near(mk::time_for(s, .75f), .5f) && mk::time_for(s, .4f) == 0 && std::isinf(mk::time_for(s, 1.2f)),
          "the scope time a charge takes");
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
