// features/crosshair/settings.h - the crosshair's settings ("crosshair.*")
// and its health. What it reads from the weapon right now is the Developer
// page's (probes, Crosshair).
#pragma once
#include "platform/feature.h"
#include "platform/settings.h"

namespace gk::crosshair {

inline Feature feature{"crosshair", "Crosshair", "Our own crosshair, with the spread of the next shot."};

enum Style { Dot, Cross, Circle, T, Classic };

inline cfg::Bool enabled{"crosshair.enabled", "Crosshair", false, "Our own, drawn over the game at the centre of the screen."};
inline cfg::Choice style{"crosshair.style", "Style", Classic, {"Dot", "Cross", "Circle", "T", "Classic"},
                         "The crosshair's shape."};
inline cfg::Color color{"crosshair.color", "Colour", rgb(0x4ccb61)};
inline cfg::Float size{"crosshair.size", "Size", 7, {.lo = 1, .hi = 30, .fmt = "%.0f px"},
                       "Arm length, or the radius for dot and circle."};
inline cfg::Float gap{"crosshair.gap", "Gap", 4, {.lo = 0, .hi = 20, .fmt = "%.0f px"},
                     "Space between the centre and the arms."};
inline cfg::Float thickness{"crosshair.thickness", "Thickness", 1.6f, {.lo = 1, .hi = 6, .fmt = "%.1f px", .step = .1f},
                           "How thick each line is."};
inline cfg::Bool dot{"crosshair.dot", "Centre dot", false};
inline cfg::Bool outline{"crosshair.outline", "Outline", true, "A dark edge that keeps it readable on bright scenes."};

inline cfg::Bool ring{"crosshair.ring", "Spread ring", true,
                      "The edge of the cone your next shot is fired in, from the game's own spread."};
inline cfg::Color ring_color{"crosshair.ring_color", "Ring colour", rgb(0xffffff, .45f)};
inline cfg::Bool ring_ticks{"crosshair.ring_ticks", "Edge ticks", true, "Four marks on the cone's edge."};
inline cfg::Bool shotgun{"crosshair.shotgun", "Shotgun mode", true,
                         "A gun that fires several pellets a shot draws a circle on the cone's edge instead."};

} // namespace gk::crosshair
