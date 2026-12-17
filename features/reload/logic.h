// features/reload/logic.h - the active reload window and when to press,
// pure: no game, no settings.
//
// The client's own window function (client.dll, by m_flActionReloadTimingStart
// read with the weapon's delay times) computes, in game time:
//
//   start = m_flNextAttackDelayStartTime + m_flAttackDelayPauseTotalTime
//   span  = m_flNextAttackDelayEndTime - start
//   open  = start + span x m_flActionReloadTimingStart - duration / 2
//   close = open + duration          (duration: m_flActionReloadTimingDuration)
//
// and the Active Reload item compares the game's time against open and close.
#pragma once
#include <cstdint>

namespace gk::reload {

struct Timing {
    uintptr_t owner = 0;
    uintptr_t gun = 0;
    float last = 0;
    float tick = 0;
    // The raw start identifies the reload. Its window can move when paused.
    float pressed_start = -1;
    bool observe(uintptr_t pawn, uintptr_t weapon, float simulation, float interval = 0);
    bool already_pressed(float start) const { return start == pressed_start; }
};

struct Window {
    float start = 0;        // the reload's start, pauses added
    float open = 0, close = 0;
};

// False when the inputs can't make a window (not finite, no span, no
// duration, a fraction outside 0..1).
bool window(float delay_start, float paused, float delay_end, float timing_start, float duration, Window& out);

// Whether a command running at `now` (game time) should press: inside the
// window with up to a tick to spare each side, so the server's tick lands in
// it too. `tick` is the length of one; unknown (0 or less) never presses.
bool press(const Window& w, float now, float tick, float delay = 0);

} // namespace gk::reload
