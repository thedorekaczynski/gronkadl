#pragma once
// features/parry/heard.h - the heavy melees heard lately (melee_sounds.cpp):
// per attacker, when its charge sound and its lunge sound arrived. Auto
// parry reads them in a match hosted elsewhere, where the melee's own state
// never reaches this client.
#include "core/base.h"
#include <cstdint>
#include <cmath>

namespace gk::parry {

struct Heard {
    uint32_t handle = 0;  // includes the serial, unlike the event index
    bool air = false;
    V3 launch{};          // fixed air direction sampled at the dash cue
    double hold = 0;      // core/clock seconds its charge sound arrived; 0 for none
    double lunge = 0;     // and its lunge sound; 0 for none yet
};

// Entity indices can share low bits. Keep independent charge and launch
// times even when several heroes attack in the same command.
struct HeardBook {
    Heard entries[64]{};

    // The victim's damage report closes this swing, even if the pawn
    // snapshot still shows the attacker approaching.
    bool landed(uint32_t handle, double time) {
        for (auto& h : entries) {
            if (!handle || h.handle != handle) continue;
            const double last = h.lunge > 0 ? h.lunge : h.hold;
            if (!(last > 0 && time >= last && time - last <= 1.5)) return false;
            h = {};
            return true;
        }
        return false;
    }

    // A blocked hit sends no damage report, so a block (the parry's success
    // end rising, seen at `at`) closes every swing whose strike could be the
    // one it stopped: its lunge heard, or due `to_lunge` after its charge,
    // no later than the block, and the block within `span` of it. Writes
    // their attackers to `out` (up to `max`); the number closed.
    int blocked(double at, double to_lunge, double span, uint32_t* out = nullptr, int max = 0) {
        int n = 0;
        if (!(at > 0) || !std::isfinite(at)) return 0;
        for (auto& h : entries) {
            if (!h.handle) continue;
            const double lunge = h.lunge > 0 ? h.lunge : h.hold > 0 ? h.hold + to_lunge : 0;
            if (!(lunge > 0) || lunge > at || at - lunge > span) continue;
            if (out && n < max) out[n] = h.handle;
            h = {};
            ++n;
        }
        return n;
    }

    double record(uint32_t handle, double time, bool charge, bool air, V3 launch) {
        if (!handle || handle == UINT32_MAX || !(time > 0) || !std::isfinite(time)) return 0;
        auto last = [](const Heard& h) { return h.lunge > h.hold ? h.lunge : h.hold; };
        Heard* slot = entries;
        for (Heard& h : entries) {
            if (h.handle == handle) { slot = &h; break; }
            if (last(h) < last(*slot)) slot = &h;
        }
        if (time < last(*slot)) return 0;
        if (slot->handle == handle && time == last(*slot) && (charge || slot->lunge)) return 0;
        if (charge) {
            *slot = {handle, false, {}, time};
            return 0;
        }
        const double hold = slot->handle == handle && !slot->lunge && time - slot->hold <= 1 ? slot->hold : 0;
        *slot = {handle, air, launch, hold, time};
        return hold;
    }
};

// The ones heard in the last `within` seconds, newest charge first. Any
// thread.
int heard(Heard* out, int max, double within = 1.5);
bool finish_swing(uint32_t handle, double time);
// HeardBook::blocked on the heavies heard. Any thread.
int close_blocked(double at, double to_lunge, double span, uint32_t* out, int max);

// How far the pawn `handle`'s view is turned from looking from `from` at
// `at`, in degrees; -1 when its angles don't read.
float facing_off(uint32_t handle, V3 from, V3 at);
// Pitch and yaw in degrees. False when the pawn or angles no longer read.
bool view_angles(uint32_t handle, V3& out);

} // namespace gk::parry
