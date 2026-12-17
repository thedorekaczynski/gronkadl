// game/angles: the game's angle convention, how far a point is off the
// crosshair, and the crosshair's ray against a box.
#include "game/angles.h"
#include "game/projection.h"
#include "tools/tests/test.h"
#include <cmath>

using namespace gk;
using namespace gk::game;
using namespace gk::test;

GK_TEST(57, "angles: the game's convention, both ways") {
    const V3 eye{0, 0, 100};
    Angles a;
    check(angles_to(eye, {100, 0, 100}, a) && std::fabs(a.pitch) < 1e-4f && std::fabs(a.yaw) < 1e-4f,
          "straight ahead along +x is 0 / 0");
    check(angles_to(eye, {0, 100, 100}, a) && std::fabs(a.yaw - 90) < 1e-3f, "+y is yaw 90");
    const bool below = angles_to(eye, {100, 0, 0}, a);   // before the check, which prints a.pitch
    check(below && std::fabs(a.pitch - 45) < 1e-3f, "below is positive pitch", "%.2f", a.pitch);
    check(!angles_to(eye, eye, a), "a point on the eye has no angles");

    // angles_to and forward invert each other.
    float worst = 0;
    for (float p = -80; p <= 80; p += 20)
        for (float y = -170; y <= 180; y += 35) {
            Angles back;
            angles_to(eye, eye + forward({p, y}) * 500, back);
            const Angles d = delta({p, y}, back);
            worst = std::fmax(worst, std::fmax(std::fabs(d.pitch), std::fabs(d.yaw)));
        }
    check(worst < 1e-2f, "angles_to(forward(a)) gives a back", "worst %.4f degrees", worst);

    // And they agree with the projection: a point straight down the view
    // lands in the middle of the screen.
    const Screen s{1920, 1080};
    const Angles view{12, -140};
    const Matrix m = look(eye, view.pitch, view.yaw, 90, s);
    Point p;
    check(project(m, eye + forward(view) * 800, s, p) && std::fabs(p.x - 960) < .5f && std::fabs(p.y - 540) < .5f,
          "forward() is where game::look's crosshair is", "%.2f, %.2f", p.x, p.y);
}

GK_TEST(57, "angles: wrapping and distance off the crosshair") {
    check(wrap180(190) == -170 && wrap180(-190) == 170 && wrap180(180) == 180 && wrap180(-180) == 180,
          "wrap180 lands in (-180, 180]");
    const Angles d = delta({0, 170}, {0, -170});
    check(std::fabs(d.yaw - 20) < 1e-4f, "the short way round: 170 to -170 is +20", "%.2f", d.yaw);

    const V3 eye{0, 0, 0};
    check(std::fabs(off_axis(eye, {0, 0}, {100, 0, 0})) < 1e-3f, "on the crosshair is 0");
    check(std::fabs(off_axis(eye, {0, 0}, {100, 100, 0}) - 45) < 1e-3f, "45 degrees to the side is 45");
    check(std::fabs(off_axis(eye, {0, 0}, {-100, 0, 0}) - 180) < 1e-3f, "behind is 180");
    check(std::fabs(off_axis(eye, {0, 350}, {100, -17.63f, 0}) - 0) < .01f, "yaw in [0, 360) works the same");
    check(std::isnan(off_axis(eye, {0, 0}, eye)), "the eye itself has no angle");
}

GK_TEST(57, "angles: the crosshair's ray against a box") {
    const V3 lo{90, -10, 0}, hi{110, 10, 72};
    float t = 0;
    const bool hit = ray_box({0, 0, 36}, forward({0, 0}), lo, hi, &t);   // before the check, which prints t
    check(hit && std::fabs(t - 90) < 1e-3f, "a hit, at the near face", "%.2f", t);
    check(!ray_box({0, 0, 36}, forward({0, 20}), lo, hi), "20 degrees off misses a 20-unit box at 100");
    check(!ray_box({0, 0, 36}, forward({0, 180}), lo, hi), "a box behind is not hit");
    check(!ray_box({0, 0, 100}, forward({0, 0}), lo, hi), "nor one below a level ray");
    check(ray_box({0, 0, 100}, forward({20, 0}), lo, hi), "looking down onto it is");
    check(ray_box({100, 0, 36}, forward({0, 90}), lo, hi, &t) && t == 0, "from inside, at 0");
}
