#pragma once
// game/fired - every bullet the server tells the client was fired
// (GE_FireBullets, game/netmsg), guns' and abilities' alike, as received;
// and the ones it ended early (GE_RemoveBullet).
//
// A CMsgFireBullets carries where the bullet starts and which way, who and
// what fired it, and what the server set for this one bullet: its speed,
// radius and gravity when they differ from the weapon's, and its maximum
// range. The field numbers come from the game's own descriptor
// (citadel_gameevents.proto), by name.
//
// The server sends no message for the local player's own shots: those the
// client predicts.
#include "core/base.h"
#include "game/protobuf.h"
#include <cstddef>
#include <cstdint>

namespace gk::game::fired {

struct Shot {
    double time = 0;            // when it arrived (core/clock)
    int shooter = -1;           // shooter_entity, as sent
    int ability = -1;           // the ability that fired it, as sent; -1 when none
    V3 origin{};                // where it starts
    V3 angles{};                // which way: pitch, yaw, roll in degrees
    float speed = 0;            // its speed override, units a second; 0 when not sent (the weapon's own)
    float radius = 0;           // its radius override, units; 0 when not sent
    float gravity = 0;          // its gravity override; 0 when not sent
    float range = 0;            // its maximum range, units; 0 when not sent
    float spread = 0;
    bool from_gun = false;      // fired_from_gun
    bool as_bullet = false;     // ability_as_bullet: an ability flying as a bullet
    uint32_t shot_id = 0;
    uint32_t subclass = 0;      // weapon_subclass_id
    uint32_t weapon_info = 0;   // weapon_info_id
    uint32_t bullets = 0;       // bullets_override: pellets; 0 when not sent
    bool removed = false;       // the server ended it early (GE_RemoveBullet)
};

// CMsgFireBullets's field numbers, by name; 0 for one not in the descriptor.
struct Numbers {
    uint32_t origin, angles, shooter, ability, spread, from_gun, bullets, subclass, range, shot_id, radius, speed,
        gravity, as_bullet, weapon_info;
    bool ok() const { return origin && angles && shooter; }
};
Numbers numbers(const pb::File& gameevents);
// One message's bytes into a Shot (time left 0). Missing geometry or
// malformed overrides clear the output and return false. Pure.
bool decode(const uint8_t* data, size_t size, const Numbers& k, Shot& out);

// CMsgRemoveBullet's: shooter_entindex, shot_id.
struct RemoveNumbers {
    uint32_t shooter, shot_id;
    bool ok() const { return shooter && shot_id; }
};
RemoveNumbers remove_numbers(const pb::File& gameevents);

// Kept as they arrive (the game's main thread): the last 128.
void add(const Shot& s);
// The shot `shot_id` from `shooter` is over.
void remove(int shooter, uint32_t shot_id);
void clear();
// The shots of the last `within` seconds before `now`, newest first. Any
// thread. The threat scan keeps live ability bullets and gun bullets
// carrying a radius override (a charged shot can ride the gun).
int recent(Shot* out, int max, double now, double within, bool threats_only = false);

} // namespace gk::game::fired
