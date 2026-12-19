#include "features/combat/forecast.h"
#include "game/convars.h"
#include <algorithm>
#include <cmath>

namespace gk::combat {
namespace {

bool finite(V3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

int samples_for(double seconds, float tick) {
    if (!(seconds > 0 && tick > 0) || !std::isfinite(seconds) || !std::isfinite(tick)) return 0;
    return int(std::clamp(std::ceil(seconds / tick), 1., double(Track::kMax - 1))) + 1;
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
    const int n = samples_for(seconds, r.tick);
    if (!n || !finite(h.origin) || !finite(h.velocity) || !finite(point) ||
        (h.has_floor && !std::isfinite(h.floor)) || !std::isfinite(h.gravity_scale)) return false;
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
    out.p[0] = point;
    for (int i = 1; i < n; ++i) {
        game::motion::step(p, r);
        out.p[i] = p.pos + lift;
        if (!finite(out.p[i])) { out = {}; return false; }
    }
    out.n = n;
    return true;
}

bool forecast(const game::World& w, const Target& t, double seconds, const game::motion::Rules& r, Track& out) {
    out = {};
    if (t.kind == Kind::Hero) {
        if (t.index < 0 || t.index >= w.heroes || t.index >= game::kMaxHeroes) return false;
        return forecast(w.hero[t.index], t.point, seconds, r, out);
    }
    if (t.index < 0 || t.index >= w.units || t.index >= game::kMaxUnits) return false;
    const int n = samples_for(seconds, r.tick);
    const V3 v = t.kind == Kind::Trooper ? w.unit[t.index].velocity : V3{};
    if (!n || !finite(t.point) || !finite(v)) return false;
    out.dt = r.tick;
    for (int i = 0; i < n; ++i) {
        out.p[i] = t.point + v * (r.tick * i);
        if (!finite(out.p[i])) { out = {}; return false; }
    }
    out.n = n;
    return true;
}

} // namespace gk::combat
