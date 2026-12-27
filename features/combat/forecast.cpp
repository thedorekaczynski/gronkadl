#include "features/combat/forecast.h"
#include "game/convars.h"
#include "game/los.h"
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

void stop_at_wall(Track& track, V3 dir, float stop) {
    if (track.n < 2 || !(stop >= 0) || !std::isfinite(stop)) return;
    const V3 start = track.p[0];
    for (int i = 1; i < track.n; ++i) {
        const V3 d = track.p[i] - start;
        const float along = d.x * dir.x + d.y * dir.y;
        if (along > stop) {
            track.p[i].x -= dir.x * (along - stop);
            track.p[i].y -= dir.y * (along - stop);
        }
    }
}

bool clip_to_walls(const game::Hero& h, Track& track) {
    if (track.n < 2) return false;
    const float flat = std::hypot(h.velocity.x, h.velocity.y);
    if (!(flat > 30)) return false;
    const V3 dir{h.velocity.x / flat, h.velocity.y / flat, 0};
    const V3 last = track.p[track.n - 1] - track.p[0];
    const float reach = last.x * dir.x + last.y * dir.y;
    if (!(reach > 4)) return false;
    // Out of its own box: half its widest side along the way it runs, and a
    // little; at a quarter of its height, above steps and below rails.
    const float half = std::fmax(std::fabs(dir.x) * (h.maxs.x - h.mins.x), std::fabs(dir.y) * (h.maxs.y - h.mins.y)) *
                           .5f + 4;
    const float knee = h.mins.z + (h.maxs.z - h.mins.z) * .25f;
    if (!(half > 4 && half < 200) || !std::isfinite(knee)) return false;
    const V3 from = h.origin + dir * half + V3{0, 0, knee};
    float f = -1;
    // Two traces left for the shot's own sight checks in this command.
    if (!game::los::fraction(from, from + dir * reach, f, 2) || !(f >= 0) || f >= 1) return false;
    // The trace starts 4 u out from the box's face: the face reaches the
    // wall when the hero has gone the traced part and those 4 u.
    stop_at_wall(track, dir, reach * f + 4);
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
    // Troopers and Ghouls walk; a Deadhead's is as the server sent it, else
    // its own move. Orbs are aimed where they are.
    const bool moves = t.kind == Kind::Trooper || t.kind == Kind::Ghoul || t.kind == Kind::Deadhead;
    const V3 v = moves ? w.unit[t.index].velocity : V3{};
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
