#include "features/combat/incoming.h"
#include "features/combat/forecast.h"
#include "features/parry/lunge.h"
#include "game/server.h"
#include "core/log.h"
#include "core/mem.h"
#include "game/angles.h"
#include "game/los.h"
#include "game/convars.h"
#include "game/entities.h"
#include "game/fields.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace gk::combat::incoming {
namespace {
namespace M = game::melee;

constexpr float kPi = 3.14159265f;
constexpr double kAhead = 1.5;          // seconds of path: past any dash, its hit and a landing
constexpr float kScanRange = 900;       // an attacker farther than this can't reach in a dash
// Other bodies its dash can touch: within a full dash and its contact
// distance of the attacker (lunge.h: about 268 u on the ground, more with
// items), the nearest kept.
constexpr float kOthersRange = 700;
constexpr int kOthers = 24;

V3 cross(V3 a, V3 b) {
    return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x};
}

bool finite(V3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

bool urgent_first(const Danger& a, const Danger& b) {
    if (a.sure != b.sure) return a.sure;
    return a.earliest < b.earliest;
}
} // namespace

const char* from_name(From f) {
    switch (f) {
    case From::Queued: return "queued";
    case From::Dash: return "dash";
    case From::Punch: return "punch";
    case From::Heard: return "heard";
    case From::LightSwing: return "light swing";
    default: return "none";
    }
}

bool overlaps(V3 origin, V3 facing, float reach, float half_angle, float width,
              V3 feet, const Body& body, Impact* impact) {
    const V3 center = feet + body.center(), e = body.extent(), d = center - origin;
    if (!finite(d) || !finite(e) || !finite(facing) || !(e.x > 0 && e.y > 0 && e.z > 0 &&
        reach > 0 && width >= 0 && half_angle > 0 && half_angle < 90) || !std::isfinite(reach + width)) return false;
    const V3 nearest{std::max(0.f, std::fabs(d.x) - e.x), std::max(0.f, std::fabs(d.y) - e.y),
                     std::max(0.f, std::fabs(d.z) - e.z)};
    const float gap = length(nearest);
    if (impact) *impact = {origin, center, gap, reach};
    if (gap > reach) return false;

    // The server intersects the results of two shape queries by entity.
    // Keep the box intact for the second query, even outside the sphere.
    const V3 f = game::forward({facing.x, facing.y});
    const V3 yaw = game::forward({0, facing.y});
    const V3 side{-yaw.y, yaw.x, 0}, up = cross(f, side);
    const float end = reach * std::tan(half_angle * kPi / 180);
    constexpr int sides = 16;
    static const auto circle = [] {
        std::array<gk::Point, sides> points{};
        for (int i = 0; i < sides; ++i) {
            const float a = i * (2 * kPi / sides);
            points[i] = {std::cos(a), std::sin(a)};
        }
        return points;
    }();
    V3 points[2 * sides];
    for (int i = 0; i < sides; ++i) {
        const V3 radial = side * circle[i].x + up * circle[i].y;
        points[i] = radial * width;
        points[i + sides] = f * reach + radial * end;
    }
    // Separating axes for two convex polyhedra: both sets of face normals
    // and every pair of edge directions. Opposite rim edges are parallel.
    const auto apart = [&](V3 axis) {
        const float mid = dot(axis, d);
        const float r = std::fabs(axis.x)*e.x + std::fabs(axis.y)*e.y + std::fabs(axis.z)*e.z;
        // Roundoff at a shared face must not separate touching shapes.
        const float eps = 1e-4f * length(axis);
        bool below = true, above = true;
        for (V3 p : points) {
            const float v = dot(axis, p);
            below &= v < mid - r - eps;
            above &= v > mid + r + eps;
            if (!below && !above) return false;
        }
        return true;
    };
    constexpr V3 axes[] = {{1,0,0}, {0,1,0}, {0,0,1}};
    if (apart(f)) return false;
    for (V3 axis : axes) if (apart(axis)) return false;
    for (int i = 0; i < sides; ++i) {
        const V3 rim = points[sides + (i+1)%sides] - points[sides+i];
        const V3 edge = points[sides+i] - points[i];
        if (apart(cross(rim, edge))) return false;
        for (V3 axis : axes)
            if (apart(cross(axis, edge)) || (i < sides/2 && apart(cross(axis, rim)))) return false;
    }
    return true;
}

bool clear_path(uint32_t attacker, V3 start, const Impact& hit) {
    // Trace back from our predicted position. The command trace skips us.
    using game::los::Seen;
    if (game::los::segment(hit.target, hit.origin, attacker) != Seen::Visible) return false;
    // The end of a predicted lunge can be on our side of a wall. Check
    // the travel as well, starting outside the attacker's current hull.
    return distance(start, hit.origin) <= 1 || game::los::segment(hit.origin, start, attacker) == Seen::Visible;
}

