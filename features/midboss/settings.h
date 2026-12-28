// features/midboss/settings.h - the Mid-Boss alert's settings
// ("midboss.*"). What it sees right now is the Developer page's (probes,
// Mid-Boss).
#pragma once
#include "platform/feature.h"
#include "platform/settings.h"

namespace gk::midboss {

inline Feature feature{"midboss", "Mid-Boss alert", "A notice and a chime when the enemy team starts on the Mid-Boss."};

inline cfg::Bool enabled{"midboss.enabled", "Mid-Boss alert", false,
                         "A notice when the enemy team starts on the Mid-Boss, and again close to its roar."};
inline cfg::Bool chime{"midboss.chime", "Chime", true, "A short, soft two-note sound with each alert."};
inline cfg::Float volume{"midboss.volume", "Chime volume", 40, {.lo = 5, .hi = 100, .fmt = "%.0f%%", .step = 5},
                         "How loud the chime plays; 100 % is still well under the game's sounds."};

} // namespace gk::midboss
