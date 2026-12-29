#pragma once
// features/combat/incoming - melee and Puddle Punch coming at us: whether it
// will connect and when, from the server's own state (game/melee) and both
// heroes' movement stepped forward (features/combat/forecast).
//
// What decides it, as the server runs it:
//   - A hit the server has queued on us (its pending hits) is sure: its
//     deadline is when the damage is dealt, unless a parry is up first.
//   - A dash that will trigger: at the attack's timeout after the state's
//     start (for one that waits for the ground, not before it lands), or
//     earlier when it comes within m_flCollisionDistance after
//     m_flMinDashTime of any of its enemies: us, our teammates, our
//     troopers. At that moment its victims are those in front of it,
//     within MeleeAttackLength and MeleeHalfAngle. Each hit is dealt at most
//     citadel_melee_hit_delay_max_time after.
//   - A charge alone is nothing: it can be held, released or cancelled.
//   - An attack that can't be parried (m_bCanBeParried off) is reported but
//     never marked parryable.
// The facing at the trigger is taken as the attacker's facing now, and we
// use the collision bounds for the victim.
#include "core/base.h"
#include "features/combat/intercept.h"
#include "game/melee.h"
#include "game/world.h"
#include <cstdint>

namespace gk::combat::incoming {

// Heard: a heavy from its sounds. LightSwing: a light from its confirmed
// release (features/parry).
enum class From : uint8_t { None, Queued, Dash, Punch, Heard, LightSwing };
const char* from_name(From f);

struct Impact {
    V3 origin{}, target{};       // predicted collision centres at the trigger
    float gap = 0, reach = 0;    // nearest distance to the hull and attack length
    bool contact = false;
};

struct Danger {
    From from = From::None;
    uint32_t attacker = 0;        // the attacker's pawn handle
    bool sure = false;            // the server queued the hit on us
    bool parryable = false;       // the attack can be parried
    float earliest = 0;           // seconds from now: the soonest the damage can be dealt
    float latest = 0;             // seconds from now: the latest it will be
    game::melee::Kind kind = game::melee::Kind::None;
    Impact impact{};
    // A dash that ends on another body first (Other) and whose strike from
    // there misses us: that body's handle, with nothing coming. 0 otherwise.
    uint32_t stopped_by = 0;
    float stopped_at = 0;         // seconds from now that contact comes
    bool coming() const { return from != From::None; }
};

// A hull, for the geometry: ours, or another body's.
struct Body {
    uint32_t handle = 0;
    float radius = 16;            // the hull's horizontal half width
    float low = 0, high = 72;     // the hull's bottom and top above the feet
    float half_y = 16;
    gk::Point shift{};
    bool measured = false;
    V3 center() const { return {shift.x, shift.y, (low + high) * .5f}; }
    V3 extent() const { return {radius, half_y, (high - low) * .5f}; }
};
// A hull from collision bounds relative to the feet; unmeasured (a standing
// hero's size) when they aren't sane.
Body body_from(V3 mins, V3 maxs, uint32_t handle = 0);

// Another body the dash can touch: one of the attacker's enemies besides
// us, a teammate of ours or one of our troopers. The server ends the dash
// on contact with any of them, and the strike then lands from there. Its
// feet as last sent and its velocity.
struct Other {
    uint32_t handle = 0;
    V3 feet{}, velocity{};
    Body body{};
};

// One swing, given both paths (feet, from now). Pure.
struct Swing {
    game::melee::Swing swing;
    Track attacker;               // the attacker's feet
    Track target;                 // our feet
    V3 center{0, 0, 36};          // collision centre relative to the attacker
    float land_in = -1;           // seconds until the attacker lands; -1 on the ground or unknown
    float delay_max = .16f;       // citadel_melee_hit_delay_max_time
    const Other* others = nullptr;   // other bodies its dash can touch, from now along their velocity
    int others_n = 0;
};
Danger assess(const Swing& s, const Body& me);

// The attacker's enemies besides us that its dash can touch, from the
// world: our living teammates and our troopers, within `range` of `near`.
// Bodies the server counts that the world doesn't hold (neutral camps,
// summons) are left out.
int others(const game::World& w, uint32_t attacker, V3 near, float range, Other* out, int max);
// What `handle` is, for the log: a hero's name, "a trooper", or "another
// body".
const char* body_name(const game::World& w, uint32_t handle);

// One punch, given our path. Pure.
bool punch_overlap(const game::melee::Punch& p, V3 feet, const Body& me, Impact& impact);
Danger assess(const game::melee::Punch& p, const Track& target, const Body& me);

// Our hull, from the pawn's collision bounds; a standing hero's size when
// they don't read.
Body body_of(const game::LocalPlayer& lp);
// Both the sphere and the trace frustum must touch the victim's bounds.
// Contact uses the short collision distance, a strike uses the full length.
bool overlaps(V3 origin, V3 facing, float reach, float half_angle, float width,
              V3 feet, const Body& body, Impact* impact = nullptr);
bool clear_path(uint32_t attacker, V3 start, const Impact& hit);

// Game thread: every enemy hero's melee and punch against the local player,
// the most urgent first (sure before predicted, then the soonest).
// `seen` counts the enemies whose melee was read. 0 when none is coming.
int scan(const game::World& w, Danger* out, int max, int* seen = nullptr);

} // namespace gk::combat::incoming
