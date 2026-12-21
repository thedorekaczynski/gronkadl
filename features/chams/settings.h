// features/chams/settings.h - chams' settings ("chams.*") and its health.
// What the outline pass answered last is the Developer page's (probes,
// Game / Outlines and Chams).
#pragma once
#include "platform/feature.h"
#include "platform/settings.h"

namespace gk::chams {

inline Feature feature{"chams", "Chams", "Colour hero models in sight and behind cover."};

inline cfg::Choice style{"chams.style", "Style", 0, {"Model", "Outline fill"},
                         "Model colours the hero's own model. Outline fill uses the game's reveal effect: one colour "
                         "over the whole silhouette."};
inline cfg::Bool behind{"chams.behind", "Behind walls", true,
                        "Enemies behind cover in their own colour. Model colours the covered parts; Outline fill "
                        "colours the whole hero while none of it is in sight."};
inline cfg::Color hidden_color{"chams.color.hidden", "Behind walls colour", rgb(0xff3737)};
inline cfg::Bool enabled{"chams.enabled", "Chams", false,
                         "Highlight hero models in the world."};
inline cfg::Color enemy_color{"chams.color.enemy", "Visible", rgb(0x40ec82)};
inline cfg::Float opacity{"chams.opacity", "Opacity", 100, {.lo = 10, .hi = 100, .fmt = "%.0f%%", .step = 5},
                          "How solid the fill is: at 100% each hero is one flat colour."};
inline cfg::Bool teammates{"chams.teammates", "Teammates", false, "Teammates filled too, in their own colour."};
inline cfg::Color team_color{"chams.color.team", "Teammates colour", rgb(0x3ecf8e)};
inline cfg::Bool to_health{"chams.health", "Fill to health", false,
                           "The fill reaches as high as the hero's health, as the game's own reveal does."};

} // namespace gk::chams
