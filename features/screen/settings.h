// features/screen/settings.h - enemy effects left off your screen
// ("screen.*"). What each part is doing right now is the Developer page's
// (probes, Screen effects).
#pragma once
#include "platform/feature.h"
#include "platform/settings.h"

namespace gk::screen {

inline Feature feature{"screen", "Screen effects", "Enemy effects that cover your view, left off it."};

inline cfg::Bool darkness{"screen.darkness", "Hide Eternal Night", false,
                          "Drifter's Eternal Night no longer darkens your screen."};
inline cfg::Bool whiteout{"screen.whiteout", "Hide Snowblind", false,
                          "Snowblind no longer covers your screen. Its slow still applies."};

} // namespace gk::screen
