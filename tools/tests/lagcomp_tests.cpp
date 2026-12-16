// tools/tests/lagcomp_tests.cpp - the server's rewind rules (game/lagcomp),
// the window found in the installed server.dll, and each hero's history
// (features/combat/history).
#include "core/mem.h"
#include "features/combat/backtrack.h"
#include "features/combat/history.h"
#include "game/lagcomp.h"
#include "game/layout.h"
#include "game/server.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace lc = gk::game::lagcomp;
namespace hist = gk::combat::history;
namespace server = gk::game::server;
namespace L = gk::game::layout;

namespace {
lc::Rules sandbox() {
    lc::Rules r;
    r.known = true;
    r.interval = 1 / 64.f;
    r.window = .2f;
    r.max_unlag = 1;
    r.lerp = 0;
    r.behind = 3;
    return r;
}

game::World two_heroes(V3 a, V3 b) {
    game::World w;
    w.in_match = true;
    w.heroes = 2;
    w.hero[0].handle = 0x101;
    w.hero[1].handle = 0x202;
    w.hero[0].origin = a;
    w.hero[1].origin = b;
    for (int i = 0; i < 2; ++i) {
        w.hero[i].alive = true;
        w.hero[i].mins = {-16, -16, 0};
        w.hero[i].maxs = {16, 16, 72};
    }
    return w;
}
} // namespace

GK_TEST(103, "lagcomp: how far back a command may go") {
    lc::Rules r = sandbox();
    // 0.2 s is 12.8 ticks: 12 whole, less 3 behind, less a margin of 2.
    check(lc::deepest(r) == 7, "the sandbox's window", "%d", lc::deepest(r));
    check(lc::deepest(r, 0) == 9, "no margin", "%d", lc::deepest(r, 0));
    r.max_unlag = .1f;   // 6.4 ticks
    check(lc::deepest(r) == 1, "sv_maxunlag tighter than the window", "%d", lc::deepest(r));
    r = sandbox();
    r.behind = 12;
    check(lc::deepest(r) == 0, "already at the window's edge: none", "%d", lc::deepest(r));
    r = sandbox();
    r.known = false;
    check(lc::deepest(r) == 0, "unknown rules: none");
}

GK_TEST(103, "lagcomp: the tick the others are put back to") {
    lc::Rules r = sandbox();
    check(lc::target(r, 1000) == 999, "a tick before the command's, with no lerp");
    r.lerp = 2 / 64.f;
    check(lc::target(r, 1000) == 997, "less the lerp in ticks");
    r.lerp = 1.5f / 64.f;
    check(lc::target(r, 1000) == 997, "the lerp rounded to the nearest tick");
}

GK_TEST(103, "lagcomp: the window found in the installed server.dll") {
    Image img;
    if (!img.load_server()) { skip("no installed Deadlock server.dll found"); return; }
    const server::Shapes s = server::find(img.m);
    check(s.rewind_window > .05f && s.rewind_window < 1.f, "a fraction of a second", "%.3f", s.rewind_window);
    printf("        rewind window %.3f s\n", s.rewind_window);
    img.duplicate();
    const uintptr_t at = mem::find_in(img.c.base, img.c.size, L::kRewindWindowSig);
    check(at != 0, "the test is in the copy");
    if (!at) return;
    *(int32_t*)(at + L::kRewindWindowMs) = 100;
    const server::Shapes half = server::find(img.c);
    check(std::fabs(half.rewind_window - .1f) < 1e-4f, "read from the test, not assumed", "%.3f", half.rewind_window);
    *(uint8_t*)(at + 1) = 0x55;   // andps -> andnps: the shape is gone
    const server::Shapes none = server::find(img.c);
    check(none.rewind_window < 0, "gone: unknown", "%.3f", none.rewind_window);
    check(none.ok() == s.ok(), "and the rest of the server still found");
}

GK_TEST(103, "history: each hero kept by the command's tick") {
    hist::clear();
    for (int t = 100; t < 110; ++t) hist::record(two_heroes({(float)t, 0, 0}, {0, (float)-t, 0}), t);
    hist::Record r;
    check(hist::at(0x101, 105, r) && r.origin.x == 105 && r.tick == 105, "the first hero at 105");
    check(hist::at(0x202, 100, r) && r.origin.y == -100, "the second at 100");
    check(r.lo.z == 0 && r.hi.z == 72 && r.lo.y == -116, "its box in world space", "%.0f %.0f %.0f", r.lo.y, r.lo.z, r.hi.z);
    check(!hist::at(0x101, 99, r), "nothing before the first");
    check(!hist::at(0x101, 110, r), "nothing after the last");
    check(!hist::at(0x303, 105, r), "nothing for another");
    // A second later the ring has wrapped: 100's slot now holds 164.
    hist::record(two_heroes({164, 0, 0}, {0, 0, 0}), 100 + hist::kTicks);
    check(!hist::at(0x101, 100, r), "an overwritten tick is gone");
    check(hist::at(0x101, 164, r) && r.origin.x == 164, "the new one is there");
}

