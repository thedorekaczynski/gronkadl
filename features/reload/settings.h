// features/reload/settings.h - active reload's setting ("reload.*") and
// its health. What it did with the last reload is the Developer page's
// (probes, Reload).
#pragma once
#include "platform/feature.h"
#include "platform/settings.h"

namespace gk::reload {

inline Feature feature{"reload", "Active reload", "Presses reload inside the active reload window."};

inline cfg::Int offset_ms{"reload.offset_ms", "Delay inside window", 0, {.lo = 0, .hi = 500, .fmt = "%d ms", .step = 5},
                          "Wait after the first safe tick. Short windows limit the delay automatically."};
inline cfg::Bool active{"reload.active", "Active reload", false,
                        "Presses reload inside the window of every reload, when you have Active Reload."};

} // namespace gk::reload
