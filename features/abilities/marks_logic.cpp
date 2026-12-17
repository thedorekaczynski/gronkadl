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
    if (s.full_time <= 0) return clock - scope_start >= 0 ? 1.f : s.min_charge;
    const float t = std::clamp((clock - scope_start) / s.full_time, 0.f, 1.f);
    return s.min_charge + (1 - s.min_charge) * t;
}

float snipe_damage(float damage, float low_bonus, float low_pct, int health, int max_health, float margin) {
    const bool low = max_health > 0 && low_pct > (health + std::max(0.f, margin)) * 100 / (float)max_health;
    return damage + (low ? low_bonus : 0);
}

float charge_needed(const Snipe& s, bool head, float outgoing, float resist, float barrier, int health,
                    float margin) {
    // to_health = d x c x k x (1 - r) - barrier >= health + margin
    const float per = s.damage * (head ? 1 + s.headshot / 100 : 1) * std::max(0.f, 1 + outgoing / 100) *
                      (1 - std::min(resist, 100.f) / 100);
    if (per <= 0) return INFINITY;
    return (health + margin + std::max(0.f, barrier)) / per;
}

float time_for(const Snipe& s, float needed) {
    if (needed <= s.min_charge) return 0;
    if (needed > 1 || s.min_charge >= 1) return INFINITY;
    return (needed - s.min_charge) / (1 - s.min_charge) * s.full_time;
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
