// features/combat/sight: the one way combat features ask line of sight. Over
// the made-up world in fake_los.h: a hero in the open, one whose head shows
// over a low wall, one fully behind a wall.
#include "features/combat/sight.h"
#include "features/trigger/logic.h"
#include "game/world.h"
#include "tools/tests/fake_los.h"
#include "tools/tests/test.h"
#include <cstdio>
#include <memory>

using namespace gk;
using namespace gk::test;
namespace sight = gk::combat::sight;
using AimAt = gk::combat::Point;   // gk::Point is a screen point

namespace {

const V3 kEye{0, 0, 100};

struct Match {
    std::unique_ptr<game::World> w = std::make_unique<game::World>();
    Match() {
        fake::reset();
        // Just in front of HeadOnly, 66 high: the ray to its head (75) clears
        // it at ~77, the ray to its chest (55) meets it at ~60.
        fake::wall({900, 700, 0}, {920, 1100, 66});
        w->in_match = true;
        w->local.valid = true;
        w->local.pawn = 1;
        add(7, "Open", {1000, 300, 0});
        add(8, "HeadOnly", {1000, 900, 0});
        add(9, "Covered", {1000, -300, 0});   // behind the big wall
        fake::attach_ready(kEye);
    }
    void add(uint32_t handle, const char* name, V3 feet) {
        game::Hero& h = w->hero[w->heroes++];
        h.handle = handle;
        h.alive = h.enemy = h.known = h.has_head = h.has_body = true;
        h.health = h.max_health = 500;
        h.origin = feet;
        h.mins = {-16, -16, 0};
        h.maxs = {16, 16, 80};
        h.head = feet + V3{0, 0, 75};
        h.chest = feet + V3{0, 0, 55};
        h.pelvis = feet + V3{0, 0, 38};
        snprintf(h.name, sizeof h.name, "%s", name);
        fake::target(handle, feet);
    }
    int gather(combat::Target* t, AimAt p) const {
        combat::Filter f;
        f.point = p;
        f.half_fov = 90;
        return combat::gather(*w, kEye, {0, 0}, f, t, 16);
    }
    static const combat::Target* find(const combat::Target* t, int n, uint32_t handle) {
        for (int i = 0; i < n; ++i) if (t[i].handle == handle) return &t[i];
        return nullptr;
    }
};

} // namespace

GK_TEST(86, "combat sight: covered points move to a visible part") {
    const Match m;
    combat::Target t[16];
    const int n = m.gather(t, AimAt::Chest);
    check(n == 3, "three heroes in view", "%d", n);
    const int k = sight::keep_visible(*m.w, t, n, AimAt::Chest);
    check(k == 2, "the one fully behind the wall is dropped", "%d kept", k);
    const combat::Target* open = Match::find(t, k, 7);
    const combat::Target* over = Match::find(t, k, 8);
    check(open && !open->head && open->point.z == 55, "in the open: aimed where asked (the chest)");
    check(over && over->head && over->point.z == 75, "chest behind the low wall: moved onto the head that shows over it");

    combat::Target again[16];
    const int n2 = m.gather(again, AimAt::Chest);
    combat::Target* head_only = nullptr;
    for (int i = 0; i < n2; ++i) if (again[i].handle == 8) head_only = &again[i];
    check(head_only && !sight::see(*m.w, *head_only, AimAt::Chest, false),
          "and not visible at all when the head isn't allowed (the headshot limit)");
    game::los::reset();
}

