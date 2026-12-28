// features/mapdraw/settings.h - enemies drawn on the game's map
// ("mapdraw.*"). What it sent is the Developer page's (probes, Map drawing).
#pragma once
#include "platform/feature.h"
#include "platform/settings.h"

namespace gk::mapdraw {

inline Feature feature{"mapdraw", "Map drawing", "Arrows on the game's own map where enemies are, for your team."};

inline cfg::Bool enabled{"mapdraw.enabled", "Draw enemies on the map", false,
                         "An arrow at each enemy you see, pointing the way they face. Your team sees it too."};
inline cfg::Bool skip_shown{"mapdraw.skip_shown", "Skip enemies on the map", false,
                            "No new arrows while your team's map already shows the enemy."};
inline cfg::Float every{"mapdraw.every", "New arrow every", 2, {.lo = 1, .hi = 5, .fmt = "%.1f s", .step = .5f},
                        "How often an enemy who moves or turns gets a new arrow. Each lasts 8 s."};
inline cfg::Float size{"mapdraw.size", "Arrow size", 2.5f, {.lo = 1, .hi = 5, .fmt = "%.1f%%", .step = .5f},
                       "How long an arrow is, as a share of the map's width."};

} // namespace gk::mapdraw
