// features/combat/history.cpp - see history.h.
#include "features/combat/history.h"

#include "game/command.h"
#include "platform/events.h"

namespace gk::combat::history {
namespace {

struct Slot {
    uint32_t handle = 0;
    int last = -1;               // the newest tick recorded
    Record ring[kTicks];
};
Slot g_slot[game::kMaxHeroes];

Slot* find(uint32_t handle) {
    for (Slot& s : g_slot)
        if (s.handle == handle) return &s;
    return nullptr;
}

// The slot for `handle`: its own, an empty one, else the one written to
// longest ago.
Slot& take(uint32_t handle) {
    if (Slot* s = find(handle)) return *s;
    Slot* oldest = &g_slot[0];
    for (Slot& s : g_slot) {
        if (!s.handle) { oldest = &s; break; }
        if (s.last < oldest->last) oldest = &s;
    }
    *oldest = {};
    oldest->handle = handle;
    return *oldest;
}

void on_command(game::Command& c) { record(game::world::for_command(), c.tick); }

} // namespace

void record(const game::World& w, int tick) {
    if (!w.in_match || tick < 0) return;
    for (int i = 0; i < w.heroes; ++i) {
        const game::Hero& h = w.hero[i];
        if (!h.handle || !h.alive || h.dormant) continue;
        Slot& s = take(h.handle);
        Record& r = s.ring[tick % kTicks];
        r.tick = tick;
        r.origin = h.origin;
        r.lo = h.origin + h.mins;
        r.hi = h.origin + h.maxs;
        r.velocity = h.velocity;
        if (tick > s.last) s.last = tick;
    }
}

bool at(uint32_t handle, int tick, Record& out) {
    const Slot* s = handle && tick >= 0 ? find(handle) : nullptr;
    if (!s) return false;
    const Record& r = s->ring[tick % kTicks];
    if (r.tick != tick) return false;
    out = r;
    return true;
}

void clear() {
    for (Slot& s : g_slot) s = {};
}

bool continuous(uint32_t handle, int from, int to) {
    Record a, b;
    if (!at(handle, from, a)) return false;
    for (int t = from + 1; t <= to; ++t) {
        if (!at(handle, t, b)) continue;
        if (distance(a.origin, b.origin) > kJump * (b.tick - a.tick)) return false;
        a = b;
    }
    return true;
}

// Before aim and every other reader of this command.
GK_SUBSCRIBE(game::on_command, on_command, ev::order::world);

} // namespace gk::combat::history
