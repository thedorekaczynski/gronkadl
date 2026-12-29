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
// The press is shared with heavies, and nothing before the release tells
// them apart: a heavy steered or held off past a parry raised at its press
// finds it spent. So the press is only noted, and the parry goes up at the
// swing. The server deals a light's hit the victim's own latency, a tick,
// its queued commands and its lerp after the trigger (at most
// citadel_melee_hit_delay_max_time), which leaves a command built on the
// swing's tick about one tick to spare (window).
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
    // The client tick its swing came in, 0 unknown: a command's client tick
    // when the mask was read in it, the newest command's plus one for a
    // particle (it comes with a newer snapshot than that command saw).
    int swing_tick = 0;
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

    // `client_tick` is the swing's (Light::swing_tick).
    Cue read(uint32_t handle, Read r, double now, float max_hold, float tick, int client_tick = 0);
    Cue particle(uint32_t handle, double at, float max_hold, float rtt, float tick, int client_tick = 0);
    void finish(uint32_t handle, double at);
    // Unanswered swings whose cue is within `within` of `now`.
    int open(Light* out, int max, double now, double within = 1) const;
    // The attacker's light under way or last, if any.
    bool last(uint32_t handle, Light& out) const;
    void mark_pressed(uint32_t handle, uint64_t key);

private:
    Entry* slot(uint32_t handle);
};

// When a light's hit can land, from its swing, for decide(). The server
// queues the hit at the trigger, due `delay` ticks later: the victim's
// latency, a tick, its queued commands and its lerp, at most `delay_max`.
// A command runs `lead` ticks after its client tick (game/net), which is
// that latency and queue, so the hit is due lead + 1 + lerp ticks after the
// swing's tick. Measured in remote matches: the swing came 7 ticks before
// its hit on every light that landed, with commands running 6 ticks ahead.
// A command built on `client_tick` runs on client_tick + lead. `latest`
// counts the ticks from that one through the due tick, (due - runs + 1)
// ticks, so decide() presses while the press runs no later than the due
// tick (on that tick, the server's order within it decides). `earliest` is
// 0. False with no swing tick, once the due tick has passed, when it became
// a heavy or was answered, or an input is bad.
bool window(const Light& l, int client_tick, int lead, float lerp, float delay_max, float tick, float& earliest,
            float& latest);
// The tick the hit is due on, for the logs: the swing's tick and its delay
// (window). 0 when unknown.
int due_tick(const Light& l, int lead, float lerp, float delay_max, float tick);

// Whether the light can reach us: our feet within `reach` of the attacker's
// (height counted) and within `half_angle` of its view's yaw, or within
// `close` from any side. The reach and angle are the strike's (MeleeAttackLength,
// MeleeHalfAngle) with room for the server choosing victims where they were
// a little earlier: replays of 177 light hits on heroes parried 64 % at
// these margins, against 46 % at the strike's own reach and angle (kGate*).
bool gate(V3 attacker_feet, float eye_yaw, V3 my_feet, float reach, float half_angle, float close);
inline constexpr float kGateExtra = 43, kGateAngleExtra = 15, kGateClose = 60;

// What a swing is answered within: the margins above.
struct Reach {
    float reach, half_angle, close;
};
Reach reach_for_swing();

} // namespace gk::parry::light

namespace gk::game { struct World; }

// ---- from the game (light.cpp) ----
namespace gk::parry::light {
// Game thread, every command auto parry runs: each enemy hero's mask.
// `client_tick` is the command's.
void poll(const game::World& w, double now, float rtt, float tick, int client_tick);
// Any thread: the swings under way (Book::open), and an attacker's last.
int lights(Light* out, int max, double now);
bool last(uint32_t handle, Light& out);
// A parry press went out for this light.
void pressed(const Light& l);
void finish(uint32_t handle, double at);
} // namespace gk::parry::light
