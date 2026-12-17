#include "features/reload/logic.h"
#include <algorithm>
#include <cmath>

namespace gk::reload {

bool Timing::observe(uintptr_t pawn, uintptr_t weapon, float simulation, float interval) {
    if (!pawn) { *this = {}; return false; }
    if (!std::isfinite(simulation) || simulation <= 0) return false;
    // A one-command correction must not rearm the same reload. A new
    // match or pawn has a different clock, so measure its tick afresh.
    if (pawn != owner || simulation < last - .1f) *this = {};
    owner = pawn;
    const float delta = simulation - last;
    // A gap in observations can span several ticks. Prefer the local
    // server's actual interval, including the first command after a spawn.
    if (interval >= 1.f / 256 && interval <= .1f)
        tick = interval;
    else if (last > 0 && delta >= 1.f / 256 && delta <= .1f)
        tick = tick > 0 ? std::min(tick, delta) : delta;
    last = std::max(last, simulation);
    if (simulation < last) return false;
    if (weapon && weapon != gun) {
        gun = weapon;
        pressed_start = -1;
    }
    return weapon && tick > 0;
}

bool window(float delay_start, float paused, float delay_end, float timing_start, float duration, Window& out) {
    for (float v : {delay_start, paused, delay_end, timing_start, duration})
        if (!std::isfinite(v)) return false;
    const float start = delay_start + paused;
    const float span = delay_end - start;
    if (paused < 0 || !std::isfinite(span) || span <= 0 || duration <= 0 || timing_start < 0 || timing_start > 1)
        return false;
    const float open = start + span * timing_start - duration / 2;
    const float close = open + duration;
    if (!std::isfinite(open) || !std::isfinite(close) || close <= open) return false;
    out = {start, open, close};
    return true;
}

bool press(const Window& w, float now, float tick, float delay) {
    if (!(tick > 0) || !std::isfinite(tick) || !std::isfinite(now) ||
        !std::isfinite(w.open) || !std::isfinite(w.close) || w.close <= w.open) return false;
    // A tick each side when the window is wide enough; a narrow one keeps its middle half.
    const float spare = std::min(tick, (w.close - w.open) / 4);
    if (!std::isfinite(delay) || delay < 0) return false;
    // Leave a full command interval to observe the press, even at max delay.
    const float last = w.close - spare;
    const float first = w.open + spare;
    return now >= std::clamp(first + delay, first, std::max(first, last - tick)) && now <= last;
}

} // namespace gk::reload
