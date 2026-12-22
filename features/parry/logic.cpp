#include "features/parry/logic.h"
#include <cstring>
#include <cmath>

namespace gk::parry {

bool Feedback::observe(uint32_t current, float start, double time) {
    if (!pawn || pawn != current || !(sent <= time && time <= expires) || start < previous) {
        pawn = 0;
        return false;
    }
    if (!(start > previous && start > 0) || !std::isfinite(start)) return false;
    pawn = 0;
    return true;
}

Knockdown knockdown(uint32_t pawn, const game::modifiers::DelayedStun* timers, int n, float clock, float tick) {
    static const auto* item = game::threats::by_id("upgrade_target_stun");
    Knockdown next;
    if (!pawn || !timers || !item || !(item->after > 0 && tick > 0 && clock > 0) ||
        !std::isfinite(clock) || !std::isfinite(tick)) return next;
    for (int i = 0; i < n; ++i) {
        const auto& s = timers[i];
        // The delay is non-reducible. A different duration needs its own
        // timing evidence. Allow one tick for rounding at application.
        if (!s.serial || s.serial == UINT32_MAX || s.ability != item->token ||
            !(s.applied > 0 && s.applied <= clock && std::fabs(s.duration - item->after) <= tick)) continue;
        const float left = s.duration - (clock - s.applied);
        if (left >= tick && (!next.serial || left < next.left))
            next = {pawn, s.serial, s.applied, left};
    }
    return next;
}

bool Knockdown::due(float tick, float window, const Knockdown& answered) const {
    // Put expiry in the middle of the window. A late first observation
    // still works if a full command tick remains.
    return serial && tick > 0 && window > 2 * tick && window < 5 && left >= tick && left <= .5f * window &&
           !(pawn == answered.pawn && serial == answered.serial && applied == answered.applied);
}

SpellState spell_state(bool equipped, bool cooling, bool disabled, bool protected_now, bool castable,
                       float now, float start, float cooldown_end, float duration, float latest, float tick) {
    if (!equipped || cooling || disabled || protected_now || !(now > 0 && tick > 0 && duration > 2 * tick &&
        latest >= tick && latest + tick <= duration && duration < 5) || !std::isfinite(start) ||
        !std::isfinite(now) || !std::isfinite(cooldown_end)) return SpellState::Unavailable;
    if (start > 0 && start <= now && start + duration >= now + latest + tick) return SpellState::Covered;
    if (!castable || cooldown_end > now) return SpellState::Unavailable;
    return SpellState::Ready;
}

int spell_pick(const combat::threats::Danger* dangers, int n, float tick, float duration) {
    namespace T = game::threats;
    if (!dangers || !(tick > 0 && duration > 2 * tick && duration < 5)) return -1;
    int pick = -1;
    for (int i = 0; i < n; ++i) {
        const auto& d = dangers[i];
        const auto* t = d.threat;
        if (!t || t->through_invulnerable() ||
            !(d.earliest >= tick && d.latest >= d.earliest && d.latest <= duration - tick)) continue;
        // Never consume a parry on a cast cone. These locks are confirmed
        // by the server, and the two straight attacks must already be flying.
        const bool flying = d.stage == combat::threats::Stage::Flying;
        const bool item = d.selected && flying && t->has(T::Flag::Item) && t->delivery == T::Delivery::Homing;
        const bool lift = d.selected && d.stage == combat::threats::Stage::Casting && !strcmp(t->id, "citadel_ability_psychic_lift");
        const bool shot = flying && d.line && d.sure &&
            (!strcmp(t->id, "ability_sleep_dagger") || !strcmp(t->id, "citadel_ability_hook"));
        const bool timed = t->timed() && d.stage == combat::threats::Stage::Impact && d.sure &&
                           d.source && (d.selected || d.area) && d.latest <= duration * .5f;
        if (!(item || lift || shot || timed) || (pick >= 0 && dangers[pick].earliest <= d.earliest)) continue;
        pick = i;
    }
    return pick;
}

bool heard_window(double hold, double lunge, double now, float rtt, float delay_max, float& earliest, float& latest) {
    if (!(hold > 0 || lunge > 0) || !std::isfinite(now) || !(rtt >= 0 && rtt < 1) || !(delay_max >= 0 && delay_max < 1))
        return false;
    if (!std::isfinite(hold) || !std::isfinite(lunge) || hold < 0 || lunge < 0 ||
        hold > now || lunge > now || (lunge > 0 && lunge < hold)) return false;
    // A charge can warn of immediate contact. Once the expected launch
    // has passed, require its own cue before extrapolating a moving dash.
    if (lunge == 0 && now - hold > kHoldToLunge) return false;
    const double start = (lunge > 0 ? lunge : hold + kHoldToLunge) - rtt;
    earliest = (float)(start - now);
    latest = earliest + kLunge + delay_max;
    return latest >= 0;
}

float press_lead(float earliest, float latest, float active, float tick) {
    if (!(tick > 0) || !(active > 0) || !std::isfinite(earliest) || !std::isfinite(latest)) return 2 * tick;
    const float room = active - (latest - earliest) - tick;
    return std::fmin(std::fmax(2 * tick, room * .5f), std::fmax(2 * tick, std::fmin(.1f, room)));
}

bool PressGate::open(double now, uint64_t k) const {
    if (!std::isfinite(now) || (at >= 0 && now - at < hold)) return false;
    return !(k && k == key);
}

void PressGate::pressed(double now, uint64_t k, float active, float lag) {
    at = now;
    key = k;
    hold = (active > 0 && active < 5 ? active : 5.f) + (lag >= 0 && lag < 1 ? lag : 1.f);
}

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
    if (!own.known || !(now > 0 && tick > 0 && own.active > 0 && x.earliest >= 0 && x.latest >= x.earliest) ||
        !std::isfinite(now + tick + own.start + own.active + own.cooldown_end + x.latest)) {
        out.act = Act::Unknown;
        return out;
    }

    // The hit is checked against the parry every tick from when it's queued
    // (the earliest) to its deadline (the latest): up at any of them is
    // enough. Up now and still up when it's queued: covered.
    const float up_until = own.start + own.active;
    if (own.start > 0 && own.start <= now && up_until > now + x.earliest + tick) { out.act = Act::Covered; return out; }
    if (pressed_at >= 0 && pressed_at <= now && now - pressed_at < retry && pressed_at > own.start) {
        out.act = Act::Pressed;
        return out;
    }
    if (now < own.cooldown_end) { out.act = Act::Cooldown; return out; }
    // A press now is up from the next tick for `active`.
    if (x.latest < tick) { out.act = Act::Late; return out; }
    if (x.earliest + 2 * tick > own.active) { out.act = Act::Wait; return out; }
    // Keep rechecking aim and movement until two commands remain.
    // A confirmed victim or a spell follows its own deadline.
    if (x.from == combat::incoming::From::Dash && x.earliest > 2 * tick) {
        out.act = Act::Wait;
        return out;
    }
    out.act = Act::Press;
    return out;
}

} // namespace gk::parry
