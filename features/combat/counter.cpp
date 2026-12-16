#include "features/combat/counter.h"

namespace gk::combat::counter {
namespace {
namespace T = game::threats;
constexpr float kTick = 1 / 64.f;
constexpr uint16_t kDisables = T::Effect::Stun | T::Effect::Sleep | T::Effect::Silence | T::Effect::Immobilize |
                               T::Effect::Restrict | T::Effect::Hex | T::Effect::Lift | T::Effect::Pull;

bool among(uint32_t token, const uint32_t* list, int n) {
    for (int i = 0; i < n; ++i) if (list[i] == token) return true;
    return false;
}
} // namespace

bool stoppable(const T::Threat& t) { return t.delivery != T::Delivery::None && !t.through_invulnerable(); }

bool by_rule(const T::Threat& t, Against a) {
    switch (a) {
    case Against::Ultimates: return t.has(T::Flag::Ultimate);
    case Against::Disables: return t.does(kDisables) || t.delivery == T::Delivery::LockOn;
    case Against::Everything: return true;
    }
    return false;
}

bool wanted(const T::Threat& t, const Wants& w) {
    if (!stoppable(t)) return false;
    if (among(t.token, w.off, w.n_off)) return false;
    return among(t.token, w.on, w.n_on) || by_rule(t, w.rule);
}

bool wanted(const threats::Danger& d, const Wants& w) {
    if (!d.stoppable) return false;
    // A projectile whose ability isn't known: only when everything counts.
    return d.threat ? wanted(*d.threat, w) : w.rule == Against::Everything;
}

int decide(const threats::Danger* d, int n, const Cover& c, float early, const Wants& w) {
    int best = -1;
    for (int i = 0; i < n; ++i) {
        const threats::Danger& x = d[i];
        if (!wanted(x, w)) continue;
        if (x.earliest < c.starts - kTick) continue;               // lands before the cover: too late
        if (x.earliest > c.starts + early) continue;               // not yet
        if (x.latest - x.grace > c.starts + c.lasts) continue;     // outlasts the cover
        if (best < 0 || x.earliest < d[best].earliest) best = i;
    }
    return best;
}

} // namespace gk::combat::counter
