#pragma once
// game/bullet_speed - the speed a gun's bullet leaves at, from the client's
// own resolver, called on a bullet of our own making.
//
// The client gives every bullet its speed in one function: the record's
// m_flBulletSpeed (or the fire message's override), drawn from its random
// range; then, unless the bullet is an ability's, replaced by the shooter's
// MODIFIER_VALUE_BASE_BULLET_SPEED_OVERRIDE (0xB2) when it holds one, and
// multiplied by 1 + EBulletSpeedIncrease / 100. Items and buffs reach the
// speed only there.
//
// Found as the one function in client.dll that both names "BulletSpeed"
// (the seed of its random draw) and loads 0xB2; its code is then checked for
// every read this relies on: the bullet's shooter handle and record pointer,
// and the record's speed and random fraction where the schema has them. A
// function that doesn't read that way is never called.
//
// The bullet handed to it has no random range, so it draws nothing: the
// game's random stream is untouched.
#include "core/mem.h"
#include <cstdint>

namespace gk::game::bullet_speed {

// The search itself, over any image (the tests run it on the installed
// client.dll mapped as data), given where the schema puts the record's
// m_flBulletSpeed and m_flBulletSpeedRandom.
struct Found {
    uintptr_t fn = 0;
    int shooter = 0, record = 0;   // the bullet's shooter handle and record pointer
    char why[192] = "";
    explicit operator bool() const { return fn != 0; }
};
Found locate(mem::Module image, int speed, int random);

// Worker, once client.dll and the schema are in: locate, then use it.
void find(mem::Module client);
bool searched();
// Where it was found and on what, or why not. Stable text.
const char* status();

// The speed a bullet whose record says `base` leaves at when `shooter` (an
// entity handle) fires it. Game thread: it reads the shooter's modifiers.
// False when the resolver isn't there, the call faults, or the answer
// isn't a speed.
bool resolve(uint32_t shooter, float base, float& out);

} // namespace gk::game::bullet_speed
