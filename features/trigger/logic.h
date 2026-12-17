// features/trigger/logic.h - trigger's decisions, pure, with time passed in:
// what is under the crosshair, and when to press and release.
#pragma once
#include "features/combat/targets.h"

namespace gk::trigger {

// The candidate the crosshair's ray meets first, testing each box shrunk to
// `region` (0..1) about its centre; -1 for none. A box smaller than 16 units
// (an orb's) is tested as 16, so a pickup can be hit at all. `distance`: how
// far along the ray it enters that box (the point line of sight is checked to).
int under(const combat::Target* t, int n, V3 eye, game::Angles view, float region, float* distance = nullptr);

// `t` where a bullet fired now finds it: its box moved by how far the target
// goes before the bullet gets there (`moved`), and raised by how far the
// bullet has dropped by then (`drop`), so that the crosshair's straight ray
// stands in for the bullet's curve.
combat::Target ahead(const combat::Target& t, V3 moved, float drop);

struct Rules {
    double reaction = .1;    // a target must be under the crosshair this long first
    double interval = .09;   // between presses
    double hold = .04;       // a press lasts this long
};

enum class Act { None, Press, Release };

class Clicker {
public:
    // One tick. `target`: the handle under the crosshair, 0 for none.
    // `allowed`: the gate passed, the key (if required) is held and the
    // player isn't firing by hand. The action is assumed done; if it wasn't,
    // call undo().
    Act step(uint32_t target, bool allowed, double now, const Rules& r);
    void undo(Act a);
    bool down() const { return down_; }
    long presses() const { return presses_; }
    const char* why() const { return why_; }

private:
    bool down_ = false;
    double down_at_ = 0, last_ = -1, seen_at_ = 0;
    uint32_t seen_ = 0;
    long presses_ = 0;
    const char* why_ = "idle";
};

} // namespace gk::trigger
