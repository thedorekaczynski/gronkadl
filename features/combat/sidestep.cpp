#include "features/combat/sidestep.h"
#include "features/combat/sweep.h"
#include "game/angles.h"
#include <algorithm>
#include <cmath>

namespace gk::combat::sidestep {
namespace {

constexpr float kPi = 3.14159265f;

// Your feet `t` seconds from now, dashing along `dir` (zero: not dashing).
V3 feet_at(const Me& me, const Dash& dash, V3 dir, float t) {
    const bool dashing = dir.x != 0 || dir.y != 0;
    if (!dashing) return me.feet + me.velocity * t;
    const float before = std::min(t, dash.start);
    const auto share = [&](float start) {
        return dash.duration > 0 ? std::clamp((t - start) / dash.duration, 0.f, 1.f) : 1.f;
    };
    float progress = share(dash.start);
    if (dash.twice) progress += share(2 * dash.start + dash.duration);
    return me.feet + V3{me.velocity.x * before, me.velocity.y * before, me.velocity.z * t}
           + dir * (dash.distance * progress);
}

} // namespace

V3 movement(float yaw, float forward, float left) {
    const float n = std::hypot(forward, left);
    if (!(n > 0) || !std::isfinite(n + yaw)) return {};
    const float c = std::cos(yaw * kPi / 180), s = std::sin(yaw * kPi / 180);
    return {(forward * c - left * s) / n, (forward * s + left * c) / n, 0};
}

float margin(const Me& me, const Dash& dash, float tick) {
    const auto& b = me.body;
    const float corner = std::hypot(b.radius + std::fabs(b.shift.x), b.half_y + std::fabs(b.shift.y));
    const float travel = 2 * tick * dash.distance / dash.duration;
    return corner - b.radius + std::max(8.f, travel);
}

void ways(float yaw, Way out[8]) {
    // Forward, forward-left, left, back-left, back, back-right, right,
    // forward-right: counter-clockwise from where you look (Source axes, y
    // left of x).
    static constexpr float kKeys[8][2] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};
    for (int i = 0; i < 8; ++i) {
        const float f = kKeys[i][0], l = kKeys[i][1];
        out[i] = {f, l, movement(yaw, f, l)};
    }
}

const char* way_name(int i) {
    static constexpr const char* kNames[8] = {"forward", "forward left", "left", "back left",
                                              "back", "back right", "right", "forward right"};
    return i >= 0 && i < 8 ? kNames[i] : "?";
}

int travel_way(float yaw, V3 travel) {
    if (!std::isfinite(yaw) || !std::isfinite(travel.x) || !std::isfinite(travel.y) ||
        (!travel.x && !travel.y)) return -1;
    const float bearing = std::atan2(travel.y, travel.x) * 180 / kPi;
    return (8 + int(std::round(game::wrap180(bearing - yaw) / 45))) % 8;
}

float room(const threats::Danger& d, const Me& me, const Dash& dash, V3 dir) {
    if (!d.spatial()) return -1e9f;
    const float start = d.area ? d.earliest : std::max(0.f, d.launch);
    const float end = d.area ? d.latest : std::min(d.launch + d.life, threats::kAhead);
    if (!(start >= 0 && end >= start && end <= threats::kAhead) || (d.area && !(d.radius > 0))) return -1e9f;
    const bool dashing = dir.x != 0 || dir.y != 0;
    Dash shortest = dash;
    shortest.distance *= 1 - std::clamp(dash.cut, 0.f, 1.f);
    const bool slowed = dashing && shortest.distance < dash.distance;
    const bool escape = d.area && d.threat && d.threat->prediction == game::threats::Prediction::Escape;
    auto relative = [&](const Dash& move, float t) {
        if (!d.area) return d.line_at(t) - feet_at(me, move, dir, t);
        V3 offset = d.center - feet_at(me, move, dir, t);
        // Require horizontal clearance even on a different elevation.
        offset.z = me.body.low + me.body.radius;
        return offset;
    };
    // At each instant all distances a slow permits lie on a segment
    // parallel to dir. The closest point is one end or the perpendicular
    // projection. Switch between those cases where either end crosses zero.
    auto nearest = [&](V3 full, V3 short_move) {
        if (!slowed) return full;
        return full - dir * std::clamp(dot(full, dir), std::min(0.f, dot(full - short_move, dir)), 0.f);
    };
    if (escape) {
        // Binding Word tests displacement from the mark without the hull.
        const auto v = nearest(relative(dash, start), relative(shortest, start));
        return std::hypot(v.x, v.y) - d.radius;
    }
    float at[48];
    int n = 0;
    auto mark = [&](float t) { if (t > start && t < end && n < 47) at[n++] = t; };
    const float second = 2 * dash.start + dash.duration;
    mark(dash.start);
    mark(dash.start + dash.duration);
    if (dash.twice) {
        mark(second);
        mark(second + dash.duration);
    }
    if (d.line && d.gravity > 0 && std::isfinite(d.gravity)) {
        const float h = std::max(.02f, std::sqrt(16.f / d.gravity));
        for (float t = start + h; t < end && n < 47; t += h) mark(t);
    }
    std::sort(at, at + n);
    at[n++] = end;
    float least = 1e9f;
    V3 a = relative(dash, start), sa = slowed ? relative(shortest, start) : a;
    V3 last = nearest(a, sa);
    for (int i = 0; i < n; ++i) {
        const V3 b = relative(dash, at[i]), sb = slowed ? relative(shortest, at[i]) : b;
        auto segment = [&](V3 to) {
            least = std::min(least, Sweep(last, to, me.body, d.area ? d.radius : d.size).gap());
            last = to;
        };
        if (slowed) {
            float turns[2];
            int count = 0;
            auto crossing = [&](float x, float y) {
                if (x * y < 0) turns[count++] = x / (x - y);
            };
            crossing(dot(a, dir), dot(b, dir));
            crossing(dot(sa, dir), dot(sb, dir));
            if (count == 2 && turns[1] < turns[0]) std::swap(turns[0], turns[1]);
            for (int j = 0; j < count; ++j) {
                const float t = turns[j];
                segment(nearest(a + (b - a) * t, sa + (sb - sa) * t));
            }
        }
        segment(nearest(b, sb));
        a = b;
        sa = sb;
    }
    return least;
}

