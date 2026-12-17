#include "features/parry/logic.h"

namespace gk::parry {

const char* act_name(Act a) {
    switch (a) {
    case Act::Press: return "press";
    case Act::Wait: return "wait";
    case Act::Covered: return "covered";
    case Act::Late: return "too late";
    case Act::Cooldown: return "on cooldown";
    case Act::Unparryable: return "can't be parried";
    case Act::Pressed: return "pressed";
    case Act::Unknown: return "parry not read";
    default: return "idle";
    }
}

Decision decide(const combat::incoming::Danger* d, int n, const Own& own, float now, float tick, float pressed_at,
                float retry) {
    Decision out;
    // The first parryable danger; one that can't be parried is reported
    // only when there is nothing else.
    int pick = -1;
    for (int i = 0; i < n; ++i)
        if (d[i].coming() && d[i].parryable) { pick = i; break; }
    if (pick < 0) {
        for (int i = 0; i < n; ++i)
            if (d[i].coming()) {
                out.act = Act::Unparryable;
                out.danger = d[i];
                return out;
            }
        return out;
    }
    out.danger = d[pick];
    const combat::incoming::Danger& x = d[pick];
    if (!own.known) { out.act = Act::Unknown; return out; }

    // The hit is checked against the parry every tick from when it's queued
    // (the earliest) to its deadline (the latest): up at any of them is
    // enough. Up now and still up when it's queued: covered.
    const float up_until = own.start + own.active;
    if (own.start <= now && up_until > now + x.earliest + tick) { out.act = Act::Covered; return out; }
    if (pressed_at >= 0 && now - pressed_at < retry && pressed_at > own.start) { out.act = Act::Pressed; return out; }
    if (now < own.cooldown_end) { out.act = Act::Cooldown; return out; }
    // A press now is up from the next tick for `active`.
    if (x.latest < tick) { out.act = Act::Late; return out; }
    if (x.earliest + 2 * tick > own.active) { out.act = Act::Wait; return out; }
    out.act = Act::Press;
    return out;
}

} // namespace gk::parry
