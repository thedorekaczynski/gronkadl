#pragma once
// features/parry/logic - when to press parry. Pure.
//
// The parry is up from its press for the VData's m_flActiveTime (0.75 s).
// The server tries a queued victim's parry every tick before it deals the
// damage, so a parry up at any tick from the hit's queueing to its deadline
// blocks it: the press must be up by the latest and still up at the
// earliest. A press is held back while the earliest is further off than
// the parry lasts.
#include "features/combat/incoming.h"
#include "features/combat/threats.h"

namespace gk::parry {

enum class SpellState { Unavailable, Ready, Covered };
SpellState spell_state(bool equipped, bool cooling, bool disabled, bool protected_now, bool castable,
                       float now, float start, float cooldown_end, float duration, float latest, float tick);

// First supported spell reaching us during one confirmed parry window.
int spell_pick(const combat::threats::Danger* dangers, int n, float tick, float duration);

// Our parry, in server time.
struct Own {
    bool known = false;
    float start = 0;              // m_flParryStartTime
    float active = 0;             // m_flActiveTime
    float cooldown_end = 0;       // m_flCooldownEnd
};

enum class Act : uint8_t {
    Idle,          // nothing coming
    Press,         // press now
    Wait,          // coming, too far off: the parry would end first
    Covered,       // our parry is up through the latest it lands
    Late,          // it lands before a press now could be up
    Cooldown,      // the parry isn't ready
    Unparryable,   // the attack can't be parried
    Pressed,       // pressed, waiting for the parry to start
    Unknown,       // our parry didn't read
};
const char* act_name(Act a);

struct Decision {
    Act act = Act::Idle;
    combat::incoming::Danger danger;   // the one decided on
};

// `now` server time; `tick` seconds a tick; `pressed_at` when we last
// pressed (server time, negative for never); `retry` seconds after a press
// with no parry started before pressing again.
Decision decide(const combat::incoming::Danger* d, int n, const Own& own, float now, float tick, float pressed_at,
                float retry);

} // namespace gk::parry
