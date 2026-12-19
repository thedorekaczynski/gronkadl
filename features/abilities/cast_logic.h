// features/abilities/cast_logic.h - one ability slot's cast request, command
// by command. Pure, with time passed in, so tests replay whole casts.
//
// The game derives a press from the key's held bit changing between two
// commands. So a request that waits takes the key out of every command it
// waits through; letting a held key back in later would read as a new press
// and cast. The states:
//
//   Idle     nothing asked. The key passes as the game built it.
//   Waiting  a press asked for a cast that isn't out yet: the key is taken
//            out of each command until a target qualifies and the aim is
//            ready (pSilent at once, Wait and Steer once the crosshair is
//            on it), the timeout passes (Press), the key is let go (Hold)
//            or the crosshair is pulled away from the target.
//   Casting  the press went out in one command, the aim written into it
//            and every command after it until the game shows the cast
//            complete (the aim is read when the cast delay ends), or it
//            shows nothing came of the press.
//   Spent    the request is over. After a cast the key passes (still held,
//            it isn't a new press); after a drop the key stays out until
//            it is let go, so the drop doesn't turn into a late cast.
#pragma once
#include <cstdint>
#include "core/base.h"

namespace gk::combat { struct Target; }
namespace gk::game { struct World; }

namespace gk::abilities {

enum class CastPhase : uint8_t { Idle, Waiting, Casting, Spent };

// What this command gets.
enum class CastAct : uint8_t {
    Pass,    // left as the game built it
    Hold,    // the slot's key taken out
    Press,   // the slot pressed, the aim written
    Aim,     // the aim written; the key as built
};

bool crosses_unit(V3 from, V3 to, float radius, V3 origin, V3 mins, V3 maxs, V3 velocity, float start, float end);

// Decide only on the first press. A negative result leaves the whole
// gesture with the game, even if a hero walks into view later.
int hero_under_aim(const game::World& w, V3 eye, V3 dir, const combat::Target* visible, int count);

struct CastIn {
    bool manual = false;
    bool lost = false;
    double now = 0;
    bool key = false;          // the slot's key is down in this command, as the game built it
    bool hold_mode = false;    // Hold: the request lasts while the key is down; Press: until the timeout
    double timeout = 1.2;      // seconds a Press request waits
    bool ready = true;         // the ability can cast now (values::ready: the game's own check, a stun or
                               // silence included): a press of one that can't passes untouched
    bool target = false;       // a target qualifies now
    bool aligned = true;       // the aim allows the cast now (pSilent: always)
    bool cancel = false;       // the crosshair was pulled away from the target
    bool started = false;      // the game shows this cast under way since the press (its cast delay began,
                               // it completed, its cooldown or charges moved)
    bool complete = false;     // the game shows the cast completed since the press
    double delay = 0;          // its cast delay, seconds
};

class CastRequest {
public:
    CastAct step(const CastIn& in);
    bool held() const { return was_key_; }
    CastPhase phase() const { return phase_; }
    // Why it did what it did last, for the probe.
    const char* why() const { return why_; }
    const char* feedback() const { return feedback_; }
    bool can_steer() const { return phase_ == CastPhase::Waiting || phase_ == CastPhase::Casting; }
    double opened() const { return opened_; }
    double pressed() const { return pressed_; }
    void reset() { *this = {}; }

    // A press shows nothing for this long (no cast delay, no completion, no
    // cooldown) and the request ends: the game refused it.
    static constexpr double kNoSign = .3;
    // The aim is written at most this long past the cast delay.
    static constexpr double kPastDelay = .25;

private:
    CastPhase phase_ = CastPhase::Idle;
    bool was_key_ = false;     // the key in the last command, as the game built it
    bool stripping_ = false;   // the last command went out with the held key taken out
    double opened_ = 0, pressed_ = 0, last_ = 0;
    const char* why_ = "idle";
    const char* feedback_ = nullptr;
};

} // namespace gk::abilities
