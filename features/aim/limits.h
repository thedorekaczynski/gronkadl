// features/aim/limits.h - what Unsafe mode unlocks, and the correction
// limits every pSilent turn stays inside.
//
// Without Unsafe mode the Head aim point, a Hit chance over kSafeHitChance
// and headshots on more than kSafeHeadCeiling of engagements can't be
// chosen (settings.h): the menu greys Head out and ends its sliders at the
// caps, a key's value included, and Limit headshots stays on. Nothing past
// a limit is kept either: hold_limits() brings a saved value or a key's
// value down to its cap, and moves an aim point of Head to Chest. pSilent
// reads the same rules through caps() for the commands before that runs,
// and never aims at Head without Unsafe mode.
//
// The correction limits are fixed (kLimits) and always applied, Unsafe mode
// or not; nothing in the menu sets them. A turn is measured where it lands:
// the point a shot along the written angles reaches at the target's
// distance, against the point the player's own shot reaches there. The
// difference is taken in the view's axes as the engine names them (X along
// the line of sight, Y sideways, Z up and down), so the same turn on screen
// measures the same whichever way the player faces. Both shots carry the gun's vertical bias
// and its recoil, so only the turn itself counts. A turn of 90 degrees or
// more is never inside: the target is beside or behind the view.
#pragma once
#include "core/base.h"
#include "features/aim/settings.h"
#include "game/angles.h"
#include "platform/binds.h"
#include <algorithm>
#include <cmath>

namespace gk::aim {

// What one command applies, from the settings read once.
struct Caps {
    int percent = 100;          // Hit chance
    bool heads = false;         // the headshot limit is on
    float ceiling = 100;        // its ceiling, percent of engagements
    bool head_locked = false;   // the aim point is Head without Unsafe mode: aim at nothing
};
inline Caps caps(bool unsafe, int percent, bool heads, float ceiling, int aimed_at) {
    if (unsafe) return {percent, heads, ceiling, false};
    return {std::min(percent, kSafeHitChance), true, std::fmin(ceiling, kSafeHeadCeiling), aimed_at == Head};
}

// Without Unsafe mode, brings everything past a limit back inside it: a
// saved value or a key's value over its cap down to the cap, an aim point
// of Head (saved or a key's) to Chest, Limit headshots on. Nothing with
// Unsafe mode on. The menu's thread (each frame).
inline void hold_limits() {
    if (unsafe_mode) return;
    const auto number = [](auto& v) {
        const auto top = v.top();
        if (v.stored() > top) v.set(top);
        if (const auto b = binds::find(&v); b && b->value > top) binds::set(&v, b->vk, b->mode, top);
    };
    number(legit_chance);
    number(aggressive_chance);
    number(head_ceiling);
    if (point.locked(point.stored())) point.set(Chest);
    if (const auto b = binds::find(&point); b && point.locked(point.clamp((int)std::lround(b->value))))
        binds::set(&point, b->vk, b->mode, Chest);
    if (!limit_heads.stored()) limit_heads.set(true);
}

// The correction limits, in units at the target's distance.
struct Bounds {
    float x = 100, y = 80, z = 80, total = 170;
};
inline constexpr Bounds kLimits{};

// The turn from `own` (the angles the player's own shot flies along) to
// `shot` (the written shot's), as a distance at `range`: x along the line
// of sight, y sideways, z up and down.
inline V3 correction(game::Angles own, game::Angles shot, float range) {
    constexpr float kRadians = 3.14159265f / 180;
    const V3 f = game::forward(own), s = game::forward(shot);
    const float yaw = own.yaw * kRadians;
    // The view's sideways axis is level whatever the pitch; up completes it.
    const V3 right{std::sin(yaw), -std::cos(yaw), 0};
    const V3 up{right.y * f.z - right.z * f.y, right.z * f.x - right.x * f.z, right.x * f.y - right.y * f.x};
    const V3 d = (s - f) * range;
    return {dot(d, f), dot(d, right), dot(d, up)};
}

// Whether the turn stays inside `b`. Unknown (NaN) is outside.
inline bool inside(game::Angles own, game::Angles shot, float range, const Bounds& b) {
    if (!(dot(game::forward(own), game::forward(shot)) > 0)) return false;
    const V3 c = correction(own, shot, range);
    return std::fabs(c.x) <= b.x && std::fabs(c.y) <= b.y && std::fabs(c.z) <= b.z && length(c) <= b.total;
}

} // namespace gk::aim
