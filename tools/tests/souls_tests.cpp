// game/souls: the carry particle's control point read as a pile, what a kill
// drops, the particles followed past the list game/particles keeps; and
// game/rules' whole match minutes.
#include "game/particles.h"
#include "game/rules.h"
#include "game/souls.generated.h"
#include "game/souls.h"
#include "tools/tests/test.h"
#include <cmath>

using namespace gk;
using namespace gk::game;
using namespace gk::test;
using souls::Known;
using souls::Pile;

namespace {
particles::Update made(uint32_t index, const char* path, int entity) {
    particles::Update u;
    u.kind = particles::Kind::Create;
    u.index = index;
    u.name = particles::hash(path);
    u.entity = entity;
    u.modifiers = entity;
    return u;
}
particles::Update moved(uint32_t index, int point, float x) {
    particles::Update u;
    u.kind = particles::Kind::Position;
    u.index = index;
    u.point = point;
    u.position = {x, 1, 1};
    return u;
}
particles::Update ended(uint32_t index) {
    particles::Update u;
    u.kind = particles::Kind::Destroy;
    u.index = index;
    return u;
}
const char* const kCarry = souls::data::kCarryParticle;
} // namespace

GK_TEST(63, "souls: the carry particle's control point as a pile") {
    check(souls::from_point(1) == Pile{Known::Exact, 0}, "1 is none");
    check(souls::from_point(1.002f) == Pile{Known::Exact, 1}, "each soul is 1/500 of a point");
    const Pile mid = souls::from_point(3.022f);
    check(mid == Pile{Known::Exact, 1011}, "3.022 is 1011 souls", "%d", mid.souls);
    check(souls::from_point(4.998f) == Pile{Known::Exact, 1999}, "just under the clamp is exact");
    check(souls::from_point(5) == Pile{Known::AtLeast, 2000}, "the clamp is 2000 or more");
    check(souls::from_point(.5f).known == Known::No && souls::from_point(6).known == Known::No &&
              souls::from_point(std::nanf("")).known == Known::No,
          "outside the server's range, or not a number, is unknown");
    check(std::fabs(souls::bag_radius(2) - 2 * souls::data::kBagRadius) < 1e-4f, "a bag's sphere grows with its scale");
}

GK_TEST(63, "souls: what a kill drops") {
    const int m0 = souls::bag_minimum(0), m10 = souls::bag_minimum(10);
    check(m0 == souls::data::kDropMin && m10 == souls::data::kDropMin + 10 * souls::data::kDropPerMinute,
          "the bag minimum grows by the minute", "%d, %d", m0, m10);
    check(souls::drop({Known::Exact, 300}, 1000, 2) == Pile{Known::Exact, 300}, "the pile, under the balance");
    check(souls::drop({Known::Exact, 300}, 200, 2) == Pile{Known::Exact, 200}, "the balance, under the pile");
    check(souls::drop({Known::Exact, m10}, 5000, 10) == Pile{Known::Exact, 0}, "no more than the minimum drops no bag");
    check(souls::drop({Known::Exact, m10 + 1}, 5000, 10) == Pile{Known::Exact, m10 + 1}, "one over it does");
    check(souls::drop({Known::AtLeast, 2000}, 5000, 3) == Pile{Known::AtLeast, 2000}, "2000 or more, with more to spend");
    check(souls::drop({Known::AtLeast, 2000}, 1500, 3) == Pile{Known::Exact, 1500}, "2000 or more over 1500 spendable");
    check(souls::drop({}, 1000, 2).known == Known::No && souls::drop({Known::Exact, 300}, -1, 2).known == Known::No &&
              souls::drop({Known::Exact, 300}, 1000, -1).known == Known::No,
          "an unknown pile, balance or minute count is an unknown drop");
}

GK_TEST(63, "souls: the carry particle followed by its slot") {
    souls::clear();
    souls::apply(made(7, kCarry, 12));
    check(souls::carried(12).known == Known::No, "made, before its control point: unknown");
    souls::apply(moved(7, 0, 3));
    check(souls::carried(12).known == Known::No, "another control point says nothing");
    souls::apply(moved(7, 1, 1.5f));
    check(souls::carried(12) == Pile{Known::Exact, 250}, "control point 1 is the pile");
    souls::apply(moved(8, 1, 3));
    check(souls::carried(12) == Pile{Known::Exact, 250} && souls::carried(8).known == Known::No,
          "another slot's control point isn't this one's");
    souls::apply(made(3, "particles/abilities/some_cast.vpcf", 12));
    check(souls::carried(12) == Pile{Known::Exact, 250}, "another particle on the hero leaves it");
    souls::apply(ended(7));
    check(souls::carried(12).known == Known::No, "destroyed: unknown (hidden, or ran out)");

    souls::apply(made(9, kCarry, 12));
    souls::apply(moved(9, 1, 5));
    check(souls::carried(12) == Pile{Known::AtLeast, 2000}, "made again, at the clamp");
    souls::apply(made(9, "particles/abilities/some_cast.vpcf", 40));
    check(souls::carried(12).known == Known::No, "its slot made into another particle ends it");

    souls::apply(made(11, kCarry, 12));
    souls::apply(moved(11, 1, 1.2f));
    particles::Update named;
    named.kind = particles::Kind::Named;
    named.index = 0;
    named.entity = 12;
    named.name = particles::hash(kCarry);
    souls::apply(named);
    check(souls::carried(12).known == Known::No, "a named destroy on the hero ends it");

    souls::apply(made(13, kCarry, 12));
    souls::apply(moved(13, 1, 1.2f));
    particles::Update involving;
    involving.kind = particles::Kind::Involving;
    involving.index = 0;
    involving.entity = 12;
    souls::apply(involving);
    check(souls::carried(12).known == Known::No, "a destroy of everything on the hero ends it");

    souls::apply(made(14, kCarry, 12));
    souls::apply(made(15, kCarry, 20));
    souls::apply(moved(14, 1, 1.1f));
    souls::apply(moved(15, 1, 1.4f));
    const souls::Counts n = souls::counts();
    check(souls::carried(12) == Pile{Known::Exact, 50} && souls::carried(20) == Pile{Known::Exact, 200} &&
              n.carried == 2 && n.known == 2,
          "two heroes at once", "%d carried, %d known", n.carried, n.known);
    souls::clear();

    // The way the game's messages reach it: through game/particles.
    particles::apply(made(21, kCarry, 30), 1);
    particles::apply(moved(21, 1, 2), 1.1);
    check(souls::carried(30) == Pile{Known::Exact, 500}, "fed by game/particles' messages");
    particles::apply(ended(21), 1.2);
    check(souls::carried(30).known == Known::No, "and ended by them");
    souls::clear();
    particles::clear();
}

GK_TEST(63, "rules: whole match minutes") {
    check(rules::whole_minutes(5, 6, 100, 500) == 0, "before the pre-game wait: 0");
    check(rules::whole_minutes(7, 6, 100, 159) == 0, "59 s in: 0");
    check(rules::whole_minutes(7, 6, 100, 160) == 1, "60 s in: 1");
    check(rules::whole_minutes(7, 6, 100, 100 + 3599) == 59, "a minute short of an hour: 59");
    check(rules::whole_minutes(7, 6, 100, 50) == 0, "a clock before the start: 0");
    check(rules::whole_minutes(7, 6, std::nanf(""), 500) == -1 && rules::whole_minutes(7, 6, 100, 0) == -1,
          "no start or no clock: unknown");
}
