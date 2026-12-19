// game/net.cpp - see net.h.
#include "game/net.h"
#include "core/clock.h"
#include "core/log.h"
#include "core/mem.h"
#include "game/command.h"
#include "game/fields.h"
#include "game/local.h"
#include "game/server.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <cmath>
#include <limits>
#include <mutex>

namespace gk::game::net {

Clock from(const Sample* s, int n, double window) {
    Clock c;
    if (!s || n <= 0) { c.why = "no commands yet"; return c; }
    const Sample& last = s[n - 1];
    if (!(window >= 0 && last.at >= 0) || !std::isfinite(window) || !std::isfinite(last.at) ||
        last.tick <= 0 || !last.number) {
        c.why = "invalid command clock";
        return c;
    }
    // Rate, lead and acknowledgements must belong to the same sequence.
    // A restart can leave older entries in the ring until it fills again.
    int first = n - 1;
    while (first > 0) {
        const Sample& prev = s[first - 1];
        if (!(prev.at >= 0 && prev.at <= s[first].at) || last.at - prev.at > window ||
            !prev.number || prev.number > s[first].number || prev.tick <= 0 || prev.tick > s[first].tick) break;
        --first;
    }
    c.tick = last.tick;
    // The tick length: simulation time over the tick base, a whole rate.
    int rate = 0;
    for (int i = n - 1; i >= first && !rate; --i)
        if (s[i].tick_base > 0 && s[i].sim > 0 && std::isfinite(s[i].sim)) {
            const double r = std::round(s[i].tick_base / (double)s[i].sim);
            if (r >= 10 && r <= 256 && std::fabs(s[i].tick_base / (double)s[i].sim - r) < .05) rate = (int)r;
        }
    if (!rate) { c.why = "the tick length can't be read"; return c; }
    c.interval = 1.f / rate;
    int lead = -1, flight = -1;
    for (int i = n - 1; i >= first; --i) {
        if (s[i].tick_base > 0 && s[i].tick > 0) {
            const int d = s[i].tick_base - s[i].tick;
            if (d >= 0 && d <= rate) lead = d > lead ? d : lead;
        }
        if (s[i].acked && s[i].number >= s[i].acked) {
            const uint32_t d = s[i].number - s[i].acked;
            if (d <= uint32_t(rate) && int(d) > flight) flight = int(d);
        }
    }
    if (lead < 0) { c.why = "the tick base can't be read"; return c; }
    if (c.tick > std::numeric_limits<int>::max() - lead) { c.why = "command tick overflow"; return c; }
    if (flight < 0) { c.why = "the server's newest command can't be read"; return c; }
    c.lead = lead;
    c.in_flight = flight;
    c.known = true;
    return c;
}

namespace {

namespace F = fields;

constexpr int kRing = 64;   // a second of commands at 64 a second
Sample g_ring[kRing];
int g_next = 0, g_count = 0;
std::mutex g_mu;
Clock g_clock;
Probe p_clock{"Game", "Network clock"};
double g_next_probe = 0;

void sample(Command& cmd) {
    const local::State& me = local::get();
    Sample s;
    s.at = now();
    s.number = cmd.number;
    s.tick = cmd.tick;
    if (me.controller && F::controller::tick_base.usable())
        s.tick_base = mem::rv<int>(me.controller + F::controller::tick_base);
    if (me.pawn && F::pawn::movement_services.usable() && F::movement::last_command.usable())
        if (const uintptr_t ms = mem::rv<uintptr_t>(me.pawn + F::pawn::movement_services))
            s.acked = mem::rv<uint32_t>(ms + F::movement::last_command);
    if (me.pawn && F::entity::sim_time.usable()) s.sim = mem::rv<float>(me.pawn + F::entity::sim_time);
    g_ring[g_next] = s;
    g_next = (g_next + 1) % kRing;
    if (g_count < kRing) ++g_count;
    Sample ordered[kRing];
    for (int i = 0; i < g_count; ++i) ordered[i] = g_ring[(g_next - g_count + i + kRing) % kRing];
    const Clock c = from(ordered, g_count);
    {
        std::lock_guard lock(g_mu);
        g_clock = c;
    }
    if (s.at >= g_next_probe) {
        g_next_probe = s.at + .25;
        if (!c.known) p_clock.set("unknown: %s", c.why);
        else
            p_clock.set("commands run %d ticks (%.0f ms) after their client tick; %d in flight (%.0f ms); %.0f ticks a second",
                        c.lead, c.lead_s() * 1000, c.in_flight, c.round_trip() * 1000, 1 / c.interval);
    }
}
// First: every assist reads the clock of the command it is building.
GK_SUBSCRIBE(game::on_command, sample, ev::order::first);

void forget(const char*) {
    std::lock_guard lock(g_mu);
    g_clock = {};
    g_count = g_next = 0;
}
GK_SUBSCRIBE(ev::session_reset, forget, 0);

} // namespace

Clock clock() {
    std::lock_guard lock(g_mu);
    return g_clock;
}

float interval() {
    {
        std::lock_guard lock(g_mu);
        if (g_clock.known) return g_clock.interval;
    }
    return server::interval();
}

} // namespace gk::game::net
