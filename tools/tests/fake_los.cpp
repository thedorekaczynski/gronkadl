#include "tools/tests/fake_los.h"
#include <cmath>
#include <utility>

namespace gk::test::fake {

World world;

namespace {
// Where the segment a->b enters the box, as a fraction, or -1.
float enter(V3 a, V3 b, V3 lo, V3 hi) {
    float t0 = 0, t1 = 1;
    const float o[3] = {a.x, a.y, a.z}, d[3] = {b.x - a.x, b.y - a.y, b.z - a.z};
    const float l[3] = {lo.x, lo.y, lo.z}, h[3] = {hi.x, hi.y, hi.z};
    for (int i = 0; i < 3; ++i) {
        if (std::fabs(d[i]) < 1e-6f) {
            if (o[i] < l[i] || o[i] > h[i]) return -1;
            continue;
        }
        float u = (l[i] - o[i]) / d[i], v = (h[i] - o[i]) / d[i];
        if (u > v) std::swap(u, v);
        t0 = std::fmax(t0, u);
        t1 = std::fmin(t1, v);
        if (t0 > t1) return -1;
    }
    return t0;
}
} // namespace

uintptr_t entity(uint32_t handle) { return handle ? 0x10000 + handle : 0; }

game::trace::Hit trace(V3 a, V3 b, uintptr_t skip, bool world_only) {
    ++world.calls;
    game::trace::Hit h;
    if (world.fault) { h.faulted = true; return h; }
    h.ran = true;
    if (world.nonsense) { h.fraction = 7; return h; }
    float best = 1;
    uintptr_t ent = 0;
    if (a.z > 0 && b.z < 0) { best = a.z / (a.z - b.z); ent = kWorld; }   // the floor
    if (world.ceiling > 0 && a.z < world.ceiling && b.z > world.ceiling) {
        const float t = (world.ceiling - a.z) / (b.z - a.z);
        if (t < best) { best = t; ent = kWorld; }
    }
    for (const Box& x : world.boxes) {
        if (x.entity == skip || (world_only && x.entity != kWorld)) continue;
        const float t = enter(a, b, x.lo, x.hi);
        if (t >= 0 && t < best) { best = t; ent = x.entity; }
    }
    h.fraction = best;
    h.entity = best < 1 ? ent : 0;
    return h;
}

void reset() {
    world = {};
    wall({500, -2000, 0}, {520, 0, 400});
}
void wall(V3 lo, V3 hi) { world.boxes.push_back({kWorld, lo, hi}); }
void target(uint32_t handle, V3 feet) { world.boxes.push_back({entity(handle), feet - V3{16, 16, 0}, feet + V3{16, 16, 80}}); }

void attach_ready(V3 eye) {
    game::los::attach(&trace, &entity, "fake");
    game::los::begin(eye, 1, 1.0);   // the self-test: up is open, the floor is below
}

} // namespace gk::test::fake
