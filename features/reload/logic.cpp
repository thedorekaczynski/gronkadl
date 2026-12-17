#include "features/reload/logic.h"
#include <algorithm>
#include <cmath>

namespace gk::reload {

bool window(float delay_start, float paused, float delay_end, float timing_start, float duration, Window& out) {
    for (float v : {delay_start, paused, delay_end, timing_start, duration})
        if (!std::isfinite(v)) return false;
    const float start = delay_start + paused;
    const float span = delay_end - start;
    if (span <= 0 || duration <= 0 || timing_start < 0 || timing_start > 1) return false;
    out.start = start;
    out.open = start + span * timing_start - duration / 2;
    out.close = out.open + duration;
    return true;
}

bool press(const Window& w, float now, float tick) {
    if (!(tick > 0) || !std::isfinite(now) || w.close <= w.open) return false;
    // A tick each side when the window is wide enough; a narrow one keeps its middle half.
    const float spare = std::min(tick, (w.close - w.open) / 4);
    return now >= w.open + spare && now <= w.close - spare;
}

} // namespace gk::reload
