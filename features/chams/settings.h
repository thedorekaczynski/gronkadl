// features/chams/settings.h - chams' settings ("chams.*") and its health.
// What the outline pass answered last is the Developer page's (probes,
// Game / Outlines and Chams).
#pragma once
#include "platform/feature.h"
#include "platform/settings.h"

namespace gk::chams {

inline Feature feature{"chams", "Chams", "Heroes filled with a colour through walls, by the game's own outline pass."};

inline cfg::Bool enabled{"chams.enabled", "Chams", false,
                         "Enemy heroes filled with a colour, through walls and in sight, drawn by the game's own "
                         "outline pass."};
inline cfg::Color enemy_color{"chams.color.enemy", "Enemies", rgb(0xef3b3b)};
inline cfg::Float opacity{"chams.opacity", "Opacity", 100, {.lo = 10, .hi = 100, .fmt = "%.0f%%", .step = 5},
                          "How solid the fill is: at 100% each hero is one flat colour."};
inline cfg::Bool teammates{"chams.teammates", "Teammates", false, "Teammates filled too, in their own colour."};
inline cfg::Color team_color{"chams.color.team", "Teammates colour", rgb(0x3ecf8e)};
inline cfg::Bool to_health{"chams.health", "Fill to health", false,
                           "The fill reaches as high as the hero's health, as the game's own reveal does."};

} // namespace gk::chams
