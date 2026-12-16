// features/combat/circle.h - who draws the circle around the crosshair.
// Aim draws its FOV circle there unless another feature, drawing a cone of
// its own in that spot (Vindicta's scoped Assassinate cone), has claimed it
// until a time. Any thread.
#pragma once
#include <atomic>

namespace gk::combat {

// gk::now() until which aim's FOV circle stays hidden.
inline std::atomic<double> circle_claimed_until{0};

} // namespace gk::combat
