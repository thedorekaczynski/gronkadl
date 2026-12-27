#include "features/abilities/marks_logic.h"
#include <algorithm>
#include <cmath>

namespace gk::abilities::marks {

int owl_gap(const combat::SpiritHit& hit, int health, int maximum, float threshold_pct) {
    if (health <= 0 || maximum <= 0 || !(threshold_pct >= 0 && threshold_pct <= 100) ||
        !std::isfinite(hit.to_health) || hit.to_health < 0) return -1;
    const float left = health - hit.to_health;
    if (left <= 0) return 0;
    const float threshold = maximum * threshold_pct / 100.f;
    if (threshold <= 0) return (int)std::ceil(left);
    return std::max(0, (int)std::floor(left - threshold) + 1);
}

int owl_level(int gap, float buffer, bool ready, bool known, bool immune, bool in_range) {
    if (!ready || !known || immune || !in_range || gap < 0) return 0;
    return gap == 0 ? 2 : gap <= buffer ? 1 : 0;
}

bool OwlAlerts::update(int level, double time) {
    // One immediate upgrade per alert. Healing across the threshold and
    // back must not fire a new lethal notification on each sample.
    if (time < said) *this = {};
    const bool rising = level > previous;
    previous = level;
    if (!rising || (time - said < 10 && !(level == 2 && announced == 1))) return false;
    announced = level;
    said = time;
    return true;
}

bool OwlHistory::update(uint32_t handle, int level, double time) {
    if (!handle || !std::isfinite(time)) return false;
    Entry* oldest = entries;
    for (auto& entry : entries) {
        if (entry.handle == handle) {
            if (time < entry.seen) entry.alerts = {};
            else if (time - entry.seen > .5) entry.alerts.previous = 0;
            entry.seen = time;
            return entry.alerts.update(level, time);
        }
        if (entry.seen < oldest->seen) oldest = &entry;
    }
    *oldest = {handle, time, {}};
    return oldest->alerts.update(level, time);
}

Owl owl(const combat::SpiritHit& hit, int health, int max_health, float threshold_pct, bool invulnerable,
        float margin) {
    Owl o;
    o.left = health - hit.to_health;
    o.kills = !invulnerable && combat::kills(hit, health, margin);
    o.executes = !o.kills && !invulnerable && threshold_pct > 0 && max_health > 0 &&
                 o.left < max_health * threshold_pct / 100.f;
    return o;
}

bool executable(int health, int max_health, float enemy_health_pct, bool immune) {
    if (immune || max_health <= 0 || health <= 0) return false;
    return (float)health * 100 / (float)max_health < enemy_health_pct;
}

float charge(const Snipe& s, float scope_start, float clock) {
    if (scope_start == 0) return 0;
    const float scoped = clock - scope_start - std::max(0.f, s.min_scope);
    if (s.full_time <= 0) return scoped >= 0 ? 1.f : s.min_charge;
    const float t = std::clamp(scoped / s.full_time, 0.f, 1.f);
    return s.min_charge + (1 - s.min_charge) * t;
}

float snipe_damage(float damage, float low_bonus, float low_pct, int health, int max_health, float margin) {
    const bool low = max_health > 0 && low_pct > (health + std::max(0.f, margin)) * 100 / (float)max_health;
    return damage + (low ? low_bonus : 0);
}

float charge_needed(const Snipe& s, bool head, float outgoing, float resist, float barrier, int health,
                    float margin, Terms terms) {
    // to_health = (d x c x k x before x (1 - r) - barrier) x after >= health + margin
    const float per = s.damage * (head ? 1 + s.headshot / 100 : 1) * std::max(0.f, 1 + outgoing / 100) *
                      std::max(0.f, terms.before) * (1 - std::min(resist, 100.f) / 100);
    if (!(per > 0) || !(terms.after > 0)) return INFINITY;
    return ((health + margin) / terms.after + std::max(0.f, barrier)) / per;
}

float kill_charge(const Snipe& s, float outgoing, float resist, float barrier, int health, float margin, Terms terms) {
    const float need = charge_needed(s, false, outgoing, resist, barrier, health, margin, terms);
    if (!std::isfinite(need) || need > 1) return INFINITY;
    const float threshold = std::max(need, s.min_charge);
    const int percent = (int)std::round(threshold * 100);
    return (percent + (percent / 100.f < threshold ? 1 : 0)) / 100.f;
}

float time_for(const Snipe& s, float needed) {
    const float wait = std::max(0.f, s.min_scope);
    if (needed <= s.min_charge) return wait;
    if (needed > 1 || s.min_charge >= 1) return INFINITY;
    return wait + (needed - s.min_charge) / (1 - s.min_charge) * s.full_time;
}

float segment_gap(V3 a0, V3 a1, V3 b0, V3 b1, float& along) {
    // The classic clamped solve for the closest points of two segments.
    const V3 d1 = a1 - a0, d2 = b1 - b0, r = a0 - b0;
    const float a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
    float sv = 0, tv = 0;
    if (a <= 1e-9f && e <= 1e-9f) {
        along = 0;
        return length(r);
    }
    if (a <= 1e-9f) {
        tv = std::clamp(f / e, 0.f, 1.f);
    } else {
        const float c = dot(d1, r);
        if (e <= 1e-9f) {
            sv = std::clamp(-c / a, 0.f, 1.f);
        } else {
            const float b = dot(d1, d2), den = a * e - b * b;
            sv = den > 1e-9f ? std::clamp((b * f - c * e) / den, 0.f, 1.f) : 0.f;
            tv = (b * sv + f) / e;
            if (tv < 0) {
                tv = 0;
                sv = std::clamp(-c / a, 0.f, 1.f);
            } else if (tv > 1) {
                tv = 1;
                sv = std::clamp((b - c) / a, 0.f, 1.f);
            }
        }
    }
    along = sv;
    return length((a0 + d1 * sv) - (b0 + d2 * tv));
}

float sweep_contact(V3 eye, V3 dir, float range, const game::Segment* bones, int n, float radius, V3 back) {
    if (!bones || n <= 0 || !(range > 0) || !(radius > 0)) return -1;
    const V3 end = eye + dir * range;
    float best = -1;
    for (int i = 0; i < n; ++i) {
        float now_along = 0, then_along = 0;
        const float now_gap = segment_gap(eye, end, bones[i].a, bones[i].b, now_along);
        const float then_gap = segment_gap(eye, end, bones[i].a + back, bones[i].b + back, then_along);
        if (!(now_gap <= radius) || !(then_gap <= radius)) continue;
        const float at = std::max(now_along, then_along) * range;
        if (best < 0 || at < best) best = at;
    }
    return best;
}

float airtime(const Flight& f, float drop) {
    const float rise = f.rising_time > 0 ? f.lift_height * (1 - std::exp(-f.lift_time / f.rising_time)) : f.lift_height;
    const float fall = rise + drop;
    if (fall <= 0 || f.fall_accel <= 0) return 0;
    // d = a t² until the override's 10000 u/s cap (t = 10000 / 2a), then flat.
    const float t_cap = 10000 / (2 * f.fall_accel), d_cap = f.fall_accel * t_cap * t_cap;
    const float t = fall <= d_cap ? std::sqrt(fall / f.fall_accel) : t_cap + (fall - d_cap) / 10000;
    return f.lift_time + t;
}

float reach(const Flight& f, float drop) { return f.speed * airtime(f, drop); }

} // namespace gk::abilities::marks
