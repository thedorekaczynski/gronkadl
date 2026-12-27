// game/hitboxes: the head hitbox's centre placed by its bone's transform, the
// generated table, and the bone read from a model state laid out like the
// game's (game/skeleton).
#include "game/fields.h"
#include "game/hitboxes.h"
#include "game/layout.h"
#include "game/skeleton.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstring>
#include <set>
#include <string>

using namespace gk;
using namespace gk::game;
using namespace gk::test;

namespace {
bool near(V3 a, V3 b, float tol = 1e-3f) { return distance(a, b) < tol; }

hitboxes::Head capsule(V3 a, V3 b, float r) { return {"models/test.vmdl", "head", 0, hitboxes::Shape::Capsule, 1, a, b, r}; }

hitboxes::Bone bone(V3 p, float s, float x, float y, float z, float w) {
    hitboxes::Bone b;
    b.position = p;
    b.scale = s;
    b.q[0] = x, b.q[1] = y, b.q[2] = z, b.q[3] = w;
    return b;
}
} // namespace

GK_TEST(60, "hitboxes: each shape's centre, turned the game's way") {
    const hitboxes::Head cap = capsule({1, 0, 0}, {5, 2, 0}, 7);
    check(near(hitboxes::centre(cap), {3, 1, 0}), "a capsule's centre is the middle of its ends");
    hitboxes::Head box = cap;
    box.shape = hitboxes::Shape::Box;
    box.a = {-2, -4, 0};
    box.b = {6, 4, 10};
    check(near(hitboxes::centre(box), {2, 0, 5}), "a box's is the middle of its min and max");
    hitboxes::Head ball = cap;
    ball.shape = hitboxes::Shape::Sphere;
    ball.a = {3.5f, -0.7f, 0};
    ball.b = {9, 9, 9};   // unused by a sphere
    check(near(hitboxes::centre(ball), {3.5f, -0.7f, 0}), "a sphere's is its centre, the min bounds");

    const float s = std::sqrt(.5f);
    V3 out;
    check(hitboxes::place(bone({10, 20, 30}, 1, 0, 0, 0, 1), cap, out) && near(out, {13, 21, 30}),
          "no rotation: the bone's position plus the centre");
    bool placed = hitboxes::place(bone({10, 20, 30}, 1, 0, 0, s, s), cap, out);
    check(placed && near(out, {9, 23, 30}), "a quarter turn about z (x y z w) takes x to y and y to -x",
          "(%.3f %.3f %.3f)", out.x, out.y, out.z);
    check(hitboxes::place(bone({0, 0, 0}, 1, 1, 0, 0, 0), cap, out) && near(out, {3, -1, 0}),
          "a half turn about x flips y and z");
    check(hitboxes::place(bone({10, 20, 30}, 2, 0, 0, s, s), cap, out) && near(out, {8, 26, 30}),
          "the bone's scale scales the offset");
    const float q[4] = {0, 0, s, s};
    const V3 r = hitboxes::rotate(q, {0, 0, 4});
    check(near(r, {0, 0, 4}), "the turn's own axis stays put");

    // Lash's head bone in the bind pose (VRF's glTF export, metres back to
    // units) and the point the export's own matrix gives for the capsule's
    // centre: the game's formula with the quaternion as x y z w lands on it.
    const hitboxes::Head lash = capsule({2.752899f, 3.62952f, 0.000008f}, {7.885933f, 0, 0.000008f}, 6.701079f);
    placed = hitboxes::place(bone({0, 92.1749f, -0.2689f}, 1, 0.57015f, 0.418244f, 0.57015f, 0.418245f), lash, out);
    check(placed && near(out, {0, 96.7038f, 3.0595f}, .01f), "a real bind pose agrees with its matrix",
          "(%.4f %.4f %.4f)", out.x, out.y, out.z);
}