GK_TEST(103, "history: only the living, sent heroes") {
    hist::clear();
    game::World w = two_heroes({1, 0, 0}, {2, 0, 0});
    w.hero[0].dormant = true;
    w.hero[1].alive = false;
    hist::record(w, 50);
    hist::Record r;
    check(!hist::at(0x101, 50, r), "a dormant one isn't kept: where it was last seen isn't where it is");
    check(!hist::at(0x202, 50, r), "a dead one isn't kept");
    w.in_match = false;
    w.hero[0].dormant = false;
    w.hero[1].alive = true;
    hist::record(w, 51);
    check(!hist::at(0x101, 51, r), "nothing outside a match");
}

GK_TEST(103, "backtrack: the shot is aimed at the record its landing is judged by") {
    hist::clear();
    // A hero walking +x at 5 u a tick, 1000 u from the eye.
    for (int t = 200; t <= 220; ++t) hist::record(two_heroes({1000.f + 5 * (t - 200), 0, 0}, {0, 0, 0}), t);
    game::World w = two_heroes({1100, 0, 0}, {0, 0, 0});
    const V3 eye{0, 0, 50};
    // 128000 u/s is 2000 u a tick: about 1075 u away, one tick of flight.
    const auto s = gk::combat::backtrack::at(w.hero[0], {1100, 0, 50}, eye, 128000, 1 / 64.f, 220, 6);
    check(s.ok && s.flight == 1, "one tick of flight", "%d", s.flight);
    check(s.shown == 215, "shown on 220 + 1 - 6", "%d", s.shown);
    check(s.point.x == 1075 && s.point.z == 50, "where its chest was then", "%.0f %.0f", s.point.x, s.point.z);
    check(s.offset.x == -25, "and how far that is from now", "%.0f", s.offset.x);
    // A slow bullet: 8 ticks of flight is more than 6 back, a forecast.
    const auto slow = gk::combat::backtrack::at(w.hero[0], {1100, 0, 50}, eye, 8000, 1 / 64.f, 220, 6);
    check(!slow.ok, "a flight longer than the shift isn't backtracked");
    // The flight counted to where it was, not to where it is: 64000 u/s is
    // two ticks to about 1075 u, so shown on 220 + 2 - 6.
    const auto two = gk::combat::backtrack::at(w.hero[0], {1100, 0, 50}, eye, 64000, 1 / 64.f, 220, 6);
    check(two.ok && two.flight == 2 && two.shown == 216, "two ticks of flight", "%d %d", two.flight, two.shown);
    // Older than the history holds.
    const auto old = gk::combat::backtrack::at(w.hero[0], {1100, 0, 50}, eye, 128000, 1 / 64.f, 220, 30);
    check(!old.ok, "no record that far back");
    const auto none = gk::combat::backtrack::at(w.hero[0], {1100, 0, 50}, eye, 128000, 1 / 64.f, 220, 0);
    check(!none.ok, "no shift: not a moved shot");
}

GK_TEST(103, "backtrack: never across a teleport") {
    hist::clear();
    // Walking, then 600 u in one tick at 215, then walking again.
    for (int t = 200; t <= 220; ++t) {
        const float x = 1000.f + 5 * (t - 200) + (t >= 215 ? 600 : 0);
        hist::record(two_heroes({x, 0, 0}, {0, 0, 0}), t);
    }
    check(hist::continuous(0x101, 200, 214), "a walk is continuous");
    check(!hist::continuous(0x101, 210, 220), "a teleport between isn't");
    check(hist::continuous(0x101, 215, 220), "after it is again");
    check(!hist::continuous(0x101, 150, 220), "nothing from a tick not held");
    game::World w = two_heroes({1700, 0, 0}, {0, 0, 0});
    const V3 eye{0, 0, 50};
    const auto across = gk::combat::backtrack::at(w.hero[0], {1700, 0, 50}, eye, 1e6f, 1 / 64.f, 220, 7);
    check(!across.ok, "a shot at a record before the teleport isn't made");
    const auto after = gk::combat::backtrack::at(w.hero[0], {1700, 0, 50}, eye, 1e6f, 1 / 64.f, 220, 4);
    check(after.ok && after.shown == 217, "one after it is", "%d", after.shown);
}

GK_TEST(103, "backtrack: the hold lasts until the bullet lands") {
    gk::combat::backtrack::Shot s;
    s.ok = true;
    s.shift = 6;
    s.flight = 2;
    gk::combat::backtrack::Hold h;
    check(!h.active(100), "nothing held at first");
    h.fired(0x101, s, 100);
    check(h.active(100) && h.active(106) && !h.active(107), "the shot's command, its 2 ticks of flight and 4 more");
    h.fired(0x101, s, 104);
    check(h.active(110) && !h.active(111), "a later shot extends it");
    h.clear();
    check(!h.active(104), "cleared");
}

GK_TEST(103, "history: a point moved to a record") {
    game::World w = two_heroes({100, 0, 0}, {0, 0, 0});
    hist::Record r;
    r.origin = {40, 10, 0};
    const V3 chest = hist::moved({100, 0, 50}, w.hero[0], r);
    check(chest.x == 40 && chest.y == 10 && chest.z == 50, "the body shifted by its feet", "%.0f %.0f %.0f", chest.x,
          chest.y, chest.z);
}
