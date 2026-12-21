#include "game/motion.h"
#include <algorithm>
#include <cmath>

namespace gk::game::motion {
namespace {

float flat_speed(V3 v) { return std::hypot(v.x, v.y); }

// Friction on the ground: the planar speed loses max(stop, speed) * f * dt.
void friction(Pawn& p, const Rules& r) {
    const float speed = flat_speed(p.vel);
    if (speed < .1f) { p.vel.x = p.vel.y = 0; return; }
    const float drop = std::max(r.stop_speed, speed) * r.friction * r.tick;
    const float k = std::max(speed - drop, 0.f) / speed;
    p.vel.x *= k;
    p.vel.y *= k;
}

// Toward the input on the ground: the shortfall along it, at most
// max(min_accel_speed, wish) * accel * dt a tick.
void accelerate(Pawn& p, const Rules& r) {
    if (dot(p.wish, p.wish) < .5f || p.max_speed <= 0) return;
    const float add = p.max_speed - dot(p.vel, p.wish);
    if (add <= 0) return;
    const float most = std::max(r.min_accel_speed, p.max_speed) * p.accel * r.tick;
    p.vel = p.vel + p.wish * std::min(add, most);
}

// Drag in the air: the planar speed loses max(stop, speed) * drag * dt.
void air_drag(Pawn& p, const Rules& r) {
    const float speed = flat_speed(p.vel);
    if (speed < .1f) { p.vel.x = p.vel.y = 0; return; }
    const float drop = std::max(r.stop_speed, speed) * r.air_drag * r.tick;
    const float k = std::max(speed - drop, 0.f) / speed;
    p.vel.x *= k;
    p.vel.y *= k;
}

// Air control: the speed along the input can be raised to a cap of 80 u/s
// (50 above 800 u/s planar), at air_accelerate * cap * dt a tick.
void air_accelerate(Pawn& p, const Rules& r) {
    if (dot(p.wish, p.wish) < .5f) return;
    const float frac = std::clamp((flat_speed(p.vel) - 600) / 200, 0.f, 1.f);
    const float cap = r.air_control_slow + frac * (r.air_control_fast - r.air_control_slow);
    const float add = cap - dot(p.vel, p.wish);
    if (add <= 0) return;
    p.vel = p.vel + p.wish * std::min(add, r.air_accelerate * cap * r.tick);
}

} // namespace

void step(Pawn& p, const Rules& r) {
    if (p.ground) {
        friction(p, r);
        accelerate(p, r);
        p.vel.z = 0;
    } else {
        air_drag(p, r);
        air_accelerate(p, r);
        p.vel.z -= r.gravity * p.gravity_scale * r.tick;
    }
    const float was = p.pos.z;
    p.pos = p.pos + p.vel * r.tick;
    // It lands on the floor coming down onto it. One already below it (off a
    // ledge, down stairs) has another floor under it, not known here.
    if (!p.ground && was >= p.floor && p.pos.z <= p.floor && p.vel.z <= 0) {
        p.pos.z = p.floor;
        p.vel.z = 0;
        p.ground = true;
    }
}

float max_turn(const Pawn& p, const Rules& r) {
    if (!p.ground) {
        // Air control only: at most its cap, at air_accelerate * cap a second.
        return std::min(r.air_control_slow, r.air_accelerate * r.air_control_slow * r.tick);
    }
    const float speed = std::max(flat_speed(p.vel), p.max_speed);
    const float stop = std::max(r.stop_speed, speed) * r.friction * r.tick;
    const float go = std::max(r.min_accel_speed, p.max_speed) * p.accel * r.tick;
    return stop + go;
}

} // namespace gk::game::motion
