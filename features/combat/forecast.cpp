#include "features/combat/forecast.h"
#include "game/convars.h"
#include <algorithm>
#include <cmath>

namespace gk::combat {
namespace {

bool finite(V3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

int samples_for(double seconds, float tick) {
    const int n = (int)std::ceil(seconds / tick) + 1;
    return std::clamp(n, 2, Track::kMax);
}

// A straight line at constant velocity.
void straight(V3 p, V3 v, double seconds, float tick, Track& out) {
    out.dt = tick;
    out.n = samples_for(seconds, tick);
    for (int i = 0; i < out.n; ++i) out.p[i] = p + v * (tick * i);
}

} // namespace

game::motion::Rules live_rules() {
    namespace cv = game::convars;
    game::motion::Rules r;
    r.gravity = cv::get_or("sv_gravity", r.gravity);
    r.friction = cv::get_or("sv_friction", r.friction);
    r.stop_speed = cv::get_or("sv_stopspeed", r.stop_speed);
    r.air_accelerate = cv::get_or("sv_airaccelerate", r.air_accelerate);
    return r;
}

bool forecast(const game::Hero& h, V3 point, double seconds, const game::motion::Rules& r, Track& out) {
    out = {};
    if (!finite(h.velocity) || !finite(point) || !(seconds > 0)) return false;
    game::motion::Pawn p;
    p.pos = h.origin;
    p.vel = h.velocity;
    p.ground = h.ground;
    p.gravity_scale = h.gravity_scale;
    if (h.has_floor) p.floor = h.floor;
    // What it's doing now, kept: along its flat velocity at that speed.
    const float flat = std::hypot(p.vel.x, p.vel.y);
    if (flat > 1) {
        p.wish = {p.vel.x / flat, p.vel.y / flat, 0};
        p.max_speed = flat;
    }
    const V3 lift = point - h.origin;
    out.dt = r.tick;
    out.n = samples_for(seconds, r.tick);
    out.p[0] = point;
    for (int i = 1; i < out.n; ++i) {
        game::motion::step(p, r);
        out.p[i] = p.pos + lift;
    }
    return true;
}

bool forecast(const game::World& w, const Target& t, double seconds, const game::motion::Rules& r, Track& out) {
    out = {};
    if (t.kind == Kind::Hero) {
        if (t.index < 0 || t.index >= w.heroes) return false;
        return forecast(w.hero[t.index], t.point, seconds, r, out);
    }
    if (t.index < 0 || t.index >= w.units) return false;
    const V3 v = t.kind == Kind::Trooper ? w.unit[t.index].velocity : V3{};
    if (!finite(v)) return false;
    straight(t.point, v, seconds, r.tick, out);
    return true;
}

} // namespace gk::combat
