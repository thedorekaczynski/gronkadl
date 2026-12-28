#include "features/parry/light.h"
#include "features/parry/melee_data.generated.h"
#include "game/angles.h"
#include "game/states.h"
#include <cmath>

namespace gk::parry::light {

const char* mask_name(Mask m) {
    switch (m) {
    case Mask::Idle: return "idle";
    case Mask::Pressed: return "pressed";
    case Mask::Swung: return "swung";
    case Mask::Charging: return "charging";
    default: return "unread";
    }
}

Read classify(const game::modifiers::States& s) {
    namespace st = game::states;
    const game::enums::Value* locks[] = {&st::air_jumps_disabled, &st::dash_disabled, &st::jump_disabled,
                                         &st::mantle_disabled, &st::ladder_disabled};
    const game::enums::Value* held[] = {&st::busy, &st::shooting_disabled, &st::aim_forward_pitch,
                                        &st::zoom_disabled};
    Read r;
    if (!s.known()) return r;
    for (const auto* v : locks) if (!v->usable()) return r;
    for (const auto* v : held) if (!v->usable()) return r;
    if (!st::in_charge_melee.usable() || !st::movement_input_disabled.usable()) return r;
    int locked = 0, holding = 0;
    for (const auto* v : locks) locked += s.has(*v);
    for (const auto* v : held) holding += s.has(*v);
    r.nine = locked == 5 && holding == 4;
    if (s.has(st::in_charge_melee) || s.has(st::movement_input_disabled)) r.mask = Mask::Charging;
    else if (r.nine) r.mask = Mask::Pressed;
    else if (!locked && s.has(st::aim_forward_pitch) && s.has(st::zoom_disabled)) r.mask = Mask::Swung;
    else r.mask = Mask::Idle;
    return r;
}

uint64_t Light::key() const {
    return (uint64_t(handle) << 32) | uint32_t(uint64_t(first() * 1000));
}

Book::Entry* Book::slot(uint32_t handle) {
    for (Entry& e : entries)
        if (e.handle == handle) return &e;
    Entry* pick = nullptr;
    for (Entry& e : entries)
        if (!e.handle) { pick = &e; break; }
    if (!pick) {
        pick = entries;
        for (Entry& e : entries)
            if (e.at < pick->at) pick = &e;
    }
    *pick = {handle};
    return pick;
}

Cue Book::read(uint32_t handle, Read r, double now, float max_hold, float tick) {
    if (!handle || !std::isfinite(now)) return Cue::None;
    Entry* e = slot(handle);
    if (now < e->at) return Cue::None;
    const bool was_read = e->read, was_nine = e->nine;
    const bool continuous = now - e->at <= 2 * tick;
    e->at = now;
    e->read = r.mask != Mask::Unread;
    e->nine = e->read && r.nine;
    Light& l = e->light;
    // A first charge sample can already have all nine bits set.
    if (r.mask == Mask::Charging) {
        if (!r.nine && (!l.press || l.heavy || l.landed || now - l.press > max_hold + 2 * tick))
            return Cue::None;
        if (l.heavy > 0 && was_nine) return Cue::None;
        if (!(l.press > 0) || l.landed || now - l.press > max_hold + 2 * tick) l = {handle};
        l.heavy = now;
        return Cue::Heavy;
    }
    if (r.mask == Mask::Pressed && r.nine && was_read && !was_nine) {
        l = {handle, now};
        return Cue::Press;
    }
    // Require a continuous transition. Idle or a gap in the reads
    // breaks the link between a press and an unrelated unlocked mask.
    if (r.mask == Mask::Swung && continuous && was_nine && l.press > 0 && !l.swing && !l.heavy && !l.landed &&
        now - l.press <= max_hold + 2 * tick) {
        l.swing = now;
        return Cue::Swing;
    }
    return Cue::None;
}

Cue Book::particle(uint32_t handle, double at, float max_hold, float rtt, float tick) {
    if (!handle || !std::isfinite(at)) return Cue::None;
    Entry* e = slot(handle);
    Light& l = e->light;
    if (at < e->at || (l.heavy && at - l.heavy <= max_hold + rtt + 2 * tick) ||
        (l.landed && at - l.landed <= rtt + 2 * tick)) return Cue::None;
    e->at = at;
    if (l.press > 0 && !l.landed && !(l.heavy > 0) && at >= l.press && at - l.press <= max_hold + rtt + 2 * tick) {
        if (l.swing > 0) return Cue::None;   // the locks told it first
        l.swing = at;
        l.by_particle = true;
        return Cue::Swing;
    }
    // The same swing told twice.
    if (l.swing > 0 && !(l.heavy > 0) && std::fabs(at - l.swing) <= rtt + 2 * tick) return Cue::None;
    l = {handle, 0, at};
    l.by_particle = true;
    return Cue::Swing;
}

void Book::finish(uint32_t handle, double at) {
    if (!handle || !(at > 0) || !std::isfinite(at)) return;
    Entry* e = slot(handle);
    if (at < e->light.first()) return;
    e->light.landed = at;
}

int Book::open(Light* out, int max, double now, double within, bool presses) const {
    int n = 0;
    for (const Entry& e : entries) {
        const Light& l = e.light;
        if (n >= max || !l.handle || l.heavy || l.landed || l.pressed) continue;
        const double cue = l.swing > 0 ? l.swing : presses ? l.press : 0;
        if (!(cue > 0 && now >= cue && now - cue <= within)) continue;
        out[n++] = l;
    }
    return n;
}

bool Book::last(uint32_t handle, Light& out) const {
    for (const Entry& e : entries)
        if (handle && e.handle == handle && e.light.handle) {
            out = e.light;
            return true;
        }
    return false;
}

void Book::mark_pressed(uint32_t handle, uint64_t key) {
    for (Entry& e : entries)
        if (handle && e.handle == handle && e.light.handle && e.light.key() == key) e.light.pressed = true;
}

bool window(const Light& l, double now, float rtt, float delay_max, float max_hold, float tick, float& earliest,
            float& latest) {
    earliest = latest = 0;
    const double cue = l.swing > 0 ? l.swing : l.press;
    if (l.heavy || l.landed || l.pressed || !(cue > 0 && cue <= now) || !std::isfinite(now) ||
        !(rtt >= 0 && rtt < 1 && delay_max >= 0 && delay_max < 1 && max_hold > 0 && max_hold < 1 && tick > 0 &&
          tick < 1)) return false;
    const float delay = std::fmin(delay_max, rtt + 2 * tick);
    if (l.swing > 0) {
        latest = delay - rtt - float(now - l.swing);
    } else {
        // Seen from where a press sent now reaches the server, the
        // attacker's press came a round trip before we read it.
        const float press = float(l.press - now) - rtt;
        earliest = std::fmax(0.f, press + tick);
        latest = press + max_hold + delay;
    }
    return latest >= tick;
}

Reach reach_for(bool press) {
    return {melee_data::kAttackLength + (press ? 0.f : kGateExtra), melee_data::kHalfAngle + kGateAngleExtra,
            kGateClose};
}

bool gate(V3 a, float eye_yaw, V3 me, float reach, float half_angle, float close) {
    const float d = distance(a, me);
    if (!std::isfinite(d) || !std::isfinite(eye_yaw)) return false;
    if (d <= close) return true;
    if (d > reach) return false;
    const float bearing = std::atan2(me.y - a.y, me.x - a.x) * 57.29578f;
    return std::fabs(game::wrap180(bearing - eye_yaw)) <= half_angle;
}

} // namespace gk::parry::light
