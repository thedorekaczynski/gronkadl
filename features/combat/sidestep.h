#pragma once
// features/combat/sidestep - which way and when to dash out of a straight
// shot or a fixed impact area.
//
// The dash: a hero dashes the way their movement keys point, relative to
// where they look, so there are eight ways (forward, back, the sides and the
// diagonals). It goes its distance over its duration along a linear curve
// (the game's m_groundDashPositionCurve), starting a server tick or two
// after the press. Where you are at each moment is then the path you are on
// until the dash starts, plus the dash's share of its distance.
//
// Each way is flown against the projectile, a tick at a time, from now until
// it is spent or past you: the closest it gets to your body (a capsule), less
// both radii, is that way's room. A way clears it when the room stays above
// `spare` the whole time. The way with the most room is picked; on equal
// room, the one closest to straight sideways of the projectile's flight.
//
// The command planner compares the available exits now and after a short
// wait. A wide impact can need most of a dash. Pure.
#include "core/base.h"
#include "features/combat/incoming.h"
#include "features/combat/threats.h"

namespace gk::combat::sidestep {

struct Dash {
    float distance = 394;          // units: EGroundDashDistanceInMeters 10
    float duration = .68f;         // seconds: EGroundDashDuration (0.62 to 0.72 by hero)
    float start = 2 / 64.f;        // seconds from the press until it moves you
    // How much shorter a slow may make it, 0 to 1. A way is then counted at
    // all lengths in that interval. Active sources bound the
    // loss across upgrade levels. Air dashes aren't cut.
    float cut = 0;
    // Consider a second dash in the same direction after the first ends.
    // Only the first press is committed. The next needs a fresh decision.
    bool twice = false;
};

// Where you are and how you move, now.
struct Me {
    V3 feet{};
    V3 velocity{};                 // current velocity, including climb and descent
    float yaw = 0;                 // degrees: where you look, which the keys are relative to
    incoming::Body body;
};

// One way to dash: the keys, and the direction they make in the world.
struct Way {
    float forward = 0, left = 0;   // Command::set_move's, each -1, 0 or 1
    V3 dir{};                      // unit, flat
};
// The eight ways for a view yaw, forward first, counter-clockwise.
void ways(float yaw, Way out[8]);
const char* way_name(int i);
// Direction of planar travel relative to the view when the dash was pressed.
// -1 for no measurable direction.
int travel_way(float yaw, V3 travel);

// Extra clearance for the outer corners and two ticks of dash travel.
float margin(const Me& me, const Dash& dash, float tick);
// Direction the last completed command would give a dash.
V3 movement(float yaw, float forward, float left);

// The least room, in units, between `d`'s line and your body if you dash
// along `dir` now (`dir` zero: no dash), from now until the projectile is
// spent or 3 s have passed. Negative: it touches you. A danger with no line
// gives -1e9.
float room(const threats::Danger& d, const Me& me, const Dash& dash, V3 dir);

struct Pick {
    bool clears = false;           // some way keeps `spare` units of room
    int way = -1;                  // into the eight ways
    float room = 0;                // that way's
    float standing = 0;            // the room if you don't dash
    bool prepare = false;          // set movement this command, check again before pressing
};
// The best of the eight ways against `d`.
Pick best(const threats::Danger& d, const Me& me, const Dash& dash, float spare);
// The best against all of `d` at once: a way's room is its least against
// any of them, so dashing out of one never steps into another. `standing`
// is the least room standing still.
Pick best(const threats::Danger* const* d, int n, const Me& me, const Dash& dash, float spare, unsigned allowed = 255);

// Drop timed areas a dash cannot clear from a mixed set, in place.
int reachable(const threats::Danger** d, int n, const Me& me, const Dash& dash, float spare);

// Wait while another decision is possible with the same clearance margin.
bool commit(const threats::Danger* const* d, int n, const Me& me, const Dash& dash, float spare,
            float tick, Pick& out, unsigned allowed = 255);

// Whether `d` calls for a dash now: it has a line, it touches you if you
// don't, and it touches you no later than `early` seconds after the dash
// starts (sooner than that, the caster could still aim again).
bool calls(const threats::Danger& d, const Me& me, const Dash& dash, float early);

// Whether to dash now against `d` alone: it calls for one and some way
// clears it.
bool due(const threats::Danger& d, const Me& me, const Dash& dash, float early, float spare, Pick& out);

} // namespace gk::combat::sidestep
