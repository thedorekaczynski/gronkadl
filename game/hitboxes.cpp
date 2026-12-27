#include "game/hitboxes.h"
#include "game/enums.h"
#include "game/hitboxes.generated.h"
#include <cctype>
#include <cmath>

namespace gk::game::hitboxes {
namespace {
// tools/hitboxes.py picks the head by these numbers; gk_tests checks them
// against the installed client.
inline enums::Value g_head{"HITGROUP_", "HEAD", 1};
inline enums::Value g_head_no_resist{"HITGROUP_", "HEAD_NO_RESIST", 19};

// Model paths compare without case and with either slash.
bool same_path(const char* a, const char* b) {
    for (;; ++a, ++b) {
        const char x = *a == '\\' ? '/' : (char)tolower((unsigned char)*a);
        const char y = *b == '\\' ? '/' : (char)tolower((unsigned char)*b);
        if (x != y) return false;
        if (!x) return true;
    }
}

bool finite(V3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
} // namespace

const Head* head_of(const char* model_path) {
    if (!model_path || !model_path[0]) return nullptr;
    for (const Head& h : data::kHeads)
        if (same_path(h.model, model_path)) return &h;
    return nullptr;
}

bool head_group(int group) {
    return (g_head.usable() && group == g_head.get()) || (g_head_no_resist.usable() && group == g_head_no_resist.get());
}

V3 centre(const Head& h) { return h.shape == Shape::Sphere ? h.a : (h.a + h.b) * .5f; }

V3 rotate(const float q[4], V3 v) {
    const V3 u{q[0], q[1], q[2]};
    const V3 t = cross(u, v) * 2.f;
    return v + t * q[3] + cross(u, t);
}

bool place(const Bone& bone, const Head& h, V3& out) {
    if (!finite(bone.position) || !std::isfinite(bone.scale) || !(bone.scale > .01f && bone.scale < 100.f)) return false;
    float n = 0;
    for (float c : bone.q) {
        if (!std::isfinite(c)) return false;
        n += c * c;
    }
    if (!(n > .9f && n < 1.1f)) return false;   // a rig's rotations are unit; garbage rarely is
    const V3 c = bone.position + rotate(bone.q, centre(h)) * bone.scale;
    if (!finite(c)) return false;
    out = c;
    return true;
}

const Head* table(size_t* count) {
    if (count) *count = sizeof data::kHeads / sizeof data::kHeads[0];
    return data::kHeads;
}

} // namespace gk::game::hitboxes
