// features/minimap/settings.h - the minimap's settings ("minimap.*") and its
// health. What it did in the game's last update is the Developer page's
// (probes, Minimap).
#pragma once
#include "platform/feature.h"
#include "platform/settings.h"

namespace gk::minimap {

inline Feature feature{"minimap", "Minimap", "Enemy heroes on the game's own minimap."};

inline cfg::Bool enabled{"minimap.enabled", "Enemies on the minimap", false,
                         "Every enemy hero on the game's own minimap, where they are now, not only the ones your "
                         "team can see."};

} // namespace gk::minimap