Body body_from(V3 mins, V3 maxs, uint32_t handle) {
    Body b;
    b.handle = handle;
    if (!finite(mins) || !finite(maxs)) return b;
    const float h = maxs.z - mins.z, r = (maxs.x - mins.x) * .5f;
    if (std::isfinite(h) && std::isfinite(r) && h >= 1 && h < 1000 && r >= 1 && r < 200 &&
        maxs.y > mins.y && maxs.y - mins.y < 400) {
        b.measured = true;
        b.half_y = (maxs.y - mins.y) * .5f;
        b.shift = {(mins.x + maxs.x) * .5f, (mins.y + maxs.y) * .5f};
        b.radius = r;
        b.low = mins.z;
        b.high = maxs.z;
    }
    return b;
}

// Our hull, from the pawn's collision bounds; a standing hero's size when
// they don't read.
Body body_of(const game::LocalPlayer& lp) {
    namespace f = game::fields;
    Body b;
    b.handle = lp.pawn;
    if (!lp.entity || !f::entity::collision.usable() || !f::collision::mins.usable() ||
        !f::collision::maxs.usable()) return b;
    const uintptr_t coll = lp.entity + f::entity::collision;
    V3 mins, maxs;
    if (!mem::read(coll + f::collision::mins, &mins, sizeof mins) ||
        !mem::read(coll + f::collision::maxs, &maxs, sizeof maxs)) return b;
    return body_from(mins, maxs, lp.pawn);
}

// The trigger's query (the same one the strike collects its victims with)
// takes every unit the attacker's ability may target: its enemies, a hero
// or trooper of the other team among them. The world holds our teammates
// and lane troopers; the neutral camps and summons it doesn't hold.
int others(const game::World& w, uint32_t attacker, V3 near, float range, Other* out, int max) {
    if (!out || max <= 0 || !w.local.valid || w.local.team <= 1 || !finite(near) || !(range > 0)) return 0;
    int n = 0;
    // The nearest `max` kept: a full list gives up its farthest.
    auto add = [&](uint32_t handle, V3 feet, V3 velocity, V3 mins, V3 maxs) {
        if (!handle || handle == attacker || !finite(feet)) return;
        const float d = distance(feet, near);
        if (!(d <= range)) return;
        const Body body = body_from(mins, maxs, handle);
        if (!body.measured) return;
        int at = n;
        if (n >= max) {
            at = 0;
            for (int k = 1; k < n; ++k)
                if (distance(out[k].feet, near) > distance(out[at].feet, near)) at = k;
            if (!(d < distance(out[at].feet, near))) return;
        } else {
            ++n;
        }
        out[at] = {handle, feet, finite(velocity) ? velocity : V3{}, body};
    };
    for (int i = 0; i < w.heroes; ++i) {
        const game::Hero& h = w.hero[i];
        if (h.enemy || !h.alive || h.dormant || h.handle == w.local.pawn) continue;
        add(h.handle, h.origin, h.velocity, h.mins, h.maxs);
    }
    for (int i = 0; i < w.units; ++i) {
        const game::Unit& u = w.unit[i];
        if (u.kind != game::UnitKind::Trooper || u.enemy || u.team != w.local.team || !u.alive || u.dormant) continue;
        add(u.handle, u.origin, u.velocity, u.mins, u.maxs);
    }
    return n;
}

const char* body_name(const game::World& w, uint32_t handle) {
    for (int i = 0; i < w.heroes; ++i)
        if (w.hero[i].handle == handle) return w.hero[i].name;
    for (int i = 0; i < w.units; ++i)
        if (w.unit[i].handle == handle && w.unit[i].kind == game::UnitKind::Trooper) return "a trooper";
    return "another body";
}

