#pragma once
// Heavy dash motion. The attack checks use combat/incoming for both
// observed server dashes and those timed from sound.
#include "features/combat/incoming.h"
#include "features/parry/heard.h"

namespace gk::parry::lunge {

float speed(float t, bool air = false);
float turn_scale(float fraction);
float duration();
float travel_of(const game::Hero& h);

struct Attacker {
    V3 feet{}, velocity{}, center{0, 0, 36};
    float view_yaw = 0, pitch = 0;
    float t = 0;           // seconds into the lunge at the snapshot, negative while charging
    float travel = 1;
    float reach = 0;       // zero selects the base property
    bool air = false;
    V3 dash_dir{};         // stored launch direction (air) or current goal (ground)
};

// From the snapshot through the last step of the movement curve.
bool path(const Attacker& a, float tick, combat::Track& out);

struct Target {
    V3 feet{}, velocity{};
    combat::incoming::Body body{};
    // The attacker's other enemies its dash can touch first (incoming.h,
    // Other), on the attacker's snapshot clock.
    const combat::incoming::Other* others = nullptr;
    int others_n = 0;
};

struct Verdict {
    bool reachable = false;
    float trigger = -1, end = 0;
    combat::incoming::Impact impact{};
    uint32_t stopped_by = 0;   // another body its dash ends on first, the strike from there missing us
    float stopped_at = 0;
};
Verdict predict(const Attacker& a, const Target& me, float tick);

// From a sound's arrival and the latest pawn snapshots to the hit window
// at command arrival. The caller still checks the path against the map.
// Nothing coming with `stopped_by` set: the dash ends on that body first.
combat::incoming::Danger from_sound(const Heard& cue, Attacker at, Target me, double now, float rtt,
                                    float delay_max, float tick);

} // namespace gk::parry::lunge
