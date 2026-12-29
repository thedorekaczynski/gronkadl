#include "features/combat/counter.h"
#include <cmath>

namespace gk::combat::counter {
namespace {
namespace T = game::threats;
constexpr uint16_t kDisables = T::Effect::Stun | T::Effect::Sleep | T::Effect::Silence | T::Effect::Immobilize |
                               T::Effect::Restrict | T::Effect::Disarm | T::Effect::NoMovement | T::Effect::NoDash |
                               T::Effect::Hex | T::Effect::Lift | T::Effect::Pull | T::Effect::Tether;

// What UNSTOPPABLE refuses (the prevent check's state list, and a modifier
// that moves its target).
constexpr uint16_t kUnstoppable = T::Effect::Stun | T::Effect::Sleep | T::Effect::Immobilize | T::Effect::Restrict |
                                  T::Effect::Lift | T::Effect::Pull;

bool among(uint32_t token, const uint32_t* list, int n) {
    for (int i = 0; i < n; ++i) if (list[i] == token) return true;
    return false;
}
} // namespace

// A charged shot targets no unit in the data, but goes out as a bullet.
bool stoppable(const T::Threat& t) {
    return (t.delivery != T::Delivery::None || t.charged()) && !t.through_invulnerable();
}

bool by_rule(const T::Threat& t, uint8_t rule) {
    if ((rule & Against::TrackedItems) && t.has(T::Flag::Item) && t.delivery == T::Delivery::Homing) return true;
    if (rule & Against::Everything) return true;
    if ((rule & Against::Delayed) && (t.timed() || t.goes_off() || t.cued())) return true;
    if ((rule & Against::Ultimates) && t.has(T::Flag::Ultimate)) return true;
    return (rule & Against::Disables) && (t.does(kDisables) || t.delivery == T::Delivery::LockOn);
}

bool unstoppable_stops(const T::Threat& t) { return (t.effects & kUnstoppable) != 0; }

bool stops(const T::Threat& t, uint8_t grants) {
    if (!stoppable(t)) return false;
    if (grants & Grant::Invulnerable) return true;
    return (grants & Grant::Unstoppable) && unstoppable_stops(t);
}

bool wanted(const T::Threat& t, const Wants& w, uint8_t grants) {
    if (!stops(t, grants)) return false;
    if (among(t.token, w.off, w.n_off)) return false;
    return among(t.token, w.on, w.n_on) || by_rule(t, w.rule);
}

bool wanted(const threats::Danger& d, const Wants& w, uint8_t grants) {
    if (!d.stoppable) return false;
    // A projectile whose ability isn't known: only when everything counts,
    // and only invulnerability is sure to stop it.
    if (!d.threat) return (grants & Grant::Invulnerable) && (w.rule & Against::Everything) != 0;
    return wanted(*d.threat, w, grants);
}

bool covers(const threats::Danger& x, const Cover& c, const Wants& w) {
    if (!(c.starts >= 0 && c.lasts > 0) || !std::isfinite(c.starts + c.lasts)) return false;
    if (!wanted(x, w, c.grants)) return false;
    if (x.shielded) return false;   // a body in front takes it: not worth a cooldown
    if (x.threat && x.threat->charged() && x.stage != threats::Stage::Flying) return false;
    if (!(x.latest >= x.earliest && x.grace >= 0) || !std::isfinite(x.latest + x.grace)) return false;
    if (x.earliest < c.starts) return false;                   // lands before the cover: too late
    if (x.latest - x.grace > c.starts + c.lasts) return false; // outlasts the cover
    return true;
}

int decide(const threats::Danger* d, int n, const Cover& c, float early, const Wants& w) {
    if (!d || !(early >= 0) || !std::isfinite(early)) return -1;
    int best = -1;
    for (int i = 0; i < n; ++i) {
        const threats::Danger& x = d[i];
        if (!covers(x, c, w)) continue;
        if (x.earliest > c.starts + early) continue;   // not yet
        if (best < 0 || x.earliest < d[best].earliest) best = i;
    }
    return best;
}

} // namespace gk::combat::counter
