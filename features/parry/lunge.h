#pragma once
// features/parry/lunge - a heavy melee's lunge stepped forward a tick at a
// time, the way the server moves it (server.dll, the HoldMelee dash update,
// vtable slot 415 of CCitadel_Ability_HoldMelee), to say whether it can
// catch us and when. Pure. Numbers from melee_data.generated.h.
//
// How the server moves a heavy:
//   - its speed is the movement curve at the time since the lunge started,
//     times the attacker's melee travel scale (MODIFIER_VALUE_MELEE_TRAVEL_
//     DISTANCE_PERCENTAGE: Melee Charge +50 %, Crushing Fists +60 %, Runed
//     Gauntlets +150 %);
//   - its direction turns toward where the attacker is looking, at most
//     m_flHeavyMeleeMaxTurnRate degrees a second times the turn curve at the
//     fraction of the lunge gone (full for the first 60 %, then down to a
//     quarter): an attacker can steer a lunge onto you, or off you;
//   - it triggers on contact (an enemy within m_flCollisionDistance) or at
//     the curve's end, and hits who is within MeleeAttackLength and
//     MeleeHalfAngle in front of the attacker then.
//
// Two answers: the worst case (the attacker steers onto our path as hard
// as the turn limit allows and looks at us at the trigger) and the likely
// one (it keeps steering toward where it looks now). What the attacker
// looks at once it triggers isn't sent ahead, so the worst case decides
// whether a parry is worth it, and the likely one is reported.
#include "core/base.h"

namespace gk::parry::lunge {

// The heavy speed curve (units a second) at `t` seconds into the lunge,
// and the turn scale at fraction `f` of it.
float speed(float t);
float turn_scale(float f);
float duration();   // the lunge's timeout, seconds

struct Attacker {
    V3 feet{};              // at the moment a press sent now would land
    V3 velocity{};          // units a second
    float view_yaw = 0;     // degrees, where it looks
    float t = 0;            // seconds into the lunge then; negative: it starts in -t
    float travel = 1;       // the melee travel scale: 1 + the items' percentage / 100
    float reach = 0;        // the attack's length, units (0: the VData's)
};
struct Target {
    V3 feet{};
    V3 velocity{};
    float radius = 16;      // our hull's half width
};

struct Verdict {
    bool reachable = false; // it can catch us, steering as hard as it may
    bool likely = false;    // it catches us on its current heading
    float trigger = -1;     // seconds from then: the soonest it can trigger with us caught (worst case)
    float end = 0;          // seconds from then: the lunge's timeout
    float closest = 0;      // the closest it comes on its current heading, units
};
// `tick` is the step, seconds.
Verdict predict(const Attacker& a, const Target& me, float tick);

} // namespace gk::parry::lunge
