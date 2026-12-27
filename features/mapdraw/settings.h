// features/mapdraw/settings.h - enemies drawn on the game's map
// ("mapdraw.*"). What it sent is the Developer page's (probes, Map drawing).
#pragma once
#include "platform/feature.h"
#include "platform/settings.h"

namespace gk::mapdraw {

inline Feature feature{"mapdraw", "Map drawing", "Arrows on the game's own map where enemies are, for your team."};

inline cfg::Bool enabled{"mapdraw.enabled", "Draw enemies on the map", false,
                         "An arrow where each enemy you can see is, pointing the way they face, drawn with the "
                         "game's own map drawing, so your team sees it too. Dead enemies get none."};
inline cfg::Bool skip_shown{"mapdraw.skip_shown", "Skip enemies on the map", false,
                            "Skip new arrows while the game shows the enemy on your team's map. "
                            "Arrows already drawn fade on their own."};
inline cfg::Float every{"mapdraw.every", "New arrow every", 2, {.lo = 1, .hi = 5, .fmt = "%.1f s", .step = .5f},
                        "How often a new arrow follows an enemy that moves or turns. Each arrow stays on the map 8 "
                        "seconds, so a moving enemy leaves a trail."};
inline cfg::Float size{"mapdraw.size", "Arrow size", 2.5f, {.lo = 1, .hi = 5, .fmt = "%.1f%%", .step = .5f},
                       "How long an arrow is, as a share of the map's width."};

} // namespace gk::mapdraw