GK_TEST(60, "hitboxes: a bone that isn't a transform is refused") {
    const hitboxes::Head cap = capsule({1, 0, 0}, {5, 2, 0}, 7);
    V3 out{7, 7, 7};
    const float nan = std::nanf("");
    const struct { hitboxes::Bone b; const char* what; } bad[] = {
        {bone({0, 0, 0}, 1, 0, 0, 0, 0), "a zero quaternion"},
        {bone({0, 0, 0}, 1, 2, 0, 0, 0), "a quaternion twice unit length"},
        {bone({nan, 0, 0}, 1, 0, 0, 0, 1), "a position that isn't finite"},
        {bone({0, 0, 0}, 1, 0, nan, 0, 1), "a quaternion that isn't finite"},
        {bone({0, 0, 0}, 0, 0, 0, 0, 1), "a zero scale"},
        {bone({0, 0, 0}, 500, 0, 0, 0, 1), "a scale of 500"},
        {bone({0, 0, 0}, nan, 0, 0, 0, 1), "a scale that isn't finite"},
    };
    for (const auto& c : bad) check(!hitboxes::place(c.b, cap, out) && out.x == 7, c.what);
}

GK_TEST(61, "hitboxes: the generated table") {
    size_t n = 0;
    const hitboxes::Head* t = hitboxes::table(&n);
    std::set<std::string> models;
    int bad = 0, found = 0;
    for (size_t i = 0; i < n; ++i) {
        const hitboxes::Head& h = t[i];
        const size_t len = strlen(h.model);
        const bool round = h.shape == hitboxes::Shape::Sphere || h.shape == hitboxes::Shape::Capsule;
        const bool ok = !strncmp(h.model, "models/", 7) && len > 5 && !strcmp(h.model + len - 5, ".vmdl") && h.bone[0] &&
                        hitboxes::head_group(h.group) && (round ? h.radius > 0 : h.radius == 0) &&
                        std::isfinite(h.a.x + h.a.y + h.a.z + h.b.x + h.b.y + h.b.z) &&
                        length(hitboxes::centre(h)) < 40;
        if (!ok) {
            ++bad;
            printf("        %s: %s\n", h.model, h.bone);
        }
        models.insert(h.model);
        found += hitboxes::head_of(h.model) == &h;
    }
    check(n >= 40, "the table has the roster", "%zu models", n);
    check(bad == 0, "every entry is a model path, a bone, a head group and a shape near its bone", "%d off", bad);
    check(models.size() == n && found == (int)n, "one entry per model, each found by its path");

    const hitboxes::Head* abrams = hitboxes::head_of("models/heroes_wip/abrams/abrams.vmdl");
    check(abrams && hitboxes::head_of("MODELS\\heroes_wip\\Abrams\\abrams.vmdl") == abrams,
          "a path matches without case and with either slash");
    check(!hitboxes::head_of("models/heroes_wip/abrams/abrams_skin.vmdl") && !hitboxes::head_of("") &&
              !hitboxes::head_of(nullptr),
          "a model it doesn't have, or none, has no head hitbox");
    check(hitboxes::head_group(1) && hitboxes::head_group(19) && !hitboxes::head_group(0) && !hitboxes::head_group(2),
          "the head groups are HITGROUP_HEAD and HITGROUP_HEAD_NO_RESIST");
}

