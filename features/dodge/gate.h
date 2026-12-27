#pragma once
// features/dodge/gate - whether a dash can go out right now, and if not,
// why, from what the game itself checks. Pure.
//
// The dash's VData (citadel_ability_dash) names the states that stop it:
// immobilized, stunned, asleep, movement abilities restricted. Two more
// states turn dashing off outright: DASH_DISABLED and DASH_DISABLED_DEBUFF,
// which some slows carry (Power Slash, Psychic Lift's, Capacitor, Netshot,
// Nullification Aura, Dust Devil's hold). Most slows don't stop the dash:
// they shorten a ground dash by a percent (sidestep::Dash::cut).
//
// It spends one stamina; INFINITE_STAMINA spends none. In the air there is
// one dash until you land (the game's OnlyOneAirDash), unless
// UNLIMITED_AIR_DASHES. A dash under way (GROUND_DASHING, AIR_DASHING) is
// not pressed again.
#include "game/modifiers.h"

namespace gk::dodge::gate {

struct Status {
    game::modifiers::States states;   // yours; unknown: no dash
    float stamina = -1;                // m_ResourceStamina's current value; < 0: unread
    int keep = 0;                      // whole stamina to keep for yourself
    bool on_ground = true;
    bool air_dashed = false;           // since you last left the ground
};

enum class Why : uint8_t {
    Ready,
    Unknown,        // your states can't be read
    Stunned,
    Immobilized,
    Asleep,
    Restricted,     // movement abilities restricted
    Disabled,       // dashing turned off (DASH_DISABLED, DASH_DISABLED_DEBUFF)
    Dashing,        // a dash under way
    NoStamina,      // stamina unread, or below one plus what you keep
    AirUsed,        // the one air dash is spent until you land
};

Why check(const Status& s);
bool can_chain(const Status& s);
// For people reading: "stunned", "no stamina to spare"...
const char* why_name(Why w);

} // namespace gk::dodge::gate