GK_TEST(86, "combat sight: a camera peek does not clear the shot") {
    const Match m;
    const V3 point{1000, 300, 55}, eye{0, 0, 62};
    using game::los::Seen;
    check(sight::shot_path(kEye, eye, point, point, 7) == Seen::Visible, "both origins clear in the open");
    fake::wall({90, 10, 0}, {110, 45, 75});
    check(game::los::check(7, game::los::Part::Chest, point) == Seen::Visible &&
              sight::shot_path(kEye, eye, point, point, 7) == Seen::Hidden,
          "camera sees over cover but player cannot shoot");
    check(sight::shot_path(kEye, kEye, {1000, -20, 55}, {1000, -20, 55}, 7) == Seen::Hidden,
          "lead behind the corner is checked separately from the visible chest");
    fake::wall({90, 10, 80}, {110, 45, 125});
    check(sight::shot_path(kEye, {0, 110, 62}, point, point, 7) == Seen::Hidden,
          "player side clear but camera now blocked despite cached visibility");
    fake::world.nonsense = true;
    check(sight::shot_path(kEye, eye, point, point, 7) == Seen::Unknown, "a bad trace cannot clear a shot");
    game::los::reset();
}

GK_TEST(86, "combat sight: the bullet starts where the game starts it") {
    const Match m;
    using game::los::Seen;
    const V3 point{1000, 300, 55}, eye{100, 40, 70};
    check(sight::shot_path(kEye, eye, point, point, 7) == Seen::Visible, "nothing near the pawn: clear");
    const V3 dir = (point - kEye) * (1 / distance(kEye, point));
    const V3 start = sight::shot_start(kEye, eye, dir, 35);
    const float along = dot(start - kEye, dir);
    check(std::fabs(along - 142.4f) < .5f && distance(kEye + dir * along, start) < .01f,
          "on the camera's ray, past the pawn's eye by the forward offset", "%.1f along", along);
    // A post at the pawn's shoulder, between its eye and that point: the
    // camera and the eye both see the chest, but the bullet starts at the post.
    fake::wall({118, 39, 80}, {122, 42, 100});
    check(game::los::segment(eye, point, 7) == Seen::Visible && game::los::segment(kEye, point, 7) == Seen::Visible,
          "both lines to the chest are clear");
    check(sight::shot_path(kEye, eye, point, point, 7) == Seen::Hidden, "the shot's own start is blocked: no shot");
    game::los::reset();
}

GK_TEST(86, "combat sight: each feature's rule") {
    const Match m;
    combat::Target t[16];
    const int calls = fake::world.calls;
    int n = sight::filter(*m.w, t, m.gather(t, AimAt::Head), AimAt::Head, {false, sight::Without::Refuse});
    check(n == 3 && fake::world.calls == calls, "visible only off: everything, and nothing traced");

    game::los::reset();   // line of sight gone
    const char* note = nullptr;
    n = sight::filter(*m.w, t, m.gather(t, AimAt::Head), AimAt::Head, {true, sight::Without::Allow}, &note);
    check(n == 3 && note, "unavailable, permissive rule: whatever the server sends counts, and it says so", "%s",
          note ? note : "");
    note = nullptr;
    n = sight::filter(*m.w, t, m.gather(t, AimAt::Head), AimAt::Head, {true, sight::Without::Refuse}, &note);
    check(n == 0 && note, "unavailable, trigger's rule: nothing", "%s", note ? note : "");
}

GK_TEST(86, "combat sight: along the crosshair") {
    const Match m;
    combat::Target t[16];
    const auto at = [&](uint32_t handle, V3 p) {
        game::Angles a;
        game::angles_to(kEye, p, a);
        const int n = m.gather(t, AimAt::Chest);
        float d = 0;
        const int i = trigger::under(t, n, kEye, a, .75f, &d);
        if (i < 0 || t[i].handle != handle) return game::los::Seen::Unknown;
        return sight::along(t[i], kEye, game::forward(a), d);
    };
    check(at(7, {1000, 300, 50}) == game::los::Seen::Visible, "on a hero in the open: visible");
    check(at(9, {1000, -300, 50}) == game::los::Seen::Hidden, "lined up on one behind the wall: hidden");
    check(at(8, {1000, 900, 68}) == game::los::Seen::Visible, "on the head over the low wall: visible");
    check(at(8, {1000, 900, 30}) == game::los::Seen::Hidden, "on the same hero's legs behind it: hidden");
    game::los::reset();
}