Danger assess(const Swing& c, const Body& me) {
    Danger d;
    const M::Swing& s = c.swing;
    if (!s.known) return d;
    d.attacker = s.pawn;
    d.kind = s.kind;

    // Queued on us: sure, with the server's deadline.
    for (int i = 0; i < s.pending && i < M::Swing::kMaxPending; ++i) {
        const M::Pending& p = s.hits[i];
        if (!me.handle || p.victim != me.handle || !std::isfinite(p.deadline)) continue;
        const float in = std::max(0.f, p.deadline - s.now);
        if (d.from == From::None || in < d.earliest) {
            d.from = From::Queued;
            d.sure = true;
            d.parryable = p.parryable;
            d.earliest = d.latest = in;
        }
    }
    if (d.sure || s.phase != M::Phase::Dashing || !s.attack.known ||
        !std::isfinite(s.state_start + s.dash_start + s.now + s.min_dash + s.collision + s.attack.timeout) ||
        !(s.attack.timeout > 0 && s.min_dash >= 0 && s.collision >= 0)) return d;

    // A dash: when it triggers.
    float trigger = std::max(0.f, s.state_start + s.attack.timeout - s.now);
    if (s.attack.wait_ground && c.land_in > trigger) trigger = c.land_in;
    const float contact_from = std::max(0.f, s.dash_start + s.min_dash - s.now);
    if (c.attacker.n < 1 || c.target.n < 1 || !(c.attacker.dt > 0) ||
        !std::isfinite(trigger) || !std::isfinite(contact_from)) return d;
    const auto touches = [&](float t, float range, Impact* hit) {
        return overlaps(c.attacker.at(t) + c.center, s.facing, range, s.half_angle, s.attack.cone,
                        c.target.at(t), me, hit);
    };
    // Another of its enemies in contact at `t`: its handle, else 0.
    const auto other_touches = [&](float t) -> uint32_t {
        for (int k = 0; c.others && k < c.others_n; ++k) {
            const Other& o = c.others[k];
            if (overlaps(c.attacker.at(t) + c.center, s.facing, s.collision, s.half_angle, s.attack.cone,
                         o.feet + o.velocity * t, o.body, nullptr))
                return o.handle ? o.handle : 1;
        }
        return 0;
    };
    const double span = std::min(c.attacker.span(), c.target.span());
    bool contact = false;
    // The first contact with another body, if one comes before ours.
    uint32_t stopped = 0;
    float stop_at = 0;
    for (int i = 0; s.collision > 0 && i < c.attacker.n; ++i) {
        const float t = contact_from + i * c.attacker.dt;
        if (t >= trigger || t > span) break;
        if (touches(t, s.collision, nullptr)) {
            trigger = t;
            contact = true;
            break;
        }
        if (!stopped)
            if (const uint32_t o = other_touches(t)) {
                stopped = o;
                stop_at = t;
            }
    }
    if (stopped) {
        // The dash ends there. Named only when the strike from there misses
        // us and the dash without that body would have caught us.
        if (!touches(stop_at, s.reach, &d.impact)) {
            if (trigger <= span && touches(trigger, s.reach, nullptr)) {
                d.stopped_by = stopped;
                d.stopped_at = stop_at;
            }
            return d;
        }
        trigger = stop_at;
        contact = true;
    } else if (trigger > span || !touches(trigger, s.reach, &d.impact)) {
        return d;
    }
    d.impact.contact = contact;
    d.from = From::Dash;
    d.parryable = s.attack.parryable;
    d.earliest = trigger;
    // The hit is dealt on the first tick at or after its delay, which the
    // server caps at delay_max.
    const float dt = c.attacker.dt;
    d.latest = trigger + dt * std::ceil(std::max(0.f, c.delay_max) / dt - 1e-4f);
    return d;
}

// The query is centred one half-height along the surface normal. Project
// the hull onto that axis and test radial clearance against the box.
bool punch_overlap(const M::Punch& p, V3 feet, const Body& me, Impact& impact) {
    const V3 center = feet + me.center(), e = me.extent(), n = p.normal;
    if (!finite(center) || !finite(p.at) || !finite(e) || !(e.x > 0 && e.y > 0 && e.z > 0) ||
        !(p.radius > 0 && p.half_height > 0 && std::fabs(dot(n,n) - 1) < .01f) ||
        !std::isfinite(p.radius + p.half_height)) return false;
    const V3 d = center - p.at;
    const float along = dot(d, n);
    const float extent = std::fabs(n.x)*e.x + std::fabs(n.y)*e.y + std::fabs(n.z)*e.z;
    if (along < 0 || along > 2 * p.half_height + extent) return false;
    // Closest point on the axis to the hull. For an oblique portal the
    // projection of the box centre need not be its closest approach.
    auto gap = [&](float t) {
        const V3 v = d - n*t;
        return v - V3{std::clamp(v.x, -e.x, e.x), std::clamp(v.y, -e.y, e.y), std::clamp(v.z, -e.z, e.z)};
    };
    float lo = along - extent, hi = along + extent;
    for (int i = 0; i < 16; ++i) {
        const float mid = (lo + hi) * .5f;
        if (dot(gap(mid), n) > 0) lo = mid;
        else hi = mid;
    }
    impact = {p.at, center, length(gap((lo + hi) * .5f)), p.radius};
    return impact.gap <= p.radius;
}

