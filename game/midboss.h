// game/midboss.h - when the Mid-Boss roars.
//
// The server plays "MidBoss.LowHealth", the roar every player hears, on the
// first hit that leaves the Mid-Boss under a health fraction, and sets the
// networked m_bHasPlayedLowHealthSound (fields::midboss::roared). The
// fraction depends on the attacking team: CNPC_MidBossVData's
// m_flLowHealthSoundHealthFraction, moved toward its ...Leading value by how
// far that team is ahead in souls, or toward ...Trailing by how far behind
// (server.dll's threshold function, read with the call that plays the sound).
//
// client.dll carries the same function (its HUD draws the roar marker on the
// Mid-Boss health bar with it). roar_at() calls it, found by its shape: the
// only code that loads the base fraction and then the Leading one from the
// same register, and that also loads the Trailing one.
#pragma once
#include "core/mem.h"
#include <cstdint>

namespace gk::game::midboss {

// The threshold function in `m` by that shape, given the three VData
// offsets; 0 unless exactly one function has it. `count`: how many did.
uintptr_t find(mem::Module m, int base, int leading, int trailing, int* count = nullptr);

// The health fraction (0..1) under which the Mid-Boss roars when a hero of
// `attacking_team` hits it. Negative when it can't be known: the function or
// the boss's VData isn't found. Game thread.
float roar_at(uintptr_t boss, int attacking_team);

// Whether the function was found (resolved on first use).
bool located();

} // namespace gk::game::midboss
