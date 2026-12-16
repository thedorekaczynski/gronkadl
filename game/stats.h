// game/stats.h - the game's stat ids (EStatsType) the code asks the stat
// calculator for (game/properties.h, stat), by name.
//
// The numbers are the installed client's; gk_tests fails when it disagrees,
// and in the game game/enums.cpp reads the real ones.
#pragma once
#include "game/enums.h"

namespace gk::game::stats {
using enums::Value;
inline constexpr const char* kEnum = "EStatsType::";

// Running: units a second as the calculator gives them (the VData's metres
// x 39.37), before and on top of sprinting.
inline Value max_move_speed{kEnum, "EMaxMoveSpeed", 7};
inline Value sprint_speed{kEnum, "ESprintSpeed", 8};
// How quickly it gets there: the movement step's acceleration.
inline Value move_acceleration{kEnum, "EMoveAcceleration", 10};
// Spirit resist, percent: the client takes 1 - v/100 of spirit damage.
inline Value tech_resist{kEnum, "ETechArmorDamageReduction", 14};
// Spirit damage out, percent: the server's TakeDamage scales ability damage
// by max(0, 1 + v/100).
inline Value tech_damage_scale{kEnum, "ETechDamageScale", 61};

} // namespace gk::game::stats
