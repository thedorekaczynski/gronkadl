// features/trigger's decisions: what the crosshair's ray meets in the
// made-up match, and when a click is pressed and let go.
#include "features/trigger/logic.h"
#include "tools/scene.h"
#include "tools/tests/test.h"
#include <memory>

using namespace gk;
using namespace gk::test;
using trigger::Act;

namespace {
struct Seen {
    std::unique_ptr<game::World> w = std::make_unique<game::World>();
    scene::Camera cam = scene::camera();
    combat::Target t[64];
    int n = 0;
    Seen() {
        scene::build(*w);
        combat::Filter f;
        f.troopers = f.orbs = true;
        n = combat::gather(*w, cam.eye, {cam.pitch, cam.yaw}, f, t, 64);
    }
    // The candidate under a crosshair looking at `p`, or nullptr.
    const combat::Target* at(V3 p, float region = .75f) const {
        game::Angles a;
        game::angles_to(cam.eye, p, a);
        const int i = trigger::under(t, n, cam.eye, a, region);
        return i >= 0 ? &t[i] : nullptr;
    }
};
} // namespace

GK_TEST(64, "trigger: what is under the crosshair") {
    const Seen s;
    const game::Hero& haze = s.w->hero[0];
    const combat::Target* hit = s.at(haze.chest);
    check(hit && hit->handle == haze.handle, "looking at Haze's chest: Haze");
    check(!s.at({2000, 0, 900}), "the sky: nothing");

    // The region: a point near the edge of the box counts at 1, not at .5.
    const V3 edge{haze.origin.x, haze.origin.y + haze.maxs.y * .85f, haze.chest.z};
    check(s.at(edge, 1.f) && !s.at(edge, .5f), "the box's edge is on target only with the whole box");

    // An orb's box is tiny; it is tested as 16 units, so it can be hit.
    const combat::Target* orb = nullptr;
    for (int i = 0; i < s.n; ++i) if (s.t[i].kind == combat::Kind::Orb) { orb = &s.t[i]; break; }
    check(orb && s.at(orb->point) && s.at(orb->point)->handle == orb->handle, "a soul orb can be hit");

    // Two boxes on one ray: the nearer.
    combat::Target two[2];
    two[0].handle = 1; two[0].lo = {400, -20, 0}; two[0].hi = {440, 20, 80};
    two[1].handle = 2; two[1].lo = {200, -20, 0}; two[1].hi = {240, 20, 80};
    check(trigger::under(two, 2, {0, 0, 40}, {0, 0}, 1) == 1, "two on one line: the nearer one");
}

GK_TEST(64, "trigger: a runner is on target where the bullet meets it") {
    // A slow bullet (2000 u/s, 640 u/s² of drop) at a hero 2000 u ahead
    // running sideways at 300 u/s: a second of flight, 300 u of run, 320 u
    // of drop at the meeting.
    combat::Target r;
    r.handle = 7;
    r.point = {2000, 0, 40};
    r.lo = {1984, -16, 0};
    r.hi = {2016, 16, 80};
    const V3 eye{0, 0, 40};
    const float drop = 320;
    const combat::Target led = trigger::ahead(r, {0, 300, 0}, drop);
    check(led.point.y == 300 && led.point.z == 40 + drop && led.lo.y == 284 && led.hi.z == 80 + drop,
          "the box moves with the run and up by the drop");
    // The crosshair on the runner itself: on target unled, not once led.
    game::Angles on_him;
    game::angles_to(eye, r.point, on_him);
    check(trigger::under(&r, 1, eye, on_him, 1) == 0, "unled, the crosshair on him is on target");
    check(trigger::under(&led, 1, eye, on_him, 1) < 0, "led, the same crosshair misses: the bullet arrives late and low");
    // The crosshair where he'll be, raised by the drop: on target once led.
    game::Angles ahead_of_him;
    game::angles_to(eye, led.point, ahead_of_him);
    check(trigger::under(&led, 1, eye, ahead_of_him, 1) == 0, "led, the crosshair ahead and above him is on target");
    check(trigger::under(&r, 1, eye, ahead_of_him, 1) < 0, "unled, that crosshair would wait");
}

GK_TEST(64, "trigger: when it clicks") {
    trigger::Clicker k;
    const trigger::Rules r;   // .1 s reaction, .09 s interval, .04 s hold
    check(k.step(5, true, 0, r) == Act::None, "a new target waits out the acquisition delay");
    check(k.step(5, true, .05, r) == Act::None, "still waiting");
    check(k.step(5, true, .1, r) == Act::Press && k.down(), "then presses");
    check(k.step(5, true, .12, r) == Act::None, "and holds the press");
    check(k.step(5, true, .14, r) == Act::Release && !k.down(), "for 40 ms, then lets go");
    check(k.step(5, true, .16, r) == Act::None, "not again within the click interval");
    check(k.step(5, true, .19, r) == Act::Press, "and again after it");

    check(k.step(5, false, .2, r) == Act::Release, "not allowed any more (menu, key, firing by hand): it lets go");
    check(k.step(6, true, .21, r) == Act::None, "a different target starts the delay over");
    check(k.step(6, true, .32, r) == Act::Press, "and is clicked after it");
    k.undo(Act::Press);
    check(!k.down() && k.presses() == 2, "a click that couldn't be sent isn't counted");

    trigger::Clicker held;
    held.step(5, true, 0, r);
    held.step(5, true, .1, r);
    const Act a = held.step(5, true, .2, r);
    held.undo(a);
    check(a == Act::Release && held.down(), "a release that couldn't be sent is still owed");
    check(held.step(0, true, .21, r) == Act::Release, "and is tried again next tick");
}
