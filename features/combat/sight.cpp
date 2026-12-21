#include "features/combat/sight.h"
#include "game/convars.h"
#include "game/world.h"

namespace gk::combat::sight {

using game::los::Part;
using game::los::Seen;

bool available(const char** why) {
    if (game::los::ready()) return true;
    if (why) *why = game::los::status().why;
    return false;
}

bool see(const game::World& w, Target& t, Point chosen, bool allow_head) {
    if (t.kind != Kind::Hero) return game::los::check(t.handle, Part::Center, t.point) == Seen::Visible;
    if (t.index < 0 || t.index >= w.heroes) return false;
    const game::Hero& h = w.hero[t.index];
    // A hexed hero's point is the middle of the form whatever was chosen
    // (point_on), and any of its bones that shows will do: none is a head.
    const bool form = h.form;
    const Part first = form                      ? Part::Aim
                       : chosen == Point::Head   ? Part::Head
                       : chosen == Point::Chest  ? Part::Chest
                       : chosen == Point::Pelvis ? Part::Pelvis
                                                 : Part::Aim;
    if (form) allow_head = true;
    if ((allow_head || !t.head) && game::los::check(t.handle, first, t.point) == Seen::Visible) return true;
    // Chest first, the largest part; then the head, which is what still
    // shows over a low wall; then the pelvis, which shows under an overhang.
    const struct { Part part; V3 at; bool head; } other[] = {
        {Part::Chest, h.chest, false}, {Part::Head, h.head, true}, {Part::Pelvis, h.pelvis, false}};
    for (const auto& o : other) {
        if (o.part == first || (o.head && !allow_head)) continue;
        if (game::los::check(t.handle, o.part, o.at) == Seen::Visible) {
            t.point = o.at;
            t.head = o.head && !form;
            return true;
        }
    }
    return false;
}

int keep_visible(const game::World& w, Target* t, int n, Point chosen) {
    int k = 0;
    for (int j = 0; j < n; ++j)
        if (see(w, t[j], chosen)) t[k++] = t[j];
    return k;
}

int filter(const game::World& w, Target* t, int n, Point chosen, Rule rule, const char** note) {
    if (!rule.visible_only) return n;
    const char* why = nullptr;
    if (!available(&why)) {
        if (note) *note = rule.without == Without::Allow ? "Line of sight isn't ready: whatever the server sends counts"
                                                         : "Line of sight isn't ready";
        return rule.without == Without::Allow ? n : 0;
    }
    const int k = keep_visible(w, t, n, chosen);
    if (note && n && !k) *note = "Every target is behind cover";
    return k;
}

V3 shot_start(V3 camera, V3 eye, V3 dir, float forward_offset) {
    const V3 to_eye = eye - camera;
    const float n = length(to_eye);
    if (!(n > 1e-3f) || !std::isfinite(n)) return camera;
    return camera + dir * (dot(dir, to_eye) / n * (n + forward_offset));
}

Seen shot_path(V3 camera, V3 player_eye, V3 aim, V3 impact, uint32_t target) {
    const float view = distance(camera, impact), reach = distance(player_eye, impact), far = distance(camera, aim);
    if (!(view > 0 && reach > 0 && far > 0) || !std::isfinite(view) || !std::isfinite(reach) || !std::isfinite(far))
        return Seen::Unknown;
    // The impact is where the target will be. A trace that stops on its
    // body where it is now proves the path only when that is the impact's
    // own spot; one running away from you leaves the impact past its body,
    // where a wall can stand unseen.
    constexpr float kNear = 48;
    const Seen front = game::los::segment(player_eye, impact, target, kNear);
    if (front != Seen::Visible || distance(camera, player_eye) == 0) return front;
    const V3 start = shot_start(camera, player_eye, (aim - camera) * (1 / far),
                                game::convars::get_or("citadel_shoot_forward_offset", 35));
    const V3 level{player_eye.x, player_eye.y, start.z};
    if (distance(level, start) > .5f) {
        float reached = -1;
        if (!game::los::fraction(level, start, reached)) return Seen::Unknown;
        if (reached < .999f) return Seen::Hidden;
    }
    return game::los::segment(camera, impact, target, kNear);
}

Seen along(const Target& t, V3 eye, V3 dir, float distance) {
    // Where the ray enters the target's whole box (the region trigger tests
    // is smaller and sits inside it), two units in: reaching that point
    // means nothing stood between, whatever the engine names as hit.
    float d = 0;
    if (!game::ray_box(eye, dir, t.lo, t.hi, &d) || d > distance) d = distance;
    return game::los::check(t.handle, Part::Aim, eye + dir * (d + 2));
}

} // namespace gk::combat::sight
