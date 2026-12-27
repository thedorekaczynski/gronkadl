#include "features/combat/sidestep.h"
#include "features/combat/sweep.h"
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

void ways(float yaw, Way out[8]) {
    // Forward, forward-left, left, back-left, back, back-right, right,
    // forward-right: counter-clockwise from where you look (Source axes, y
    // left of x).
    static constexpr float kKeys[8][2] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};
    const float cy = std::cos(yaw * kPi / 180), sy = std::sin(yaw * kPi / 180);
    for (int i = 0; i < 8; ++i) {
        const float f = kKeys[i][0], l = kKeys[i][1];
        // Forward is (cy, sy); left is (-sy, cy).
        V3 d{f * cy - l * sy, f * sy + l * cy, 0};
        const float n = std::hypot(d.x, d.y);
        out[i] = {f, l, d * (1 / n)};
    }
}

float room(const threats::Danger& d, const Me& me, const Dash& dash, V3 dir) {
    if (!d.spatial()) return -1e9f;
    const float start = d.area ? d.earliest : std::max(0.f, d.launch);
    const float end = d.area ? d.latest : std::min(d.launch + d.life, threats::kAhead);
    if (!(start >= 0 && end >= start && end <= threats::kAhead) || (d.area && !(d.radius > 0))) return -1e9f;
    const bool dashing = dir.x != 0 || dir.y != 0;
    // A slow may shorten the dash by up to `cut`: a way counts the lesser
    // room of the full dash and the shortest.
    Dash shortest = dash;
    shortest.distance = dash.distance * (1 - std::clamp(dash.cut, 0.f, 1.f));
    const bool both = dashing && shortest.distance < dash.distance;
    // Only the start and end of a dash change the relative velocity.
    auto clearance = [&](const Dash& move) {
        // Binding Word measures the pawn's displacement from its mark.
        // The pawn's hull is not part of the required distance.
        if (d.area && d.threat && d.threat->prediction == game::threats::Prediction::Escape) {
            const V3 offset = d.center - feet_at(me, move, dir, start);
            return std::hypot(offset.x, offset.y) - d.radius;
        }
        auto relative = [&](float t) {
            if (d.area) {
                V3 offset = d.center - feet_at(me, move, dir, t);
                // Require horizontal clearance even on a different elevation.
                offset.z = me.body.low + me.body.radius;
                return offset;
            }
            return d.line_at(t) - feet_at(me, move, dir, t);
        };
        // The dash's starts and ends change the relative velocity; a falling
        // line also bends, so it is cut into chords that stray under 2 u.
        float at[48];
        int n = 0;
        auto mark = [&](float t) { if (t > start && t < end && n < 47) at[n++] = t; };
        const float second = 2 * move.start + move.duration;
        mark(move.start);
        mark(move.start + move.duration);
        if (move.twice) {
            mark(second);
            mark(second + move.duration);
        }
        if (d.line && d.gravity > 0 && std::isfinite(d.gravity)) {
            const float h = std::max(.02f, std::sqrt(16.f / d.gravity));
            for (float t = start + h; t < end && n < 47; t += h) mark(t);
        }
        std::sort(at, at + n);
        at[n++] = end;
        float least = 1e9f;
        V3 a = relative(start);
        for (int i = 0; i < n; ++i) {
            const V3 b = relative(at[i]);
            least = std::min(least, Sweep(a, b, me.body, d.area ? d.radius : d.size).gap());
            a = b;
        }
        return least;
    };
    float least = clearance(dash);
    if (both) least = std::min(least, clearance(shortest));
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
    // A charged shot held on you can go out at any moment: its lines are
    // counted from now on every command, so waiting never runs out.
    for (int k = 0; k < n; ++k)
        if (d[k]->threat && d[k]->threat->charged()) return true;
    Dash later = dash;
    // For a fast projectile a small error in command arrival can consume
    // the entire margin. Leave two more ticks for the movement to start.
    bool line = false;
    for (int k = 0; k < n; ++k) line |= d[k]->line;
    later.start += (line ? 4 : 2) * tick;
    return !best(d, n, me, later, spare, allowed).clears;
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
