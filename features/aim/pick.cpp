#include "features/aim/pick.h"

namespace gk::aim {

bool better(const combat::Target& a, const combat::Target& b, Priority p) {
    // A hero before a summon, a summon before a trooper, a trooper before an
    // orb, whatever the priority: lowest health never picks a 20-health
    // skull over a hero.
    const int ra = combat::rank(a.kind), rb = combat::rank(b.kind);
    if (ra != rb) return ra < rb;
    if (p != ByCrosshair) {
        if ((a.health > 0) != (b.health > 0)) return a.health > 0;
        if (a.health > 0 && a.health != b.health) return p == ByLowestHealth ? a.health < b.health : a.health > b.health;
    }
    return a.off < b.off || (a.off == b.off && a.handle < b.handle);
}

void Picker::reset() { *this = {}; }

int Picker::choose(const combat::Target* t, int n, bool active, double now, const PickRules& r) {
    int best = -1, held = -1;
    for (int i = 0; i < n; ++i) {
        if (held_ && t[i].handle == held_) held = i;
        if (t[i].off > r.acquire && t[i].handle != held_) continue;   // too far to start on
        if (best < 0 || better(t[i], t[best], r.priority)) best = i;
    }
    if (!active) {
        held_ = pending_ = 0;
        had_ = false;
        why_ = best >= 0 ? "preview" : "no target near the crosshair";
        return best;
    }
    if (held_) {
        if (held >= 0) {
            seen_ = now;
            why_ = "held";
            return held;
        }
        if (now >= seen_ && now - seen_ <= r.loss) {
            why_ = "held target out of view; paused";
            return -1;
        }
        held_ = 0;   // gone too long: pick again below
    }
    if (best < 0) {
        pending_ = 0;
        why_ = r.acquire < 180 ? "no target near the crosshair" : "no target in the field of view";
        return -1;
    }
    // A replacement mid-press waits out the dwell, so a crossing target
    // doesn't take the aim on its way past.
    if (had_ && r.dwell > 0) {
        if (t[best].handle != pending_) { pending_ = t[best].handle; pending_at_ = now; }
        if (now - pending_at_ < r.dwell) {
            why_ = "switching";
            return -1;
        }
    }
    held_ = t[best].handle;
    pending_ = 0;
    had_ = true;
    seen_ = now;
    why_ = "acquired";
    return best;
}

} // namespace gk::aim
