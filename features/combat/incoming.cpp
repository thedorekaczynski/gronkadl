#include "features/combat/incoming.h"
#include "features/combat/forecast.h"
#include "core/mem.h"
#include "game/convars.h"
#include "game/entities.h"
#include "game/fields.h"
#include <algorithm>
#include <cmath>

namespace gk::combat::incoming {
namespace {
namespace M = game::melee;

constexpr float kPi = 3.14159265f;
constexpr double kAhead = 1.5;          // seconds of path: past any dash, its hit and a landing
constexpr float kScanRange = 900;       // an attacker farther than this can't reach in a dash

V3 direction(V3 angles) {
    const float p = angles.x * kPi / 180, y = angles.y * kPi / 180;
    return {std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), -std::sin(p)};
}

float horizontal(V3 a, V3 b) { return std::hypot(a.x - b.x, a.y - b.y); }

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
    default: return "none";
    }
}

bool reaches(V3 eye, V3 dir, float reach, float half_angle, V3 low, V3 high, float radius) {
    // Three points along the capsule's axis: its foot, middle and head.
    const V3 pts[3] = {low, (low + high) * .5f, high};
    const float limit = half_angle * kPi / 180;
    for (const V3& p : pts) {
        const V3 to = p - eye;
        const float d = length(to);
        if (d <= radius) return true;
        if (d > reach + radius) continue;
        const float angle = std::acos(std::clamp(dot(to, dir) / d, -1.f, 1.f));
        if (angle <= limit + std::asin(std::min(1.f, radius / d))) return true;
    }
    return false;
}

// Our hull, from the pawn's collision bounds; a standing hero's size when
// they don't read.
Body body_of(const game::LocalPlayer& lp) {
    namespace f = game::fields;
    Body b;
    b.handle = lp.pawn;
    if (!lp.entity) return b;
    const uintptr_t coll = lp.entity + f::entity::collision;
    const V3 mins = mem::rv<V3>(coll + f::collision::mins), maxs = mem::rv<V3>(coll + f::collision::maxs);
    const float h = maxs.z - mins.z, r = (maxs.x - mins.x) * .5f;
    if (std::isfinite(h) && std::isfinite(r) && h >= 1 && h < 1000 && r >= 1 && r < 200) {
        b.radius = r;
        b.low = mins.z;
        b.high = maxs.z;
    }
    return b;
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
        if (p.victim != me.handle) continue;
        const float in = std::max(0.f, p.deadline - s.now);
        if (d.from == From::None || in < d.earliest) {
            d.from = From::Queued;
            d.sure = true;
            d.parryable = p.parryable;
            d.earliest = d.latest = in;
        }
    }
    if (d.sure || s.phase != M::Phase::Dashing || !s.attack.known) return d;

    // A dash: when it triggers.
    float trigger = std::max(0.f, s.state_start + s.attack.timeout - s.now);
    if (s.attack.wait_ground && c.land_in > trigger) trigger = c.land_in;
    const float contact_from = std::max(0.f, s.dash_start + s.min_dash - s.now);
    if (s.collision > 0 && c.attacker.n > 1 && c.target.n > 1) {
        for (float t = contact_from; t < trigger; t += c.attacker.dt) {
            if (distance(c.attacker.at(t), c.target.at(t)) <= s.collision + me.radius) {
                trigger = t;
                break;
            }
        }
    }
    if (c.attacker.n < 1 || c.target.n < 1 || trigger > c.attacker.span() || s.reach <= 0) return d;

    // Who it catches then.
    const V3 eye = c.attacker.at(trigger) + V3{0, 0, c.eye};
    const V3 feet = c.target.at(trigger);
    const V3 low = feet + V3{0, 0, me.low + me.radius}, high = feet + V3{0, 0, std::max(me.low + me.radius, me.high - me.radius)};
    if (!reaches(eye, direction(s.facing), s.reach, s.half_angle, low, high, me.radius)) return d;
    d.from = From::Dash;
    d.parryable = s.attack.parryable;
    d.earliest = trigger;
    d.latest = trigger + std::max(0.f, c.delay_max);
    return d;
}

Danger assess(const M::Punch& p, const Track& target, const Body& me) {
    Danger d;
    float from = 0, until = 0;
    if (!p.attack_window(from, until) || target.n < 1) return d;
    const float in = std::max(0.f, from - p.now), out = std::max(in, until - p.now);
    // Where we'll be when it lands: inside its cylinder.
    const V3 feet = target.at(in);
    if (p.radius <= 0 || horizontal(feet, p.at) > p.radius + me.radius) return d;
    if (p.half_height > 0 && (feet.z + me.high < p.at.z - p.half_height || feet.z + me.low > p.at.z + p.half_height))
        return d;
    d.from = From::Punch;
    d.attacker = p.pawn;
    d.parryable = true;   // not proven from the code: the setting that acts on it says so
    d.earliest = in;
    d.latest = out;
    return d;
}

int scan(const game::World& w, Danger* out, int max, int* seen) {
    if (seen) *seen = 0;
    if (!w.in_match || !w.local.valid || !out || max <= 0) return 0;
    const game::LocalPlayer& lp = w.local;
    const Body me = body_of(lp);
    // Our path: as we move now, on the ground.
    Track mine;
    mine.n = std::min(Track::kMax, (int)(kAhead / mine.dt) + 1);
    for (int i = 0; i < mine.n; ++i) {
        const float t = i * mine.dt;
        mine.p[i] = lp.origin + V3{lp.velocity.x * t, lp.velocity.y * t, 0};
    }
    const game::motion::Rules rules = live_rules();
    const float delay_max = game::convars::get_or("citadel_melee_hit_delay_max_time", .16f);
    int n = 0;
    for (int i = 0; i < w.heroes; ++i) {
        const game::Hero& h = w.hero[i];
        if (!h.enemy || !h.alive || h.dormant || distance(h.origin, lp.origin) > kScanRange) continue;
        const uintptr_t pawn = game::ents::from_handle(h.handle);
        if (!pawn) continue;
        Swing c;
        if (M::swing(pawn, c.swing)) {
            if (seen) ++*seen;
            // Idle, charging or attacking: only its queued hits count, and
            // those need no path. A dash needs the attacker's.
            if (c.swing.phase == M::Phase::Dashing) forecast(h, h.origin, kAhead, rules, c.attacker);
            c.target = mine;
            c.eye = h.has_head ? std::max(32.f, h.head.z - h.origin.z) : h.maxs.z * .9f;
            c.delay_max = delay_max;
            if (!h.ground && h.has_floor)
                for (int k = 0; k < c.attacker.n; ++k)
                    if (c.attacker.p[k].z <= h.floor + 1) { c.land_in = k * c.attacker.dt; break; }
            const Danger d = assess(c, me);
            if (d.coming() && n < max) out[n++] = d;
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
