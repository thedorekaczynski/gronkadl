#include "features/combat/intercept.h"
#include <algorithm>
#include <cmath>

namespace gk::combat {
namespace {

struct D3 { double x = 0, y = 0, z = 0; };
D3 d3(V3 v) { return {v.x, v.y, v.z}; }
D3 operator-(D3 a, D3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
double dotd(D3 a, D3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// The longest piece: where the drop is a curve (continuous gravity), a
// straight line over 1/256 s is off by g*h^2/8, under a hundredth of a unit.
constexpr double kPiece = 1.0 / 256;

// The smallest u in [0, h] with a*u^2 + b*u + c = 0, or -1.
double first_root(double a, double b, double c, double h) {
    constexpr double eps = 1e-12;
    double best = -1;
    auto take = [&](double u) {
        if (u >= -1e-9 && u <= h + 1e-9 && (best < 0 || u < best)) best = std::clamp(u, 0.0, h);
    };
    if (std::fabs(a) < eps * std::max(1.0, std::fabs(b))) {
        if (std::fabs(b) > eps) take(-c / b);
        return best;
    }
    const double disc = b * b - 4 * a * c;
    if (disc < 0) return -1;
    const double r = std::sqrt(disc);
    // The stable pair: no cancellation when b and r are close.
    const double q = -.5 * (b + (b >= 0 ? r : -r));
    take(q / a);
    if (std::fabs(q) > eps) take(c / q);
    return best;
}

} // namespace

V3 Track::at(double t) const {
    if (n <= 0 || n > kMax || !std::isfinite(t)) return {};
    if (n == 1 || t <= 0) return p[0];
    if (!(dt > 0) || !std::isfinite(dt)) return {};
    if (t >= span()) return p[n - 1];
    const double k = t / dt;
    const int i = (int)std::floor(k);
    if (i >= n - 1) return p[n - 1];
    const float f = (float)(k - i);
    return p[i] + (p[i + 1] - p[i]) * f;
}

bool intercept(V3 from, const game::ballistics::Flight& f, const Track& target, Shot& out) {
    out = {};
    if (!f.valid() || target.n < 2 || target.n > Track::kMax ||
        !(target.dt > 0) || !std::isfinite(target.dt)) return false;
    double horizon = target.span();
    if (f.lifetime > 0) horizon = std::min(horizon, (double)f.lifetime);
    if (f.range > 0) horizon = std::min(horizon, (double)f.range / f.speed);
    if (!(horizon > 0)) return false;

    const double s2 = (double)f.speed * f.speed;
    const D3 o = d3(from);
    // R(t): from the muzzle to where the aim must point for the shot to be at
    // the target at t, which is the target raised by the drop.
    auto R = [&](double t) {
        D3 r = d3(target.at(t)) - o;
        r.z += game::ballistics::drop(f, t);
        return r;
    };
    // Piece edges: the track's samples, the projectile's ticks, and kPiece.
    double a = 0;
    D3 ra = R(0);
    // Already inside where it starts: no direction would reach it.
    if (dotd(ra, ra) <= (double)f.ahead * f.ahead + 1e-6) return false;
    while (a < horizon) {
        double b = std::min(horizon, a + kPiece);
        const double next_sample = (std::floor(a / target.dt + 1e-9) + 1) * target.dt;
        b = std::min(b, next_sample);
        if (f.tick > 0 && f.gravity > 0) b = std::min(b, (std::floor(a / f.tick + 1e-9) + 1) * f.tick);
        if (b <= a + 1e-12) b = std::min(horizon, a + 1e-6);
        const double h = b - a;
        const D3 rb = R(b);
        const D3 q{(rb.x - ra.x) / h, (rb.y - ra.y) / h, (rb.z - ra.z) / h};
        // |ra + q*u| = ahead + speed * (a + u)
        const double at_a = f.ahead + (double)f.speed * a;
        const double qa = dotd(q, q) - s2;
        const double qb = 2 * (dotd(ra, q) - f.speed * at_a);
        const double qc = dotd(ra, ra) - at_a * at_a;
        const double u = first_root(qa, qb, qc, h);
        if (u >= 0) {
            const double t = a + u;
            if (t <= 1e-6) return false;
            const D3 r{ra.x + q.x * u, ra.y + q.y * u, ra.z + q.z * u};
            out.time = t;
            out.aim = {(float)(o.x + r.x), (float)(o.y + r.y), (float)(o.z + r.z)};
            out.meet = target.at(t);
            return game::ballistics::alive(f, t);
        }
        a = b;
        ra = rb;
    }
    return false;
}

} // namespace gk::combat
