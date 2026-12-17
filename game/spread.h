#pragma once
// game/spread - the spread of a gun's next shot, in degrees, from the
// client's own spread functions.
//
// The client computes a gun's spread in one function: the weapon's
// m_currentSpread multiplied by a stat of its owner, plus m_flSpreadPenalty
// and m_currentFireSpread. A short wrapper around it gives 0 instead when the
// weapon's record says m_bFirstShotPerfectAccuracy and the fire spread is
// at rest; the shot is fired from what the wrapper returns: each bullet's
// pitch and yaw moved by up to that many degrees (sqrt of a uniform draw
// times the spread, at a random angle), so the spread is the cone's edge.
//
// Found by shape, from the schema's offsets: the one function in client.dll
// with `mulss x, [r+m_currentSpread]` followed by `addss x, [r+
// m_flSpreadPenalty]` and `addss x, [r+m_currentFireSpread]`, then the one
// function that calls it and compares the record's
// m_bFirstShotPerfectAccuracy. Anything else is never called.
#include "core/mem.h"
#include <cstdint>

namespace gk::game::spread {

struct Found {
    uintptr_t getter = 0;    // the spread, scaled and summed
    uintptr_t wrapper = 0;   // the one a shot uses: 0 for a perfect first shot
    char why[192] = "";
    explicit operator bool() const { return wrapper != 0; }
};
// Over any image (the tests run it on the installed client.dll mapped as
// data), given where the schema puts each field.
Found locate(mem::Module image, int current_spread, int penalty, int fire_spread, int perfect_first);

// Worker, once client.dll and the schema are in.
void find(mem::Module client);
bool searched();
bool usable();   // found: next_shot can answer
// Where it was found, or why not. Stable text.
const char* status();

// The spread of `weapon`'s next shot (a CCitadel_Ability_PrimaryWeapon), in
// degrees. Game thread: the client reads its owner's stats. False when the
// function isn't there, the call faults, or the answer isn't a cone.
bool next_shot(uintptr_t weapon, float& degrees);

} // namespace gk::game::spread
