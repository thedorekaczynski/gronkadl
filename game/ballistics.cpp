#include "game/ballistics.h"
#include <cmath>

namespace gk::game::ballistics {

bool Flight::valid() const {
    return std::isfinite(speed) && speed > 1 && std::isfinite(spread) && spread >= 0 && spread < speed &&
           std::isfinite(gravity) && gravity >= 0 && std::isfinite(tick) && tick >= 0 && tick < .5f &&
           std::isfinite(radius) && radius >= 0 && std::isfinite(range) && range >= 0 &&
           std::isfinite(lifetime) && lifetime >= 0 && std::isfinite(ahead) &&
           ahead >= 0;
}

double drop(const Flight& f, double t) {
    if (t <= 0 || f.gravity <= 0) return 0;
    if (f.tick <= 0) return .5 * f.gravity * t * t;
    // During tick n+1 it falls at g*tick*(n+1): the gravity of every step so far.
    const double s = f.tick, n = std::floor(t / s);
    return f.gravity * s * ((n + 1) * t - .5 * n * (n + 1) * s);
}

V3 at(const Flight& f, V3 from, V3 dir, double t) {
    const float along = (float)(f.ahead + f.speed * t);
    V3 p = from + dir * along;
    p.z -= (float)drop(f, t);
    return p;
}

bool alive(const Flight& f, double t) {
    if (t < 0 || !std::isfinite(t)) return false;
    if (f.lifetime > 0 && t > f.lifetime) return false;
    if (f.range > 0 && f.speed * t > f.range) return false;
    return true;
}

} // namespace gk::game::ballistics
