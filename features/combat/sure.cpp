#include "features/combat/sure.h"
#include "core/clock.h"
#include "game/entities.h"
#include "game/properties.h"
#include "game/stats.h"
#include <algorithm>
#include <cmath>

namespace gk::combat {
namespace {

namespace motion = game::motion;

bool finite(V3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
float flat_len(V3 v) { return std::hypot(v.x, v.y); }

// The farthest point a walk can reach in a direction lies within this
// fraction of its distance from a sampled direction (1 - cos 11.25 deg).
constexpr float kBetween = .02f;
constexpr int kDirections = 16;
// The longest look ahead, cast delay included.
constexpr double kMaxSpan = 3.0;

// The 16 directions, from straight away from you counter-clockwise (to your
// left first): what each miss is called.
constexpr const char* kRun[kDirections] = {
    "if they run straight away",   "if they run away, a little left", "if they run away and left",
    "if they run left, a little away", "if they run left",          "if they run left, a little toward you",
    "if they run toward you and left", "if they run at you, a little left", "if they run straight at you",
    "if they run at you, a little right", "if they run toward you and right", "if they run right, a little toward you",
    "if they run right",           "if they run right, a little away", "if they run away and right",
    "if they run away, a little right",
};

struct Way {
    const char* name;
    V3 wish{};          // zero: no input
    float speed = 0;    // what it runs at along `wish`
    bool jump = false;
    bool sampled = false;   // one of the 16: keeps kBetween of its distance as margin
};

// The pawn's path, one position a tick from now.
struct Path {
    static constexpr int kMax = 200;
    V3 p[kMax];
    int n = 0;
    float dt = 0;
    V3 at(double t) const {
        if (n <= 0) return {};
        const double k = t / dt;
        const int i = (int)std::floor(k);
        if (i < 0) return p[0];
        if (i >= n - 1) return p[n - 1];
        return p[i] + (p[i + 1] - p[i]) * (float)(k - i);
    }
};

void step_path(const game::Hero& h, const Way& w, const Escape& e, const motion::Rules& r, double span, Path& out) {
    motion::Pawn p;
    p.pos = h.origin;
    p.vel = h.velocity;
    p.ground = h.ground;
    p.gravity_scale = h.gravity_scale;
    p.accel = e.accel;
    p.floor = h.has_floor ? h.floor : (h.ground ? h.origin.z : -1e9f);
    p.wish = w.wish;
    p.max_speed = w.speed;
    if (w.jump) {
        // Off the ground (or a jump in the air) at the jump's vertical speed;
        // it lands back on the floor it left.
        if (p.ground) p.floor = h.origin.z;
        p.ground = false;
        p.vel.z = std::max(p.vel.z, e.jump);
    }
    out.dt = r.tick;
    out.n = std::clamp((int)std::ceil(span / r.tick) + 2, 2, Path::kMax);
    out.p[0] = p.pos;
    for (int i = 1; i < out.n; ++i) {
        motion::step(p, r);
        out.p[i] = p.pos;
    }
}

} // namespace

Core core_of(const game::Hero& h) {
    Core c;
    const float height = h.maxs.z - h.mins.z;
    const float half = std::min(h.maxs.x - h.mins.x, h.maxs.y - h.mins.y) * .5f;
    if (!(height > 8) || !(half > 2)) return c;   // no box: radius 0, nothing is ever touched
    c.bottom = h.mins.z + .15f * height;
    c.top = h.maxs.z - .15f * height;
    c.radius = .6f * half;
    return c;
}

bool sure_hit(const game::Hero& h, const Core& core, V3 from, V3 dir, const game::ballistics::Flight& f,
              double delay, const Escape& e, const motion::Rules& r, Sure& out) {
    out = {};
    if (!f.valid() || !e.valid() || !(core.radius > 0) || !(delay >= 0) || !(r.tick > 0)) return false;
    if (!finite(h.origin) || !finite(h.velocity) || !finite(from) || !finite(dir)) return false;
    const float dl = length(dir);
    if (!(dl > .5f)) return false;
    dir = dir * (1 / dl);

    // The line of fire on the floor, and your left of it.
    V3 fwd = h.origin - from;
    fwd.z = 0;
    float fl = flat_len(fwd);
    if (fl < 1) {
        fwd = {dir.x, dir.y, 0};
        fl = flat_len(fwd);
    }
    if (fl < 1e-3f) return false;
    fwd = fwd * (1 / fl);
    const V3 left{-fwd.y, fwd.x, 0};

    // Long enough for the projectile to pass them.
    const double reach = distance(from, h.origin) + 400;
    double flight = reach / f.speed;
    if (f.lifetime > 0) flight = std::min(flight, (double)f.lifetime);
    if (f.range > 0) flight = std::min(flight, (double)f.range / f.speed);
    const double span = std::min(kMaxSpan, delay + flight);
    if (span > (Path::kMax - 2) * (double)r.tick) return false;

    // The inputs.
    Way ways[2 + kDirections + 4];
    int n = 0;
    const float flat = flat_len(h.velocity);
    const V3 moving = flat > 1 ? V3{h.velocity.x / flat, h.velocity.y / flat, 0} : V3{};
    ways[n++] = {"as they move", moving, flat};
    ways[n++] = {"if they stop", {}, 0};
    for (int i = 0; i < kDirections; ++i) {
        const float a = i * (6.2831853f / kDirections);
        ways[n++] = {kRun[i], fwd * std::cos(a) + left * std::sin(a), e.speed, false, true};
    }
    if (e.jump > 0) {
        ways[n++] = {"if they jump", {}, 0, true};
        ways[n++] = {"if they jump as they move", moving, flat, true};
        ways[n++] = {"if they jump left", left, e.speed, true};
        ways[n++] = {"if they jump right", left * -1.f, e.speed, true};
    }

    // Each sample at most 2 u of the projectile's flight apart.
    const double ds = std::min((double)r.tick, 2.0 / f.speed);
    const float touch = core.radius + f.radius;
    out.ran = true;
    out.ways = n;
    out.clearance = 1e9f;
    static thread_local Path path;
    for (int k = 0; k < n; ++k) {
        const Way& w = ways[k];
        step_path(h, w, e, r, span, path);
        float best = -1e9f;
        for (double t = delay; t <= span + 1e-9; t += ds) {
            const double age = t - delay;
            if (!game::ballistics::alive(f, age)) break;
            const V3 p = game::ballistics::at(f, from, dir, age);
            const V3 feet = path.at(t);
            const float lo = feet.z + core.bottom, hi = feet.z + core.top;
            const float ez = std::max({0.f, lo - p.z, p.z - hi});
            const float d = std::hypot(flat_len(p - feet), ez);
            float m = touch - d;
            if (w.sampled) m -= kBetween * flat_len(feet - h.origin);
            best = std::max(best, m);
            // Well past them along the line of fire: it can't come back.
            if (dot(p - feet, fwd) > touch + 64 && dot(p - from, fwd) > 0) break;
        }
        if (best >= 0) ++out.hits;
        else if (!*out.miss) out.miss = w.name;
        out.clearance = std::min(out.clearance, best);
    }
    return true;
}

bool escape_of(const game::Hero& h, Escape& out, const char** why) {
    namespace pr = game::properties;
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return false;
    };
    out = {};
    const uintptr_t pawn = game::ents::from_handle(h.handle);
    if (!pawn) return fail("they aren't in the entity list");
    if (!pr::stat_ready()) return fail("the game's stat calculator wasn't found");
    float run = 0, sprint = 0, accel = 0;
    if (!pr::stat(pawn, game::stats::max_move_speed, run) || !pr::stat(pawn, game::stats::sprint_speed, sprint) ||
        !pr::stat(pawn, game::stats::move_acceleration, accel))
        return fail("their movement stats can't be read");
    if (!(run > 0) || !(accel > 0) || sprint < 0) return fail("their movement stats aren't a speed");
    // The jump: the same for every hero, re-read now and then.
    static float jump = -1;
    static double read_at = -100;
    const double t = now();
    if (t > read_at + 5) {
        read_at = t;
        float v = 0;
        jump = pr::base_by_id(pr::ability_id("citadel_ability_jump"), "VerticalSpeed", v) && v > 0 ? v : -1;
    }
    if (jump <= 0) return fail("the jump's speed can't be read");
    // The calculator gives both in units a second (game/properties, stat).
    out.speed = std::max(run + sprint, flat_len(h.velocity));
    out.accel = accel;
    out.jump = jump;
    if (why) *why = "";
    return true;
}

} // namespace gk::combat
