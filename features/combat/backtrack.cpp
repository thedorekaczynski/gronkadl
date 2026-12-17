// features/combat/backtrack.cpp - see backtrack.h.
#include "features/combat/backtrack.h"

#include "features/combat/history.h"
#include <cmath>

namespace gk::combat::backtrack {

Shot at(const game::Hero& h, V3 point_now, V3 eye, float speed, float interval, int tick, int shift) {
    Shot s;
    if (shift <= 0 || !(speed > 0) || !(interval > 0) || tick < 0) return s;
    // The flight to where it was, from the first guess at where that is.
    history::Record r;
    int flight = 0;
    for (int pass = 0; pass < 2; ++pass) {
        if (!history::at(h.handle, tick + flight - shift, r)) return s;
        const V3 p = history::moved(point_now, h, r);
        const int f = (int)std::ceil(distance(eye, p) / speed / interval);
        if (f == flight) break;
        flight = f;
    }
    if (flight > shift || !history::at(h.handle, tick + flight - shift, r)) return s;
    // Not across a teleport: whether the server rewinds across one isn't known.
    if (!history::continuous(h.handle, r.tick, tick)) return s;
    s.ok = true;
    s.shift = shift;
    s.shown = r.tick;
    s.flight = flight;
    s.point = history::moved(point_now, h, r);
    s.offset = r.origin - h.origin;
    return s;
}

} // namespace gk::combat::backtrack
