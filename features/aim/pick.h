// features/aim/pick.h - which target aim works on, held across commands.
//
// Pure, with time passed in, so tests replay whole engagements:
//   - while the key isn't active nothing is held: the best candidate is a
//     preview (the overlay's marker), never a commitment;
//   - pressing commits to the best candidate, and that target is kept while
//     it stays a candidate, whatever else comes closer. Retention isn't a
//     preference: without it the pick is a per-command argmin, and each
//     change restarts the aim's path, which reads as jitter;
//   - a held target that briefly drops out (dormant for a moment, out of
//     the cone) pauses aim rather than handing the lock to whoever crosses;
//     after `loss` seconds it is let go and the next press picks again.
#pragma once
#include "features/combat/targets.h"

namespace gk::aim {

enum Priority : int { ByCrosshair, ByLowestHealth, ByHighestHealth };

struct PickRules {
    Priority priority = ByCrosshair;
    double loss = .12;           // seconds a held target may be missing
    // Mouse aim's two extra rules, both off for silent aim:
    float acquire = 180;         // degrees: a NEW target must be this near the crosshair; a held one is exempt
    double dwell = 0;            // seconds a replacement must stay best before it takes over, after a
                                 // target was lost mid-press (the first target of a press is immediate)
};

class Picker {
public:
    // The candidate to aim at, an index into `t`, or -1 (see why()).
    int choose(const combat::Target* t, int n, bool active, double now, const PickRules& rules);
    void reset();
    uint32_t held() const { return held_; }
    // Why the last choose() returned what it did, for the page.
    const char* why() const { return why_; }

private:
    uint32_t held_ = 0;
    double seen_ = 0;
    bool had_ = false;            // something was held during this press
    uint32_t pending_ = 0;        // the replacement waiting out the dwell
    double pending_at_ = 0;
    const char* why_ = "idle";
};

// Whether `a` is a better new target than `b` under `p`. Equal health falls
// back to the crosshair; equal distance to the handle, so the order the world
// lists them in can't make the choice flicker.
bool better(const combat::Target& a, const combat::Target& b, Priority p);

} // namespace gk::aim