Danger assess(const M::Punch& p, const Track& target, const Body& me) {
    Danger d;
    if (!p.winding_up() || target.n < 1) return d;
    const float in = p.next - p.now;
    // Where we'll be when it lands: inside its cylinder.
    if (!punch_overlap(p, target.at(in), me, d.impact)) return d;
    d.from = From::Punch;
    d.attacker = p.pawn;
    d.parryable = true;
    d.earliest = in;
    d.latest = in;
    return d;
}

int scan(const game::World& w, Danger* out, int max, int* seen) {
    if (seen) *seen = 0;
    if (!w.in_match || !w.local.valid || !out || max <= 0) return 0;
    const game::LocalPlayer& lp = w.local;
    const Body me = body_of(lp);
    const float tick = game::server::interval();
    if (!(tick > 0 && tick < 1)) return 0;
    game::motion::Rules rules = live_rules();
    rules.tick = tick;
    // Our path, by the game's movement: a jump or a fall arcs under gravity
    // and stops on the floor. A straight line only when that can't be had.
    Track mine;
    const game::Hero* self = nullptr;
    for (int i = 0; i < w.heroes && !self; ++i)
        if (w.hero[i].handle == lp.pawn) self = &w.hero[i];
    if (!self || !forecast(*self, lp.origin, kAhead, rules, mine) || mine.n < 1) {
        mine = {};
        mine.dt = tick;
        mine.n = std::min(Track::kMax, (int)(kAhead / mine.dt) + 1);
        for (int i = 0; i < mine.n; ++i) mine.p[i] = lp.origin + lp.velocity * (i * mine.dt);
    }
    const float delay_max = game::convars::get_or("citadel_melee_hit_delay_max_time", .16f);
    int n = 0;
    Other near[kOthers];
    for (int i = 0; i < w.heroes; ++i) {
        const game::Hero& h = w.hero[i];
        if (!h.enemy || !h.alive || h.dormant) continue;
        const uintptr_t pawn = game::ents::from_handle(h.handle);
        if (!pawn) continue;
        Swing c;
        c.others = near;
        c.others_n = others(w, h.handle, h.origin, kOthersRange, near, kOthers);
        if (distance(h.origin, lp.origin) <= kScanRange && M::swing(pawn, c.swing)) {
            if (seen) ++*seen;
            // Idle, charging or attacking: only its queued hits count, and
            // those need no path. A dash needs the attacker's.
            if (c.swing.phase == M::Phase::Dashing && me.measured && finite(h.mins) && finite(h.maxs) &&
                h.maxs.z > h.mins.z && c.swing.attack.known) {
                const auto& s = c.swing;
                if (s.kind == M::Kind::Heavy || s.kind == M::Kind::HeavyAir) {
                    parry::lunge::Attacker a;
                    a.feet = h.origin;
                    a.velocity = h.velocity;
                    a.dash_dir = s.dash_dir;
                    a.view_yaw = s.facing.y;
                    a.pitch = s.facing.x;
                    a.air = s.kind == M::Kind::HeavyAir;
                    a.travel = parry::lunge::travel_of(h);
                    a.t = s.now - s.dash_start;
                    if (!a.air || length(a.dash_dir) > .5f) parry::lunge::path(a, tick, c.attacker);
                } else {
                    forecast(h, h.origin, kAhead, rules, c.attacker);
                }
            }
            c.target = mine;
            c.center = (h.mins + h.maxs) * .5f;
            c.delay_max = delay_max;
            if (!h.ground && h.has_floor)
                for (int k = 0; k < c.attacker.n; ++k)
                    if (c.attacker.p[k].z <= h.floor + 1) { c.land_in = k * c.attacker.dt; break; }
            const Danger d = assess(c, me);
            if (d.coming() && n < max && (d.sure || clear_path(h.handle, h.origin + c.center, d.impact))) out[n++] = d;
            // One line per dash that another body stops short of us.
            static uint64_t told = 0;
            const uint64_t key = (uint64_t(h.handle) << 32) | uint32_t(uint64_t(c.swing.dash_start * 1000));
            if (d.stopped_by && told != key) {
                told = key;
                GK_INFO("[parry] %s %s left: its dash ends on %s in %.3f s, its strike from there short of you, "
                        "%.1f m away", h.name, M::kind_name(c.swing.kind), body_name(w, d.stopped_by), d.stopped_at,
                        distance(h.origin, lp.origin) / 39.37f);
            }
        }
        M::Punch p;
        if (M::punch(pawn, p)) {
            const Danger d = assess(p, mine, me);
            if (d.coming() && n < max) out[n++] = d;
        }
    }
    std::sort(out, out + n, urgent_first);
    return n;
}

} // namespace gk::combat::incoming
