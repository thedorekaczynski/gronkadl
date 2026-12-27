#include "features/parry/light.h"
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
    const bool was_read = e->read, was_nine = e->nine;
    e->at = now;
    e->read = r.mask != Mask::Unread;
    e->nine = e->read && r.nine;
    if (!e->read) return Cue::None;
    Light& l = e->light;
    if (r.nine && was_read && !was_nine) {
        l = {handle, now};
        return Cue::Press;
    }
    if (l.press > 0 && !(l.swing > 0) && !(l.heavy > 0)) {
        if (r.mask == Mask::Charging) {
            l.heavy = now;
            return Cue::Heavy;
        }
        if (r.mask == Mask::Swung && now - l.press <= max_hold + 2 * tick) {
            l.swing = now;
            return Cue::Swing;
        }
    }
    return Cue::None;
}

Cue Book::particle(uint32_t handle, double at, float max_hold, float rtt, float tick) {
    if (!handle || !std::isfinite(at)) return Cue::None;
    Entry* e = slot(handle);
    if (e->at < at) e->at = at;
    Light& l = e->light;
    if (l.press > 0 && !(l.heavy > 0) && at >= l.press && at - l.press <= max_hold + rtt + 2 * tick) {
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

int Book::open(Light* out, int max, double now, double within) const {
    int n = 0;
    for (const Entry& e : entries) {
        const Light& l = e.light;
        if (n >= max || !l.handle || l.heavy > 0) continue;
        const double last = l.swing > l.press ? l.swing : l.press;
        if (!(last > 0) || now - last > within || last - now > within) continue;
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
    if (l.heavy > 0 || !(l.press > 0 || l.swing > 0) || !std::isfinite(now) || !(rtt >= 0 && rtt < 1) ||
        !(delay_max >= 0 && delay_max < 1) || !(max_hold > 0 && max_hold < 1) || !(tick > 0 && tick < 1))
        return false;
    const float delay = std::fmin(delay_max, rtt + 2 * tick);
    if (l.swing > 0) {
        earliest = (float)(l.swing - rtt - now);
        latest = earliest + delay;
    } else {
        const float press = (float)(l.press - rtt - now);
        earliest = press + tick;
        latest = press + max_hold + delay;
    }
    return std::isfinite(earliest) && std::isfinite(latest) && latest >= 0;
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
