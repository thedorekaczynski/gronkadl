// features/parry/settings.h - auto parry's settings ("parry.*") and its
// health. What it saw and did is the Developer page's (probes, Parry).
#pragma once
#include "platform/feature.h"
#include "platform/settings.h"

namespace gk::parry {

inline Feature feature{"parry", "Auto parry", "Parries melee that will connect."};

inline cfg::Bool enabled{"parry.enabled", "Auto parry", false,
                         "Parries a melee that will catch you. In a match your game hosts, every melee; in one hosted "
                         "elsewhere, heavy melees heard by their charge and lunge, and light melees as set below."};
enum LightMode { LightOff, LightSwing, LightPress };
inline cfg::Choice light_melee{"parry.light", "Light melee", LightPress, {"Off", "On its swing", "From its press"},
                               "In a match hosted elsewhere. From its press: the parry goes up as an enemy in reach "
                               "presses melee, in time for its light at any usual ping; a heavy from that press "
                               "finds the parry already spent. On its swing: only once it swings, which leaves a "
                               "tick or none."};
inline cfg::Bool spells{"parry.counterspell", "Counterspell", false,
                        "Time a parry for Decay and other tracked items, Knockdown, Hotel Guest's checkout, Telekinesis, "
                        "Sleep Dagger, Grapple Arm, Entangling Bola, Paradoxical Swap, Capacitor, Death Slam's rope "
                        "on you and delayed impacts with a known deadline."};
inline cfg::Bool puddle_punch{"parry.puddle_punch", "Puddle Punch", true,
                              "Parry when Viscous's punch will reach you through the portal."};

} // namespace gk::parry
