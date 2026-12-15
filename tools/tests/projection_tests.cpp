// game/projection: world to screen through a view-projection matrix built
// the way the engine's is (Source axes: x forward, y left, z up; positive
// pitch looks down).
#include "game/projection.h"
#include "tools/tests/test.h"
#include <cmath>
#include <limits>

using namespace gk;
using namespace gk::game;
using namespace gk::test;

namespace {
constexpr float kRad = 3.14159265f / 180.f;

V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 unit(V3 v) { return v * (1.f / length(v)); }

// A camera at `eye` looking along pitch/yaw, `fov` degrees across.
Matrix camera(V3 eye, float pitch, float yaw, float fov, Screen s) {
    const V3 f{std::cos(pitch * kRad) * std::cos(yaw * kRad), std::cos(pitch * kRad) * std::sin(yaw * kRad),
               -std::sin(pitch * kRad)};
    const V3 r = unit(cross(f, {0, 0, 1}));
    const V3 u = cross(r, f);
    const float fx = 1.f / std::tan(fov * .5f * kRad), fy = fx * s.w / s.h;
    Matrix m;
    const V3 rows[3] = {{r.x * fx, r.y * fx, r.z * fx}, {u.x * fy, u.y * fy, u.z * fy}, f};
    const int at[3] = {0, 4, 12};
    for (int i = 0; i < 3; ++i) {
        m.m[at[i]] = rows[i].x; m.m[at[i] + 1] = rows[i].y; m.m[at[i] + 2] = rows[i].z;
        m.m[at[i] + 3] = -dot(rows[i], eye);
    }
    m.m[8] = f.x; m.m[9] = f.y; m.m[10] = f.z; m.m[11] = -dot(f, eye) - 4;   // depth: unused by projection
    return m;
}

bool near(float a, float b, float tol) { return std::fabs(a - b) <= tol; }
} // namespace

GK_TEST(53, "projection: look() builds the same camera as the reference") {
    const Screen s{2560, 1440};
    float worst = 0;
    for (float pitch : {-80.f, -30.f, 0.f, 12.f, 60.f})
        for (float yaw : {-170.f, -90.f, 0.f, 45.f, 135.f, 180.f}) {
            const Matrix a = look({300, -1200, 90}, pitch, yaw, 100, s), b = camera({300, -1200, 90}, pitch, yaw, 100, s);
            for (int i = 0; i < 16; ++i) worst = std::fmax(worst, std::fabs(a.m[i] - b.m[i]));
        }
    check(worst < 1e-3f, "for 30 pitch/yaw pairs, every element", "largest difference %.2e", worst);
    check(plausible(look({}, 5, 5, 90, s), s), "and it is plausible for its screen");
}

GK_TEST(53, "projection: a cone around the crosshair, from the matrix alone") {
    const Screen s{2560, 1440};
    // 90 degrees across a 2560-wide screen: the focal length is 1280 px.
    const Matrix m = camera({0, 0, 0}, 0, 0, 90, s);
    check(near(focal_px(m, s), 1280, .5f), "focal length", "%.2f", focal_px(m, s));
    check(near(cone_radius(m, s, 45), 1280, .5f), "a 45 degree cone reaches the screen's edge", "%.2f",
          cone_radius(m, s, 45));
    // Any camera, anywhere: a point `half` degrees off the axis, far away,
    // lands exactly on the circle. This is what broke when the circle came
    // from the pawn's eye: a camera elsewhere, turned another way.
    float worst = 0;
    for (float pitch : {-60.f, 0.f, 35.f})
        for (float yaw : {-120.f, 0.f, 75.f, 180.f})
            for (float half : {2.f, 10.f, 30.f}) {
                const V3 eye{-150, 40, 120};   // a camera behind and beside a shoulder
                const Matrix c = camera(eye, pitch, yaw, 100, s);
                const V3 f{std::cos(pitch * kRad) * std::cos(yaw * kRad), std::cos(pitch * kRad) * std::sin(yaw * kRad),
                           -std::sin(pitch * kRad)};
                const V3 r = unit(cross(f, {0, 0, 1}));
                const V3 d = f * std::cos(half * kRad) + r * std::sin(half * kRad);
                Point p;
                if (!project(c, eye + d * 50000, s, p)) { worst = 1e9f; continue; }
                const float got = std::hypot(p.x - s.w * .5f, p.y - s.h * .5f);
                worst = std::fmax(worst, std::fabs(got - cone_radius(c, s, half)));
            }
    check(worst < .5f, "a point on the cone's edge lands on the circle, from any camera", "worst %.3f px", worst);
    check(cone_radius(m, s, 0) < 0 && cone_radius(m, s, 90) < 0, "no cone at 0 or 90 degrees");
    check(focal_px(Matrix{}, s) < 0, "an empty matrix can't say");
}

