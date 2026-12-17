// features/parry/settings.h - auto parry's settings ("parry.*") and its
// health. What it saw and did is the Developer page's (probes, Parry).
#pragma once
#include "platform/feature.h"
#include "platform/settings.h"

namespace gk::parry {

inline Feature feature{"parry", "Auto parry", "Parries melee that will connect, from the match's server."};

inline cfg::Bool enabled{"parry.enabled", "Auto parry", false,
                         "Parries a melee hit queued on you, or a dash that will catch you. Never a charge alone."};
inline cfg::Bool spells{"parry.counterspell", "Counterspell", false,
                        "Use a ready Counterspell for tracked items, Telekinesis, Sleep Dagger and Grapple Arm."};
inline cfg::Bool puddle_punch{"parry.puddle_punch", "Puddle Punch", true,
                              "Parries Viscous's punch when you stand where it comes out. The game's code doesn't show "
                              "whether a parry stops it."};

} // namespace gk::parry
