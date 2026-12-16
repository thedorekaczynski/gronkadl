#pragma once
// game/convars - the game's console variables, read by name.
//
// Through tier0's ICvar ("VEngineCvar007"): after IAppSystem's eleven slots,
// slot 11 finds a convar by name (it hashes the name and returns an index,
// 0xFFFFFFFF when there's none) and slot 41 returns the index's ConVarData.
// The data starts with its name, which is checked against the one asked for,
// and holds the current value at +0x58 (sv_gravity reads 800, sv_friction 4,
// sv_maxvelocity 3500). FindConVar won't return a development-only convar in
// a retail build, so those are found in the list slot 41 indexes. A
// ConVarData lives as long as the process, so each name is looked up once.
//
// Any thread.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gk::game::convars {

// The value of the float convar `name` now; false when it can't be found
// or doesn't read as a finite number.
bool get(const char* name, float& out);

// `name`'s value, or `fallback` when it can't be read.
float get_or(const char* name, float fallback);

// The first 8 bytes of `name`'s value as stored, whatever its type (a bool
// or int reads in the low bytes). False when it can't be found.
bool raw(const char* name, uint64_t& out);

// The name of every convar in the engine's list, development-only ones
// included (the console's cvarlist leaves those out of a retail build).
// -1 when the list can't be read.
int names(std::vector<std::string>& out);

} // namespace gk::game::convars
