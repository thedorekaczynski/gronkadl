#include "game/screen.h"
#include "core/clock.h"
#include "game/los.h"
#include <algorithm>

namespace gk::game {

namespace {

bool bounds_rect(const Frame& f, V3 origin, V3 mins, V3 maxs, Rect& out) {
    return box_to_screen(f, origin + mins, origin + maxs, out);
}

// Only parts that don't swing set the box, or it breathes as limbs move.
// Height runs from the feet to the top of
// the skull: the head point plus a tenth of its height for the skull above it,
// so it follows crouching and sliding. Width and centre come from the
// collision hull, which turns with nothing: not limbs, not which way the hero
// faces.
bool body_rect(const Frame& f, const Hero& h, Rect hull, Rect& out) {
    if (!h.has_head) return false;
    const float tall = h.head.z - h.origin.z;
    if (tall < 8) return false;   // a head at the feet: the rig is wrong, keep the hull
    Point top, feet;
    if (!to_screen(f, h.head + V3{0, 0, tall * .1f}, top) || !to_screen(f, h.origin, feet)) return false;
    if (feet.y - top.y < 1) return false;
    out = {hull.x, top.y, hull.w, feet.y - top.y};
    return true;
}

} // namespace

bool hero_rect(const Frame& f, const Hero& h, Fit fit, Rect& out) {
    if (!f.view) return false;
    Rect hull;
    if (!bounds_rect(f, h.origin, h.mins, h.maxs, hull)) return false;
    if (fit == Fit::Body && body_rect(f, h, hull, out)) return true;
    out = hull;
    return true;
}

bool unit_rect(const Frame& f, const Unit& u, Rect& out) {
    if (!f.view) return false;
    const bool flat = u.maxs.x - u.mins.x < 1 || u.maxs.z - u.mins.z < 1;
    if (!flat) return bounds_rect(f, u.origin, u.mins, u.maxs, out);
    constexpr float r = 8;
    return bounds_rect(f, u.origin, {-r, -r, -r}, {r, r, r}, out);
}

float range_to(const World& w, V3 p) { return w.local.valid ? distance(w.local.origin, p) : 0; }

Sight sight(const Hero& h) {
    if (h.dormant) return Sight::Lost;
    return los::hero(h.handle, now()) == los::Seen::Hidden ? Sight::Hidden : Sight::Seen;
}

} // namespace gk::game