// A hero model laid out the way game/skeleton reads one: the bone names and
// parents through m_hModel, the path in m_ModelName, the bones at
// m_modelState + 0x80, the set in m_nHitboxSet.
GK_TEST(62, "hitboxes: the head bone read from a model state") {
    namespace L = game::layout;
    namespace N = game::fields::node;
    struct Named { const char* name; int16_t parent; };
    const Named rig[] = {
        {"root_motion", -1}, {"pelvis", 0}, {"spine_0", 1}, {"spine_1", 2}, {"spine_2", 3}, {"neck_0", 4}, {"head", 5},
        {"clavicle_L", 4}, {"arm_upper_L", 7}, {"arm_lower_L", 8}, {"hand_L", 9},
        {"clavicle_R", 4}, {"arm_upper_R", 11}, {"arm_lower_R", 12}, {"hand_R", 13},
        {"leg_upper_L", 1}, {"leg_lower_L", 15}, {"ankle_L", 16}, {"ball_L", 17},
        {"leg_upper_R", 1}, {"leg_lower_R", 19}, {"ankle_R", 20}, {"ball_R", 21},
    };
    constexpr int kN = sizeof rig / sizeof rig[0];
    static char text[kN][64];
    static const char* names[kN];
    static int16_t parents[kN];
    for (int i = 0; i < kN; ++i) {
        snprintf(text[i], sizeof text[i], "%s", rig[i].name);
        names[i] = text[i];
        parents[i] = rig[i].parent;
    }
    static uint8_t node[0x500], model[0x200], pose[kN * L::kBoneStride];
    static char path[96] = "models/heroes_wip/abrams/abrams.vmdl";
    memset(node, 0, sizeof node);
    memset(model, 0, sizeof model);
    auto put = [](uint8_t* to, auto value) { memcpy(to, &value, sizeof value); };
    uint8_t* binding = model;
    const char* path_ptr = path;
    put(node + N::model_state + N::model, &binding);
    put(node + N::model_state + N::model_name, path_ptr);
    put(node + N::model_state + L::kBoneArrayInModelState, pose);
    put(model + L::kModelBoneNameCount, kN);
    put(model + L::kModelBoneParentCount, kN);
    put(model + L::kModelBoneNames, names);
    put(model + L::kModelBoneParents, parents);
    const V3 origin{100, 200, 0};
    for (int i = 0; i < kN; ++i) put(pose + i * L::kBoneStride, hitboxes::Bone{origin + V3{0, 0, 10.f + i * 3}});
    const float s = std::sqrt(.5f);
    put(pose + 6 * L::kBoneStride, bone(origin + V3{0, 0, 64}, 1, 0, -s, 0, s));   // the head bone's +x turned up

    skeleton::forget();
    const skeleton::Rig* r = skeleton::rig_of((uintptr_t)node);
    const hitboxes::Head* want = hitboxes::head_of(path);
    check(r && want && r->head_box == want && r->head_bone == 6, "the rig finds the table's head hitbox and its bone",
          "%s, bone %d", r && r->head_box ? r->head_box->bone : "none", r ? r->head_bone : -1);
    if (!r || !r->head_box) return;
    hitboxes::Bone b;
    V3 c;
    const V3 local = hitboxes::centre(*want);
    const V3 up{-local.z, local.y, local.x};   // a quarter turn about y: x goes to z
    const bool read = skeleton::head_bone((uintptr_t)node, *r, origin, b) && hitboxes::place(b, *want, c);
    check(read && near(c, origin + V3{0, 0, 64} + up), "the centre is placed by the bone read whole",
          "(%.2f %.2f %.2f)", read ? c.x : 0.f, read ? c.y : 0.f, read ? c.z : 0.f);

    node[N::hitbox_set] = 1;
    check(!skeleton::head_bone((uintptr_t)node, *r, origin, b), "another hitbox set in use: no head hitbox");
    node[N::hitbox_set] = 0;
    check(!skeleton::head_bone((uintptr_t)node, *r, origin + V3{1000, 0, 0}, b), "a bone far from the hero is refused");

    skeleton::forget();
    snprintf(path, sizeof path, "%s", "models/heroes_wip/abrams/abrams_skin.vmdl");
    r = skeleton::rig_of((uintptr_t)node);
    check(r && !r->head_box && !skeleton::head_bone((uintptr_t)node, *r, origin, b),
          "a model the table doesn't have keeps its skeleton and has no head hitbox");
    skeleton::forget();
    snprintf(path, sizeof path, "%s", "models/heroes_wip/abrams/abrams.vmdl");
    snprintf(text[6], sizeof text[6], "%s", "head_0");
    r = skeleton::rig_of((uintptr_t)node);
    check(r && !r->head_box, "a model without the hitbox's bone has no head hitbox");
    skeleton::forget();
}
