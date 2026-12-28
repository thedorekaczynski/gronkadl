#pragma once
// features/parry/light - a light melee in a match hosted elsewhere, where the
// melee ability's own state never reaches this client (docs/parry.md, Light
// melee). Two cues do:
//   - the press: on the server tick an attacker's melee button goes down,
//     nine modifier states turn on together in its pawn's predicted state
//     mask, which every client is sent (game/modifiers' predicted()).
//     Nothing else raises all nine. A release by m_flLightAttackMaxHoldTime
//     (0.2 s) fires the light on that tick and turns the five movement locks
//     off again; a longer hold is a heavy, whose charge states turn on 13
//     ticks after the press.
//   - the swing: the light's swing particle (its VData's
//     m_mapAttacks.EAttackType_Light.m_MeleeSwingParticle), created on the
//     trigger tick for every player but the attacker.
// The hit is dealt up to the victim's own latency after the trigger, at most
// citadel_melee_hit_delay_max_time, so a parry pressed at the swing has a
// tick or none. A 0.75 s parry pressed at the press spans the release and
// that delay, but the press is shared with heavies: a charge 13 ticks later
// leaves the attack to the heavy's own timing, and a parry pressed for the
// press is spent by then. So a press is answered only while the attacker
// stands within the strike's own reach (reach_for). Light melee chooses: the
// swing only, or the press.
//
// Pure: the tests drive it; light.cpp feeds it from the game.
#include "core/base.h"
#include "game/modifiers.h"
#include <cstdint>

namespace gk::parry::light {

enum class Mask : uint8_t {
    Unread,      // not read (no pawn, a dormant one, a state name missing)
    Idle,
    Pressed,     // all nine on
    Swung,       // the trigger: aim and zoom held, the five locks off
    Charging,    // a heavy's charge
};
const char* mask_name(Mask m);

struct Read {
    Mask mask = Mask::Unread;
    bool nine = false;   // every state of the press set on (Charging keeps them)
};
// An attacker's predicted mask, as the cues above.
Read classify(const game::modifiers::States& predicted);

struct Light {
    uint32_t handle = 0;        // the attacker's pawn
    double press = 0;           // core/clock seconds its press was read; 0 when none was
    double swing = 0;           // its swing (the locks off or the particle); 0 before
    double heavy = 0;           // it became a heavy: the sounds' path owns it
    bool by_particle = false;   // the particle told the swing first
    bool pressed = false;       // a parry press went out for it
    double landed = 0;          // a hit ends the swing, even between commands
    // One press per light (logic.h, PressGate): the attacker and its first cue.
    uint64_t key() const;
    double first() const { return press > 0 ? press : swing; }
};

enum class Cue : uint8_t { None, Press, Swing, Heavy };

// Per attacker: its last read and the light under way. A press is a rise of
// the nine after a read without them: a first read, or one after an unread
// one, is never a press, so a hero coming into view mid-attack gives none.
// A swing joins an open press when it comes within the longest light hold
// (two ticks more for the reads' timing; the particle also a round trip).
// Otherwise a particle opens a light of its own, with no press.
struct Book {
    struct Entry {
        uint32_t handle = 0;
        bool read = false, nine = false;
        double at = 0;
        Light light;
    };
    static constexpr int kEntries = 32;
    Entry entries[kEntries]{};

    Cue read(uint32_t handle, Read r, double now, float max_hold, float tick);
    Cue particle(uint32_t handle, double at, float max_hold, float rtt, float tick);
    void finish(uint32_t handle, double at);
    // Unanswered swings, and with `presses` unanswered presses not yet a
    // heavy, whose cue is within `within` of `now`.
    int open(Light* out, int max, double now, double within = 1, bool presses = false) const;
    // The attacker's light under way or last, if any.
    bool last(uint32_t handle, Light& out) const;
    void mark_pressed(uint32_t handle, uint64_t key);

private:
    Entry* slot(uint32_t handle);
};

// When the light's hit can come, in seconds from a press sent now reaching
// the server (`rtt` the round trip). The hit's delay is taken as at most
// min(delay_max, rtt + two ticks):
//   the swing known: from now to that delay after it;
//   the press only:  from a tick after the press to the longest hold and
//                    that delay after it.
// False when less than a full tick is left, it became a heavy, it was
// answered, or an input is bad.
bool window(const Light& l, double now, float rtt, float delay_max, float max_hold, float tick, float& earliest,
            float& latest);

// Whether the light can reach us: our feet within `reach` of the attacker's
// (height counted) and within `half_angle` of its view's yaw, or within
// `close` from any side. The reach and angle are the strike's (MeleeAttackLength,
// MeleeHalfAngle) with room for the server choosing victims where they were
// a little earlier: replays of 177 light hits on heroes parried 64 % at
// these margins, against 46 % at the strike's own reach and angle (kGate*).
bool gate(V3 attacker_feet, float eye_yaw, V3 my_feet, float reach, float half_angle, float close);
inline constexpr float kGateExtra = 43, kGateAngleExtra = 15, kGateClose = 60;

// What a light's cue is answered within. A swing: the margins above. A
// press, which a heavy shares for its first 13 ticks: the strike's own reach
// (the angle keeps its margin), tested on every command until the light
// could have come, so a press from farther waits for the attacker to step
// in, and a heavy from it keeps the parry for its own contact. Replayed
// over the same matches at a 7-tick round trip, the press at these margins
// parried 107 of 177 light hits and 283 of 418 heavy ones, with 117 parries
// spent on heavies that hit nothing; within the strike's own reach, 89
// lights, 295 heavies and 94 spent.
struct Reach {
    float reach, half_angle, close;
};
Reach reach_for(bool press);

} // namespace gk::parry::light

namespace gk::game { struct World; }

// ---- from the game (light.cpp) ----
namespace gk::parry::light {
// Game thread, every command auto parry runs: each enemy hero's mask.
void poll(const game::World& w, double now, float rtt, float tick);
// Any thread: the lights under way (Book::open), and an attacker's last.
int lights(Light* out, int max, double now, bool presses);
bool last(uint32_t handle, Light& out);
// A parry press went out for this light.
void pressed(const Light& l);
void finish(uint32_t handle, double at);
} // namespace gk::parry::light
