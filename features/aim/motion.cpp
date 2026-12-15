#include "features/aim/motion.h"
#include <cmath>

namespace gk::aim {

namespace {
constexpr double kStall = .1;   // seconds between calls before it starts over

void limit(float& x, float& y, float bound) {
    const float n = std::hypot(x, y);
    if (n > bound) { x *= bound / n; y *= bound / n; }
}
} // namespace

bool valid(const MotionLimits& m) {
    return std::isfinite(m.response_ms) && m.response_ms >= 50 && m.response_ms <= 2000 && std::isfinite(m.speed) &&
           m.speed >= 1 && m.speed <= 20000 && std::isfinite(m.accel) && m.accel >= 1 && m.accel <= 500000 &&
           std::isfinite(m.jerk) && m.jerk >= 1 && m.jerk <= 10000000 && m.reaction >= 0 && m.reaction <= 1 &&
           std::isfinite(m.tolerance) && m.tolerance >= 0 && m.tolerance <= 5;
}

void Motion::reset() {
    *this = {};
}

Point Motion::step(float ex, float ey, double now, const MotionLimits& m, Point goal_v) {
    if (!std::isfinite(goal_v.x) || !std::isfinite(goal_v.y)) goal_v = {};
    if (!valid(m) || !std::isfinite(ex) || !std::isfinite(ey) || std::fabs(ex) > 1e6f || std::fabs(ey) > 1e6f) {
        reset();
        phase_ = "invalid settings";
        return {};
    }
    if (!active_) {
        reset();
        active_ = true;
        last_ = started_ = now;
        phase_ = "reacting";
        return {};
    }
    const double elapsed = now - last_;
    last_ = now;
    if (elapsed < 0 || elapsed > kStall) {
        reset();
        phase_ = "stalled";   // no catch-up movement
        return {};
    }
    const double age = now - started_;
    if (age <= m.reaction) {
        phase_ = "reacting";
        return {};
    }
    // Time spent reacting isn't integrated.
    const float dt = (float)(elapsed < age - m.reaction ? elapsed : age - m.reaction);
    // A still goal reached: stop. A moving one is followed, not stopped on:
    // stopping each time it was reached is what let the lag build again.
    const bool still = std::hypot(goal_v.x, goal_v.y) * .05f <= m.tolerance;
    if (std::hypot(ex, ey) <= m.tolerance && still) {
        vx_ = vy_ = ax_ = ay_ = 0;
        phase_ = "on target";
        return {};
    }
    phase_ = std::hypot(ex, ey) <= m.tolerance ? "tracking" : "turning";
    const int parts = (int)std::ceil(dt / .001f);
    if (parts < 1) return {};
    const float h = dt / (float)parts, omega = 4.f / (m.response_ms * .001f);
    float mx = 0, my = 0;
    for (int i = 0; i < parts; ++i) {
        // Tracking form: the damping is on the velocity relative to the
        // goal's, so a goal moving at a steady rate is matched with no lag.
        // (With goal_v 0 this is the plain spring: a ramp lags by v*T/2.)
        // (ex, ey) is where the goal is NOW, at the end of this step; during
        // the step it was that far back along its motion.
        const float back = dt - h * (float)i;
        const float gx = ex - goal_v.x * back, gy = ey - goal_v.y * back;
        float ax = omega * omega * (gx - mx) + 2 * omega * (goal_v.x - vx_);
        float ay = omega * omega * (gy - my) + 2 * omega * (goal_v.y - vy_);
        limit(ax, ay, m.accel);
        float dax = ax - ax_, day = ay - ay_;
        limit(dax, day, m.jerk * h);
        ax_ += dax;
        ay_ += day;
        vx_ += ax_ * h;
        vy_ += ay_ * h;
        limit(vx_, vy_, m.speed);
        mx += vx_ * h;
        my += vy_ * h;
    }
    return {mx, my};
}

} // namespace gk::aim
