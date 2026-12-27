#pragma once
// game/hits - the damage the server reports (k_EUserMsg_Damage, game/netmsg),
// and from it how much of a spirit hit each target actually took.
//
// A CCitadelUserMessage_Damage carries the hit before the target's
// mitigation (pre_damage), what went to health (damage, whole points) and
// what its barrier took (damage_absorbed), with the victim, the attacker,
// the damage type (ECitadelDamageType) and the victim's health. The
// server's builder takes pre_damage from the hit's m_flPreResistDamage, set
// as its resist step starts (game/damage.h, step 2): the attacker's
// ALL_DAMAGE_MULTIPLIER, the amplification and the target's damage taken
// increases are in it already. For ability damage, (damage +
// damage_absorbed) / pre_damage is the multiplier the server applied from
// there: the target's spirit resistance, with the attacker's resist
// reduction in it, and past the barrier its ALL_DAMAGE_TAKEN_REDUCTION.
// Recorded matches show it: Spirit Resilience (30 % TechResist) scales the
// same attacker's same ability by 0.70 on top of what the target already
// had, and by 0.55 while the target is below its 50 % health threshold
// (30 + 15).
//
// Field numbers come from the game's own descriptor
// (citadel_usermessages.proto), by name. Which hits the client is sent in a
// live match isn't established from static analysis; nothing here is
// assumed to arrive.
#include "game/protobuf.h"
#include "game/world.h"
#include "platform/event.h"
#include <cstddef>
#include <cstdint>

namespace gk::game::hits {

struct Hit {
    double time = 0;          // when it arrived (core/clock)
    int victim = -1;          // entindex_victim
    int attacker = -1;        // entindex_attacker
    uint32_t ability_id = 0;  // the ability's token; 0 for none
    int type = 0;             // citadel_type: ECitadelDamageType
    int damage = 0;           // to health, whole points
    float pre = 0;            // pre_damage: before the target's mitigation
    float absorbed = 0;       // damage_absorbed: taken by the barrier
    int health_max = 0;       // victim_health_max
    int health_new = 0;       // victim_health_new: after the hit
    int health_lost = 0;      // health_lost
};

// All decoded reports, before the spirit resistance measurement filters.
inline Event<const Hit&> on_hit{"damage report"};

// CCitadelUserMessage_Damage's field numbers, by name; 0 for one the
// descriptor lacks.
struct Numbers {
    uint32_t damage, pre, absorbed, victim, attacker, ability_id, type, health_max, health_new, health_lost;
    bool ok() const { return damage && victim && attacker && type; }
};
Numbers numbers(const pb::File& usermessages);
// One message's bytes into a Hit (time left 0). Pure.
bool decode(const uint8_t* data, size_t size, const Numbers& k, Hit& out);

// Below this much pre_damage a hit doesn't measure: damage comes in whole
// points, so the multiplier is off by up to 0.5 / pre.
constexpr float kMinPre = 20;

// A spirit hit's multiplier, (damage + absorbed) / pre, and the victim's
// health fraction before it. False for any other damage type (`ability` is
// ECitadelDamageType's CITADEL_DAMAGETYPE_ABILITY), a hit below kMinPre, a
// result outside [0, 2] or anything unreadable. Pure.
bool measure(const Hit& h, int ability, float& multiplier, float& health_before);

// What `victim` took from `attacker`'s spirit hits: the newest measurement,
// how many of the last `within` seconds agree with it (within the rounding
// of each), and how many there were.
struct Taken {
    float multiplier = 0;      // spirit damage taken, as a fraction of pre_damage
    float health_before = 0;   // the victim's health fraction before that hit
    double time = 0;           // when it arrived
    int hits = 0;              // measurements in the window
    int agree = 0;             // of them, within rounding of the newest
};

// Kept as they arrive (the game's main thread): measured hits only, the
// last 256.
void add(const Hit& h, int ability);
void clear();
// The newest measurement of `attacker`'s hits on `victim` in the last
// `within` seconds before `now`. Any thread.
bool taken(int victim, int attacker, double now, double within, Taken& out);
// One measured hit from this ability in the observation window. Missing
// or ambiguous reports cannot identify a shot. Any thread.
bool unique_hit(int victim, int attacker, uint32_t ability, double from, double until, Hit& out);

// Whether a measurement still describes `target` now: false when the target
// holds an item whose spirit resistance changes at a health threshold
// (TechResistBelowThreshold with HealthThreshold, game/items) and its health
// is on the other side of it from the measured hit; false while its items
// or health are unread. Pure.
bool still_applies(const Taken& t, const Hero& target);

// The entity index in a handle.
constexpr int index_of(uint32_t handle) { return (int)(handle & 0x7FFF); }

} // namespace gk::game::hits
