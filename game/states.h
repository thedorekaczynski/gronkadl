// game/states.h - the modifier states the game layer reads, by name.
//
// The numbers are the installed client's (SHA256 ef72c5bc...); gk_tests
// fails when it disagrees, and in the game game/enums.cpp reads the real ones.
// Add a state here, not inline, so a game update shows up in one place.
//
// What blocks what is the game's call, not a guess from these names: a cast
// the local player makes is checked by the game's own activation test
// (game/abilities). These are for what the game doesn't answer for us, such
// as whether an enemy is silenced or can take damage right now.
#pragma once
#include "game/enums.h"

namespace gk::game::states {
using enums::Value;
inline constexpr const char* kPrefix = "MODIFIER_STATE_";

// How many there are: sizes the bit masks.
inline Value count{kPrefix, "COUNT", 364};

// Casting and attacking.
inline Value silenced{kPrefix, "SILENCED", 17};
inline Value silence_movement{kPrefix, "SILENCE_MOVEMENT_ABILITES", 18};   // sic, the game's spelling
inline Value stunned{kPrefix, "STUNNED", 20};
inline Value disarmed{kPrefix, "DISARMED", 14};
inline Value items_disabled{kPrefix, "ITEMS_DISABLED", 16};
inline Value immobilized{kPrefix, "IMMOBILIZED", 13};
inline Value asleep{kPrefix, "IS_ASLEEP", 81};
inline Value combat_abilities_disabled{kPrefix, "COMBAT_ABILITIES_DISABLED", 92};
// A tiny character (Mo & Krill burrowed, with SHRUNK_CHARACTER below): its
// hull is cut to a fraction of its height while the client keeps drawing
// its standing pose.
inline Value tiny{kPrefix, "IS_TINY_CHARACTER", 292};
inline Value signature_abilities_disabled{kPrefix, "SIGNATURE_ABILITIES_DISABLED", 93};
inline Value movement_abilities_restricted{kPrefix, "MOVEMENT_ABILITY_ACTIVATION_RESTRICTED", 48};
inline Value frozen{kPrefix, "FROZEN", 205};
inline Value feared{kPrefix, "FEARED", 351};
inline Value chained{kPrefix, "CHAINED", 94};

// Taking damage.
inline Value invulnerable{kPrefix, "INVULNERABLE", 21};
inline Value tech_invulnerable{kPrefix, "TECH_INVULNERABLE", 22};
inline Value tech_damage_invulnerable{kPrefix, "TECH_DAMAGE_INVULNERABLE", 23};
inline Value untargetable{kPrefix, "TECH_UNTARGETABLE_BY_ENEMIES", 24};
inline Value status_immune{kPrefix, "STATUS_IMMUNE", 26};
inline Value out_of_game{kPrefix, "OUT_OF_GAME", 29};
inline Value unkillable{kPrefix, "UNKILLABLE", 40};
inline Value unkillable_hidden{kPrefix, "UNKILLABLE_HIDDEN", 41};
inline Value bullet_invulnerable{kPrefix, "BULLET_INVULNERABLE", 96};
inline Value ignore_bullets{kPrefix, "IGNORE_BULLETS", 134};
inline Value no_outgoing_damage{kPrefix, "NO_OUTGOING_DAMAGE", 148};
inline Value no_incoming_damage{kPrefix, "NO_INCOMING_DAMAGE", 149};

// Seeing.
inline Value invisible{kPrefix, "INVISIBLE_TO_ENEMY", 34};

// Dashing (the Innate_1 slot's dash).
inline Value ground_dashing{kPrefix, "GROUND_DASHING", 42};
inline Value air_dashing{kPrefix, "AIR_DASHING", 47};
inline Value unlimited_air_dashes{kPrefix, "UNLIMITED_AIR_DASHES", 44};
inline Value dash_disabled{kPrefix, "DASH_DISABLED", 58};
inline Value dash_disabled_debuff{kPrefix, "DASH_DISABLED_DEBUFF", 59};
inline Value infinite_stamina{kPrefix, "INFINITE_STAMINA", 172};

// A melee press (features/parry/light): on the server tick an attacker's
// melee button goes down, these turn on together in its predicted mask,
// with dash_disabled and aim_forward_pitch above. Nothing else raises all
// nine. A light's trigger turns the five movement locks off again; a heavy
// adds the charge states 13 ticks after the press.
inline Value air_jumps_disabled{kPrefix, "AIR_JUMPS_DISABLED", 46};
inline Value busy{kPrefix, "BUSY_WITH_ACTION", 65};
inline Value shooting_disabled{kPrefix, "SHOOTING_DISABLED", 68};
inline Value jump_disabled{kPrefix, "JUMP_DISABLED", 77};
inline Value mantle_disabled{kPrefix, "MANTLE_DISABLED", 99};
inline Value ladder_disabled{kPrefix, "LADDER_DISABLE", 133};
inline Value zoom_disabled{kPrefix, "IN_ABILITY_DISABLE_ZOOM", 161};
inline Value movement_input_disabled{kPrefix, "MOVEMENT_INPUT_DISABLED", 246};
inline Value in_charge_melee{kPrefix, "IS_IN_CHARGE_MELEE", 308};
// A parried attacker with this isn't stunned.
inline Value knockdown_immune{kPrefix, "KNOCKDOWN_IMMUNE", 76};

// Forms and hero states the assists read.
inline Value scoped{kPrefix, "SCOPED", 127};                                  // Vindicta's Assassinate
// Where the game points a shot instead of the command's angles.
inline Value aim_forward{kPrefix, "AIM_FORWARD", 103};
inline Value aim_forward_pitch{kPrefix, "AIM_FORWARD_WITH_PITCH", 104};
inline Value locked_aim{kPrefix, "LOCKED_AIM_ANGLES", 167};
inline Value flying{kPrefix, "FLYING", 126};
inline Value no_gravity{kPrefix, "DISABLE_GRAVITY", 3};
inline Value assassinate_low_health{kPrefix, "ASSASSINATE_LOWHEALTH_TARGET", 206};
inline Value low_health_target{kPrefix, "LOW_HEALTH_TARGET", 355};
inline Value werewolf{kPrefix, "WEREWOLF", 272};                              // Silver's Lycan Curse
inline Value sinclair_ult{kPrefix, "SINCLAIR_TAX_ULT_ACTIVE", 219};
inline Value shrunk{kPrefix, "SHRUNK_CHARACTER", 293};
// The client's active reload window marks itself unusable while its owner
// lacks this.
inline Value can_active_reload{kPrefix, "CAN_ACTIVE_RELOAD", 177};
// The HUD's whiteout panel shows while your hero has this (Snowblind).
inline Value screen_whiteout{kPrefix, "SCREEN_WHITEOUT", 356};

} // namespace gk::game::states