Pick best(const threats::Danger* const* d, int n, const Me& me, const Dash& dash, float spare, unsigned allowed) {
    Pick out;
    out.standing = 1e9f;
    int lines = 0;
    for (int k = 0; k < n; ++k)
        if (d[k]->spatial()) {
            out.standing = std::min(out.standing, room(*d[k], me, dash, {}));
            ++lines;
        }
    if (!lines) {
        out.standing = -1e9f;
        return out;
    }
    Way w[8];
    ways(me.yaw, w);
    // Straight sideways of the first one's flight, flat: the tie-break.
    V3 flight{};
    for (int k = 0; k < n && !(flight.x || flight.y); ++k) {
        const float vlen = std::hypot(d[k]->velocity.x, d[k]->velocity.y);
        if (d[k]->line && vlen > 1e-3f) flight = {d[k]->velocity.x / vlen, d[k]->velocity.y / vlen, 0};
    }
    float best_side = -1;
    for (int i = 0; i < 8; ++i) {
        if (!(allowed & (1u << i))) continue;
        float r = 1e9f;
        for (int k = 0; k < n; ++k)
            if (d[k]->spatial()) r = std::min(r, room(*d[k], me, dash, w[i].dir));
        const float side = 1 - std::fabs(dot(w[i].dir, flight));   // 1: square to it, 0: along it
        const bool better = out.way < 0 || r > out.room + .5f || (std::fabs(r - out.room) <= .5f && side > best_side);
        if (better) {
            out.way = i;
            out.room = r;
            best_side = side;
        }
    }
    out.clears = out.way >= 0 && out.room > spare;
    return out;
}

Pick best(const threats::Danger& d, const Me& me, const Dash& dash, float spare) {
    const threats::Danger* one = &d;
    return best(&one, 1, me, dash, spare);
}

int reachable(const threats::Danger** d, int n, const Me& me, const Dash& dash, float spare) {
    if (n < 2) return n;
    int kept = 0;
    for (int i = 0; i < n; ++i) {
        const auto& x = *d[i];
        if (x.area && x.threat && x.threat->timed() && !best(x, me, dash, spare).clears) continue;
        d[kept++] = &x;
    }
    return kept;
}

bool commit(const threats::Danger* const* d, int n, const Me& me, const Dash& dash, float spare,
            float tick, Pick& out, unsigned allowed) {
    out = {};
    if (!d || n <= 0 || !(tick > 0 && tick < .1f && dash.duration > 0 && dash.distance > 0 &&
        dash.start >= 0 && spare >= 0) || !std::isfinite(dash.distance + dash.duration + dash.start + spare)) return false;
    out = best(d, n, me, dash, spare, allowed);
    if (!out.clears || out.standing > 0) return false;
    Dash later = dash;
    // For a fast projectile a small error in command arrival can consume
    // the entire margin. Leave two more ticks for the movement to start.
    // A moving projectile can miss the body and still land beside it.
    bool flight = false;
    for (int k = 0; k < n; ++k)
        flight |= d[k]->line || (d[k]->area && d[k]->threat && d[k]->threat->goes_off());
    // A moving blast can close and then reopen a path. Check each
    // intervening command, including one for setting up the direction.
    const int slack = flight ? 4 : 2;
    for (int i = 1; i <= slack + 1; ++i) {
        later.start = dash.start + i * tick;
        if (best(d, n, me, later, spare, allowed).clears) continue;
        out.prepare = i > slack;
        return !out.prepare;
    }
    return false;
}

bool calls(const threats::Danger& d, const Me& me, const Dash& dash, float early) {
    if (!d.spatial()) return false;
    // When it touches you: what it does may come later (a stun's delay).
    const float touch = d.earliest - (d.line && d.threat ? d.threat->after : 0);
    if (touch > dash.start + early) return false;        // not yet: the caster could still aim again
    return room(d, me, dash, {}) <= 0;                   // else it misses you anyway
}

bool due(const threats::Danger& d, const Me& me, const Dash& dash, float early, float spare, Pick& out) {
    out = {};
    if (!d.spatial()) return false;
    out = best(d, me, dash, spare);
    return calls(d, me, dash, early) && out.clears;
}

} // namespace gk::combat::sidestep
