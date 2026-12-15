// features/aim/motion.h - a bounded turn toward a moving goal, in degrees,
// with time passed in.
//
// A critically damped spring (omega = 4 / response) whose acceleration,
// jerk and speed are each limited, integrated in steps of at most 1 ms so
// how often it is called is a small numerical effect, not a hidden gain.
// It waits out a reaction time after it starts, and a gap of more than
// 100 ms between calls starts it over instead of catching up in one jump.
//
// Note the limits interact: the braking term asks for omega * speed of
// deceleration, so an acceleration limit below that can't stop the turn and
// it sails past the goal. feel.h keeps them consistent.
#pragma once
#include "core/base.h"

namespace gk::aim {

struct MotionLimits {
    float response_ms = 400;     // time constant: 50 .. 2000
    float speed = 1800;          // units/s:  1 .. 20000
    float accel = 16000;         // units/s²: 1 .. 500000
    float jerk = 240000;         // units/s³: 1 .. 10000000
    double reaction = 0;         // seconds of stillness after starting
    float tolerance = .05f;      // an error this small is "on target"
};
bool valid(const MotionLimits& m);

class Motion {
public:
    // How far to move this call toward the error (ex, ey). `goal_v` is how
    // fast the goal itself is moving (units/s): matched, so a moving goal is
    // followed without the steady lag a plain spring has. The first call
    // after reset() only starts the clock.
    Point step(float ex, float ey, double now, const MotionLimits& m, Point goal_v = {});
    void reset();
    const char* phase() const { return phase_; }
    bool started() const { return active_; }

private:
    float vx_ = 0, vy_ = 0, ax_ = 0, ay_ = 0;
    double last_ = 0, started_ = 0;
    bool active_ = false;
    const char* phase_ = "idle";
};

} // namespace gk::aim
