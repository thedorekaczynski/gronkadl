// features/aim/live.h - what aim is doing, handed whole from the game's
// thread (silent.cpp, the only writer) to the render thread (the page and
// the overlay) through a Triple: no lock, no torn reads.
#pragma once
#include "core/base.h"
#include "platform/feature.h"
#include "platform/snapshot.h"

namespace gk::aim {

inline Feature feature{"aim", "Aim", "Silent aim (pSilent) and Observe, on the command the game builds."};

struct Live {
    double time = 0;               // gk::now() of the last command; 0 = none yet
    const char* state = "Idle";    // string literals only
    const char* phase = "";        // the hand's phase
    char target[24]{};
    int in_fov = 0;
    bool has_point = false;        // a target, previewed or held
    bool locked = false;           // held: the key is active
    V3 point{};                    // where aim steers to, world space: the lead when there is one
    float lead_time = -1;          // the bullet's flight to the target, s; -1 when it isn't led
    V3 lead_point{};               // where the bullet meets the target
    const char* lead_why = "";     // why there's no lead (string literals only)
    float head_rate = -1, engagements = 0;
    long writes = 0, holds = 0, refusals = 0;

    // The last corrections (submitted minus the camera's angles), for the
    // overlay's trail.
    struct Stroke { double time = 0; float pitch = 0, yaw = 0; };
    static constexpr int kTrail = 24;
    Stroke trail[kTrail]{};
    int trail_at = 0;
    void stroke(double t, float pitch, float yaw) {
        trail[trail_at] = {t, pitch, yaw};
        trail_at = (trail_at + 1) % kTrail;
    }
};

inline Triple<Live> live;

} // namespace gk::aim
