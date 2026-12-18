// game/lagcomp.cpp - see lagcomp.h.
#include "game/lagcomp.h"

#include "core/mem.h"
#include "game/convars.h"
#include "game/fields.h"
#include "game/local.h"
#include "game/net.h"
#include "game/server.h"
#include "core/log.h"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace gk::game::lagcomp {

namespace F = fields::server;

float lerp_from(bool interpolates, float ratio, float min_ratio, float max_ratio, float rate, float min_rate,
                float max_rate) {
    if (!interpolates) return 0;
    const auto clamp = [](float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; };
    const float r = clamp(std::isfinite(ratio) ? ratio : 0, min_ratio, max_ratio);
    const float u = clamp(std::isfinite(rate) ? rate : 0, min_rate, max_rate);
    return u > 0 && std::isfinite(r / u) ? r / u : -1;
}

Rules from_client(int command_tick, int clock_tick, int clock_lead, float interval, float window, float max_unlag,
                  float lerp) {
    Rules r;
    r.interval = interval;
    r.window = window;
    r.max_unlag = max_unlag;
    r.lerp = lerp;
    if (!(interval > 0)) { r.why = "the network clock isn't known yet"; return r; }
    if (!(window > 0)) { r.why = "the rewind's window needs server.dll, which this game hasn't loaded"; return r; }
    if (!(max_unlag > 0)) { r.why = "sv_maxunlag can't be read"; return r; }
    if (!(lerp >= 0) || lerp > 20) { r.why = "the lerp can't be worked out"; return r; }
    // The server runs the newest command `clock_lead` ticks after its client
    // tick; an older command's tick is that much further behind.
    r.behind = clock_tick + clock_lead - command_tick;
    if (r.behind < 0 || r.behind * interval > window) { r.why = "the command's tick is outside the window already"; return r; }
    r.known = true;
    return r;
}

namespace {
// The lerp a server in this process last kept for this client (the
// hideout's), -1 before one has been read. The same client settings give a
// match server the same lerp, unless its clamps differ.
std::atomic<float> g_seen_lerp{-1};

// The lerp the match server works out for this client, from the convars
// as this game has them (the server's own clamps among them).
float client_lerp() {
    uint64_t interp = 0;
    const bool interpolates = !convars::raw("cl_interpolate", interp) || (interp & 0xFF) != 0;
    float min_ratio = 0, max_ratio = 0, min_rate = 0, max_rate = 0;
    if (!convars::get("sv_client_min_interp_ratio", min_ratio) || !convars::get("sv_client_max_interp_ratio", max_ratio) ||
        !convars::get("sv_minupdaterate", min_rate) || !convars::get("sv_maxupdaterate", max_rate))
        return -1;
    return lerp_from(interpolates, convars::get_or("cl_interp_ratio", 0), min_ratio, max_ratio,
                     convars::get_or("cl_updaterate", 0), min_rate, max_rate);
}
} // namespace

Rules rules(int command_tick) {
    Rules r;
    if (!server::ready()) {
        const net::Clock k = net::clock();
        if (!k.known) { r.why = k.why; return r; }
        float max_unlag = 0;
        convars::get("sv_maxunlag", max_unlag);
        const float seen = g_seen_lerp.load(std::memory_order_relaxed);
        return from_client(command_tick, k.tick, k.lead, k.interval, server::rewind_window(), max_unlag,
                           seen >= 0 ? seen : client_lerp());
    }
    r.from_server = true;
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
    if (g_seen_lerp.exchange(r.lerp, std::memory_order_relaxed) != r.lerp) {
        const float worked = client_lerp();
        if (std::fabs(worked - r.lerp) > 1e-4f)
            GK_WARN("[lagcomp] the server keeps a lerp of %.4f s for you; worked out from the settings: %.4f s", r.lerp,
                    worked);
    }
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
