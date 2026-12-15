// features/combat/settings.h - what aim and trigger share. Not a feature of
// its own: features/combat holds what both read (the targets, the gate).
#pragma once
#include "platform/settings.h"

namespace gk::combat {

inline cfg::Int reaction_ms{"combat.reaction_ms", "Acquisition delay", 100, {.lo = 0, .hi = 500, .fmt = "%d ms"},
                            "How long a new target has to be there before trigger clicks on it. Shared by "
                            "trigger and mouse aim; silent aim has its own reaction in Response."};

} // namespace gk::combat
