// game/lagcomp.cpp - see lagcomp.h.
#include "game/lagcomp.h"

#include "core/mem.h"
#include "game/convars.h"
#include "game/fields.h"
#include "game/local.h"
#include "game/server.h"
#include <algorithm>
#include <cmath>

namespace gk::game::lagcomp {

namespace F = fields::server;

Rules rules(int command_tick) {
    Rules r;
    if (!server::ready()) { r.why = "the match's server isn't in this process"; return r; }
    r.interval = server::interval();
    const int now = server::tick();
    if (!(r.interval > 0) || now < 0) { r.why = "the server's clock can't be read"; return r; }
    r.window = server::shapes().rewind_window;
    if (!(r.window > 0)) { r.why = "the rewind's window test wasn't found in the server"; return r; }
    if (!convars::get("sv_maxunlag", r.max_unlag) || !(r.max_unlag > 0)) { r.why = "sv_maxunlag can't be read"; return r; }
    const uintptr_t controller = server::from_handle(local::get().controller_handle);
    if (!controller || !F::lerp_time.usable() || !F::lag_compensation.usable()) {
        r.why = "your controller isn't on the server";
        return r;
    }
    if (!mem::rv<uint8_t>(controller + F::lag_compensation)) { r.why = "the server doesn't rewind for you"; return r; }
    r.lerp = mem::rv<float>(controller + F::lerp_time);
    if (!std::isfinite(r.lerp) || r.lerp < 0 || r.lerp > 20) { r.why = "the server refuses your lerp"; return r; }
    r.behind = now - command_tick;
    if (r.behind < 0 || r.behind * r.interval > r.window) { r.why = "the command's tick is outside the window already"; return r; }
    r.known = true;
    return r;
}

int deepest(const Rules& r, int margin) {
    if (!r.known || !(r.interval > 0)) return 0;
    // The latency the server subtracts isn't read: the local one is a
    // loopback's, and `behind` is measured against the server's own tick.
    const int window = (int)std::floor(r.window / r.interval) - r.behind - margin;
    const int unlag = (int)std::floor(r.max_unlag / r.interval) - r.behind - margin;
    return std::max(0, std::min(window, unlag));
}

int target(const Rules& r, int tick) {
    const int lerp = r.interval > 0 ? (int)(r.lerp / r.interval + .5f) : 0;
    return tick - 1 - lerp;
}

} // namespace gk::game::lagcomp
