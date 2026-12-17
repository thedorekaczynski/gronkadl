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
// The dash (the Innate_1 slot): how far and over how long, on the ground
// and in the air. Each hero's VData sets them (10 m and 8 m; 0.62 to 0.72 s
// on the ground), items change them.
inline Value ground_dash_distance{kEnum, "EGroundDashDistanceInMeters", 91};
inline Value ground_dash_duration{kEnum, "EGroundDashDuration", 92};
inline Value air_dash_distance{kEnum, "EAirDashDistanceInMeters", 93};
inline Value air_dash_duration{kEnum, "EAirDashDuration", 94};
// Spirit resist, percent: the client takes 1 - v/100 of spirit damage.
inline Value tech_resist{kEnum, "ETechArmorDamageReduction", 14};
// Spirit damage out, percent: the server's TakeDamage scales ability damage
// by max(0, 1 + v/100).
inline Value tech_damage_scale{kEnum, "ETechDamageScale", 61};

// The rest scripts read, as the calculator gives them.
inline Value max_health{kEnum, "EMaxHealth", 2};
inline Value clip_size{kEnum, "EClipSize", 3};
inline Value health_regen{kEnum, "EHealthRegen", 6};
inline Value bullet_resist{kEnum, "EBulletArmorDamageReduction", 12};
inline Value fire_rate{kEnum, "EFireRate", 20};
inline Value bullet_damage{kEnum, "EBulletDamage", 23};
inline Value tech_cooldown{kEnum, "ETechCooldown", 32};
inline Value tech_range{kEnum, "ETechRange", 34};
inline Value tech_radius{kEnum, "ETechRadius", 35};
inline Value tech_duration{kEnum, "ETechDuration", 41};
inline Value reload_time{kEnum, "EReloadTime", 49};
inline Value stamina{kEnum, "EStamina", 50};
inline Value tech_lifesteal{kEnum, "ETechLifesteal", 54};
inline Value bullet_lifesteal{kEnum, "EBulletLifesteal", 56};
inline Value tech_power{kEnum, "ETechPower", 59};
inline Value weapon_damage_scale{kEnum, "EWeaponDamageScale", 62};
inline Value bullet_speed{kEnum, "EBulletSpeed", 76};
inline Value debuff_resist{kEnum, "EDebuffResist", 80};
inline Value crit_bonus{kEnum, "ECritDamageBonusScale", 81};
inline Value melee_resist{kEnum, "EMeleeResist", 82};
inline Value slow_resist{kEnum, "ESlowResistance", 88};
inline Value healing_amp{kEnum, "EHealingAmp", 100};

// Each hero's stats as scripts see them (game.world()'s `stats`), by the
// name a script reads it by. Order is the snapshot's (game/properties.h).
struct ForScripts {
    const char* key;
    const Value& stat;
};
inline const ForScripts kForScripts[] = {
    {"spirit_power", tech_power},        {"spirit_resist", tech_resist},
    {"bullet_resist", bullet_resist},    {"spirit_damage", tech_damage_scale},
    {"weapon_damage", weapon_damage_scale}, {"bullet_damage", bullet_damage},
    {"fire_rate", fire_rate},            {"clip_size", clip_size},
    {"reload_time", reload_time},        {"bullet_speed", bullet_speed},
    {"bullet_lifesteal", bullet_lifesteal}, {"spirit_lifesteal", tech_lifesteal},
    {"max_health", max_health},          {"health_regen", health_regen},
    {"move_speed", max_move_speed},      {"sprint_speed", sprint_speed},
    {"stamina", stamina},                {"ability_cooldown", tech_cooldown},
    {"ability_range", tech_range},       {"ability_radius", tech_radius},
    {"ability_duration", tech_duration}, {"debuff_resist", debuff_resist},
    {"melee_resist", melee_resist},      {"slow_resist", slow_resist},
    {"healing_amp", healing_amp},        {"crit_bonus", crit_bonus},
};
inline constexpr int kForScriptsCount = int(sizeof kForScripts / sizeof kForScripts[0]);

} // namespace gk::game::stats