GK_TEST(50, "projection: points") {
    const Screen s{1920, 1080};
    const Matrix m = camera({100, 200, 64}, 0, 0, 90, s);
    // Each result is taken before it is reported: arguments are evaluated in
    // no particular order, so p in the detail could predate the call.
    Point p;
    bool ok = project(m, {600, 200, 64}, s, p);
    check(ok && near(p.x, 960, .01f) && near(p.y, 540, .01f), "straight ahead is the screen centre", "%.2f, %.2f", p.x, p.y);
    ok = project(m, {600, 300, 64}, s, p);
    check(ok && p.x < 960, "+y (the engine's left) is left of centre", "x %.1f", p.x);
    ok = project(m, {600, 200, 164}, s, p);
    check(ok && p.y < 540, "+z is above centre", "y %.1f", p.y);
    ok = project(m, {200, 300, 64}, s, p);
    check(ok && near(p.x, 0, .05f), "the edge of a 90\xC2\xB0 view is the screen's edge", "x %.3f", p.x);
    check(!project(m, {0, 200, 64}, s, p), "behind the camera does not project");
    check(!project(m, {100.5f, 200, 64}, s, p), "closer than the near distance does not project");
    check(!project(m, {101.1f, 1000, 64}, s, p), "absurdly far off screen does not project");

    const Matrix down = camera({0, 0, 0}, 89, 0, 90, s);
    ok = project(down, {.1f, 0, -100}, s, p);
    check(ok && near(p.x, 960, .5f), "looking straight down still projects", "x %.2f", p.x);
}

GK_TEST(51, "projection: boxes") {
    const Screen s{1920, 1080};
    const Matrix m = camera({0, 0, 64}, 0, 0, 90, s);
    Rect r;
    const V3 lo{400, -16, 0}, hi{432, 16, 72};
    bool ok = project_box(m, lo, hi, s, r);
    check(ok && r.w > 0 && r.h > 0, "a hero-sized box in front has a rectangle", "%.0f,%.0f %.0fx%.0f", r.x, r.y, r.w, r.h);
    Point c;
    bool inside = true;
    for (int i = 0; i < 8; ++i) {
        const V3 v{i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z};
        if (project(m, v, s, c) && !(c.x >= r.x - .01f && c.x <= r.r() + .01f && c.y >= r.y - .01f && c.y <= r.b() + .01f))
            inside = false;
    }
    check(inside, "every corner lies inside it");
    ok = project_box(m, {-50, -16, 0}, {50, 16, 72}, s, r);
    check(ok && std::isfinite(r.w) && r.w > 0, "a box half behind the camera still has a finite rectangle", "%.0f wide", r.w);
    check(!project_box(m, {-200, -16, 0}, {-100, 16, 72}, s, r), "a box wholly behind has none");
    check(!project_box(m, hi, lo, s, r), "an inside-out box has none");
}

GK_TEST(52, "projection: telling the view matrix from other memory") {
    const Screen s{1920, 1080};
    const Matrix m = camera({1000, -3000, 200}, 12, 135, 90, s);
    check(plausible(m, s), "a real view-projection matrix is plausible");
    check(plausible(m, {}), "and with the screen not known yet");
    check(!plausible(m, {1080, 1920}), "the wrong aspect is not");
    check(!plausible(Matrix{}, s), "zeroes are not");
    Matrix nan = m;
    nan.m[5] = std::numeric_limits<float>::quiet_NaN();
    check(!plausible(nan, s), "a NaN is not");
    Matrix stretched = m;
    for (int i = 12; i < 15; ++i) stretched.m[i] *= 2;
    check(!plausible(stretched, s), "a forward row that isn't a unit vector is not");

    check(forward_error(m, 12, 135) < .01f, "its forward axis matches the eye angles", "%.4f\xC2\xB0", forward_error(m, 12, 135));
    check(near(forward_error(m, 12, 145), 10, .01f), "ten degrees of yaw reads as ten");
    const Matrix back = camera({}, 0, 179, 90, s);
    check(near(forward_error(back, 0, -179), 2, .01f), "yaw wraps at 180", "%.3f", forward_error(back, 0, -179));
}
