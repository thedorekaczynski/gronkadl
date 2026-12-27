// game/los.h - line of sight: what the local player can see, from the
// engine's own trace (game/trace.h), on the game's thread only.
//
// Tracing from another thread races the game stepping the physics world, a
// lock of our own or not. So every trace runs inside the command hook, where
// the game itself traces, and any other thread gets the published answers:
//
//   begin()    once per command: the eye, who we are, a fresh trace budget;
//   check()    features ask, per (target, body part): cached for 40 ms while
//              neither the eye nor the point moved, else one trace if the
//              budget allows;
//   refresh()  after the features: what's left of the budget keeps every
//              enemy hero's sight fresh (head, chest, pelvis, stopping at the
//              first visible one: three points, not a trace per bone);
//   hero()     any thread: that table, for ESP and the pages.
//
// Nothing is believed before a self-test passes in a match: a short ray
// straight up must come back clear, and a long ray straight down must stop
// at the floor with a sane fraction. That proves the result layout against
// the world itself, whichever proof the chain was found on. A fault in the
// engine's code stops LOS for the session; the watchdog (app) stops it if the
// code changes underneath.
#pragma once
#include "core/base.h"
#include "game/trace.h"

namespace gk::game {
struct World;
}

namespace gk::game::los {

enum class Part : uint8_t { Head, Chest, Pelvis, Center, Aim };
constexpr int kParts = 5;

enum class Seen : uint8_t { Unknown, Visible, Hidden };
enum class State : uint8_t { Off, Checking, Ready, Failed };

constexpr int kBudget = 16;        // traces per command
constexpr double kFresh = .04;     // a cached answer is reused this long
constexpr double kStale = .25;     // and believed at all this long
constexpr float kMoved = 16;       // units the eye or point may move before re-tracing

// What a trace stops on: Solid, the world and bodies (layout::kTraceMask),
// what a shot's path meets; Sight, that and Cosmic Veils; World, the world
// alone, through players and NPCs (kWorldMask); Veils, veils alone
// (kVeilMask).
enum class Layer : uint8_t { Solid, Sight, World, Veils };
// The engine, as functions: the real chain (app/los.cpp) or a test's fake.
using TraceFn = trace::Hit (*)(V3 from, V3 to, uintptr_t skip, Layer layer);

// Cosmic Veils are one way: someone inside sees out, someone outside
// doesn't see in. A veil is a flat quad of the map's collision whose face
// looks outward, and a trace hits it only through that face (the game's own
// Veil Walker check traces both ways for that reason). So check() traces
// for sight, veils included: from outside a veil stops the ray, from inside
// the ray leaves through its back. That a veil is hit from one side only is
// proven in the match: while unproven, a sight trace stopped short is traced
// again for veils alone and back from the far end (at most once a command),
// and a miss on the way back proves it. A hit at the same spot both ways
// can't say who is inside: veils then don't count for the session.
enum class Veils : uint8_t { Unproven, OneWay, BothWays };
using EntityFn = uintptr_t (*)(uint32_t handle);

void attach(TraceFn trace, EntityFn entity, const char* proof);   // -> Checking
void detach(const char* why);                                     // -> Failed
void reset();                                                     // -> Off, everything forgotten

// ---- game thread ----
void begin(V3 eye, uint32_t self, double now);
// Whether the eye sees `point` on `target`: the world, other bodies and
// Cosmic Veils (seen into from outside) count as cover.
Seen check(uint32_t target, Part part, V3 point);
void refresh(const World& w, double now);
// A ray along the view for the QA readout: what it hit and how far.
struct Probe { bool ran = false; float distance = 0; uintptr_t entity = 0; };
Probe probe(V3 dir, float range);
// A point trace from an arbitrary origin under the same command budget.
// Reserve some traces for visibility checks later in the command.
bool fraction(V3 from, V3 to, float& out, int reserve = 0);
// The same against the world alone: players and NPCs don't stop it, as a
// thrown projectile passes the thrower's own side.
bool world(V3 from, V3 to, float& out, int reserve = 0);
// Whether `from` reaches `to` with nothing but `target` in the way, as a
// shot's path: veils don't stop it. A trace
// stops at the target's body where it stands now; with `within` set, that
// counts as reaching `to` only within `within` units of it. A point the
// target will reach later can sit past its body today, behind a wall the
// trace never got to: that is Unknown, not Visible.
Seen segment(V3 from, V3 to, uint32_t target, float within = -1);

// ---- any thread ----
struct Status {
    State state = State::Off;
    const char* why = "not attached";
    const char* proof = "";
    long traces = 0, clear = 0, blocked = 0, bad = 0, cached = 0, over_budget = 0, wrong_thread = 0;
    Veils veils = Veils::Unproven;
    int used = 0;                  // traces the last command spent
    float last_fraction = -1;
    // The self-test's last rays, for the first run: what the engine said.
    struct Test { bool ran = false, start_solid = false; float fraction = -1; };
    Test up, down;
    int tries = 0;
};
Status status();
bool ready();
// A hero's sight from the last refresh; Unknown when LOS isn't ready or the
// answer is older than kStale. Unknown means "can't say", never "hidden".
Seen hero(uint32_t handle, double now);

const char* state_name(State s);
const char* veils_name(Veils v);

} // namespace gk::game::los
