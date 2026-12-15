// features/aim/headshots.h - the headshot limit (aim.headshots.*): a head
// every time is the tell, so some engagements are given the chest instead.
//
// A ratio control, and why it is shaped this way:
//   - ONE decision per engagement, taken before any motion: switching the
//     point between head and chest mid-turn is a flick;
//   - a ceiling, not a quota: it only withholds heads, never makes one;
//   - the chance is the ceiling nudged (gain .5) by how far the recent rate
//     has drifted from it, held within 20 points of it and never 0 or 100
//     in between, so it self-corrects loosely and never alternates;
//   - the recent rate is an exponential average (decay .94) of where the aim
//     point landed, counted once per engagement, after 5 engagements.
// The random source is injected: tests replay it.
#pragma once
#include <cstdint>

namespace gk::aim {

class HeadshotLimit {
public:
    using Random = uint32_t (*)();   // uniform over 32 bits

    // Once per command, before the point is chosen. A new engagement (the key
    // pressed, or a new target) draws whether the head is allowed.
    void engage(bool active, uint32_t target, float ceiling_percent, Random random);
    // This engagement's draw. True while no engagement is open.
    bool head_allowed() const { return !decided_ || head_; }
    // Where the point landed, counted once per engagement.
    void observe(bool head);
    void reset();

    // The recent rate in percent, -1 before any engagement.
    float achieved() const { return shots_ > .5f ? 100.f * heads_ / shots_ : -1.f; }
    float engagements() const { return shots_; }
    // The chance the next engagement gets its head (percent).
    float chance(float ceiling_percent) const;

    static uint32_t system_random();   // independent of the game's RNG; never seeds or reads it

private:
    float shots_ = 0, heads_ = 0;
    uint32_t target_ = 0;
    bool decided_ = false, head_ = true, active_ = false, observed_ = false;
};

} // namespace gk::aim
