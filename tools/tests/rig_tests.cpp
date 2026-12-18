// game/rig: which bones make a stick figure, and whether a parent table is a
// real skeleton.
#include "game/rig.h"
#include "game/states.h"
#include "game/world.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstring>

using namespace gk::game;
using namespace gk::test;

namespace {
// A small humanoid in Source 2's order (parents first), with the plumbing a
// real hero rig carries.
struct Bone { const char* name; int parent; };
const Bone kHumanoid[] = {
    {"root_motion", -1}, {"pelvis", 0}, {"spine_0", 1}, {"spine_1", 2}, {"spine_2", 3}, {"neck_0", 4}, {"head", 5},
    {"clavicle_L", 4}, {"arm_upper_L", 7}, {"arm_lower_L", 8}, {"hand_L", 9},
    {"clavicle_R", 4}, {"arm_upper_R", 11}, {"arm_lower_R", 12}, {"hand_R", 13},
    {"leg_upper_L", 1}, {"leg_lower_L", 15}, {"ankle_L", 16}, {"ball_L", 17},
    {"leg_upper_R", 1}, {"leg_lower_R", 19}, {"ankle_R", 20}, {"ball_R", 21},
    {"finger_index_0_L", 10}, {"forearm_twist_R", 13}, {"hand_L_IKTARGET", 0}, {"weapon_hand_R", 14},
};
constexpr int kN = sizeof kHumanoid / sizeof kHumanoid[0];

int index_of(const char* name) {
    for (int i = 0; i < kN; ++i) if (!strcmp(kHumanoid[i].name, name)) return i;
    return -1;
}
} // namespace

GK_TEST(70, "rig: which bones are body") {
    const char* body[] = {"pelvis", "spine_1", "Head", "clavicle_L", "arm_upper_L", "forearm_L", "hand_R", "ball_L",
                          "leg_lower_R", "rabbit_arm_L", "pigeon_torso", "tail_3", "wing_1_L", "pastern_R"};
    const char* junk[] = {"root_motion", "hand_L_IKTARGET", "forearm_twist_R", "weapon_hand_R", "finger_index_0_L",
                          "eye_L", "jaw", "cape_0", "coattail_0_L", "cloak_tail_0", "ponytail_0", "crank_handle_0",
                          "balloon_a_0", "necklace_0", "wing_hlp_c_0_L", "cuff_upper_detail_R", "", nullptr};
    bool all = true;
    for (const char* b : body) if (!rig::is_body(b)) { check(false, "body bone rejected", "%s", b); all = false; }
    check(all, "anatomy is kept: spine, limbs, head, feet, the hex forms', tails, wings, pasterns");
    all = true;
    for (const char* j : junk) if (rig::is_body(j)) { check(false, "junk bone kept", "%s", j ? j : "(null)"); all = false; }
    check(all, "plumbing, props, worn things (coat tails, cloaks, ponytails), face and fingers are not");
}

GK_TEST(70, "rig: namespaces tell a rider from the hero") {
    struct { const char* bone; const char* ns; } cases[] = {
        {"spine_0", ""}, {"R_LegAnkle", ""}, {"toeD_0_L", ""}, {"Spine_2", ""}, {"wing_0_L", ""}, {"L_ear_1", ""},
        {"owl_spine_3", "owl"}, {"minion0_pelvis", "minion0"}, {"pidgeWing_0_L", "pidgewing"},
        {"pigeon_torso_0", "pigeon"}, {"baba_head", "baba"}, {"frog_hand_L", "frog"}, {"", ""},
    };
    bool all = true;
    for (const auto& c : cases) {
        char ns[24];
        rig::namespace_of(c.bone, ns, sizeof ns);
        if (strcmp(ns, c.ns)) { check(false, "namespace", "%s -> \"%s\", want \"%s\"", c.bone, ns, c.ns); all = false; }
    }
    check(all, "the first word is a namespace unless it is anatomy or a side");
}

GK_TEST(71, "rig: real skeletons and fake ones") {
    int pa[rig::kMaxBones];
    for (int i = 0; i < kN; ++i) pa[i] = kHumanoid[i].parent;
    check(rig::check_parents(pa, kN), "a humanoid passes");

    for (int i = 0; i < kN; ++i) pa[i] = kHumanoid[i].parent;
    pa[5] = 20;   // a forward reference: memory that isn't a parent table
    pa[9] = -7;
    const bool ok = rig::check_parents(pa, kN);
    check(pa[5] == -1 && pa[9] == -1, "entries pointing forward or below -1 are detached");
    check(ok, "and the tree beside them still passes");

    for (int i = 0; i < 40; ++i) pa[i] = i ? 0 : -1;
    check(!rig::check_parents(pa, 40), "a zeroed table (every bone on the root) fails");
    for (int i = 0; i < 40; ++i) pa[i] = -1;
    check(!rig::check_parents(pa, 40), "all roots fails");
    for (int i = 0; i < 40; ++i) pa[i] = i - 1;
    check(!rig::check_parents(pa, 40), "one long chain (no branching) fails");

    int hyper[3] = {-1, 0, 1}, hyper_bad[3] = {-1, 0, 0};
    check(rig::check_parents(hyper, 3) && !rig::check_parents(hyper_bad, 3), "Hyperline's three-bone carrier is exact");
    check(!rig::check_parents(pa, 0) && !rig::check_parents(pa, rig::kMaxBones + 1), "no bones, or too many, fails");
}

GK_TEST(72, "rig: links skip what isn't drawn") {
    int pa[kN], link[kN];
    bool keep[kN];
    for (int i = 0; i < kN; ++i) { pa[i] = kHumanoid[i].parent; keep[i] = rig::is_body(kHumanoid[i].name); }
    rig::links(pa, keep, kN, link);
    check(link[index_of("hand_L")] == index_of("arm_lower_L"), "a hand links to its forearm");
    check(link[index_of("head")] == index_of("neck_0"), "the head to the neck");
    check(link[index_of("pelvis")] == -1, "the pelvis to nothing: root_motion isn't drawn");
    check(link[index_of("finger_index_0_L")] == -1 && link[index_of("root_motion")] == -1, "dropped bones link nowhere");

    // With the forearm dropped, the hand reaches past it to the upper arm.
    keep[index_of("arm_lower_L")] = false;
    rig::links(pa, keep, kN, link);
    check(link[index_of("hand_L")] == index_of("arm_upper_L"), "a dropped bone in between is skipped");
}

GK_TEST(72, "rig: aim's body points") {
    int pa[kN], link[kN];
    bool keep[kN];
    const char* names[kN];
    for (int i = 0; i < kN; ++i) { pa[i] = kHumanoid[i].parent; names[i] = kHumanoid[i].name; }
    const rig::Selection s = rig::select(nullptr, names, pa, kN, keep, link);
    check(s.pelvis == index_of("pelvis"), "the pelvis is the bone named so");
    check(s.chest == index_of("spine_2"), "the chest is the top of the spine, the first spine under the head",
          "%s", s.chest >= 0 ? names[s.chest] : "(none)");
    const rig::Drawing d = rig::draw(keep, link, s, kN);
    check(d.chest >= 0 && d.pelvis >= 0 && d.bone[d.chest] == s.chest && d.bone[d.pelvis] == s.pelvis,
          "and the drawing reads both");

    // No spine (Dynamo's head hangs off a sphere): halfway up the head's chain.
    const char* sphere[] = {"root_motion", "main_sphere", "collar", "neck_0", "neck_1", "head"};
    int sp[] = {-1, 0, 1, 2, 3, 4};
    bool sk[6] = {false, true, true, true, true, true};
    int chest = -1, pelvis = -1;
    rig::body_of(sphere, sp, sk, 6, 1, 5, chest, pelvis);
    check(pelvis == 1 && chest == 3, "with no spine, the root and the middle of the chain", "%s / %s",
          chest >= 0 ? sphere[chest] : "(none)", pelvis >= 0 ? sphere[pelvis] : "(none)");
    rig::body_of(sphere, sp, sk, 6, 1, -1, chest, pelvis);
    check(chest < 0 && pelvis < 0, "and nothing without a head");
}

GK_TEST(40, "rig: a shrunk hero's standing bones are pressed into its hull") {
    using namespace gk::game;
    Hero h;
    h.origin = {100, 200, 384};
    h.mins = {-16, -16, 0};
    h.maxs = {16, 16, 40};
    h.segments = 1;
    h.segment[0] = {{100, 200, 384 + 3}, {100, 200, 384 + 83}};
    h.head = {100, 200, 384 + 79};
    h.has_head = true;
    h.chest = {100, 200, 384 + 75};
    h.pelvis = {100, 200, 384 + 48};
    h.has_body = true;
    Hero standing = h;
    fit_to_hull(standing);
    check(standing.head.z == 384 + 79, "states unknown: left alone");
    const int bit = states::shrunk.get();
    h.states.words = 16;
    h.states.bits[bit >> 5] |= 1u << (bit & 31);
    fit_to_hull(h);
    const float top = std::fmax(h.segment[0].a.z, h.segment[0].b.z) - 384;
    check(std::fabs(top - 40) < .01f, "the pose's top is the hull's top", "%.2f", top);
    check(h.head.z - 384 < 40 && h.head.z - 384 > 35 && h.pelvis.z - 384 > 20 && h.pelvis.z - 384 < 25,
          "head and pelvis keep their share of the height", "head %+.1f pelvis %+.1f", h.head.z - 384, h.pelvis.z - 384);
    check(h.head.x == 100 && h.head.y == 200, "only the height changes");
    Hero inside = h;
    fit_to_hull(inside);
    check(inside.head.z == h.head.z, "bones already inside stay put");
    // The burrowed pose: under the ground.
    Hero under = h;
    under.segment[0] = {{100, 200, 384 - 157}, {100, 200, 384 + 5}};
    under.head = {100, 200, 384 - 105};
    under.chest = {100, 200, 384 - 83};
    under.pelvis = {100, 200, 384 - 56};
    fit_to_hull(under);
    check(std::fabs(under.segment[0].a.z - 384) < .01f && std::fabs(under.segment[0].b.z - 424) < .01f,
          "a pose under the ground is lifted into the hull", "%.1f to %.1f", under.segment[0].a.z - 384,
          under.segment[0].b.z - 384);
    check(under.head.z - 384 > 0 && under.head.z - 384 < 40, "the head lands inside", "%+.1f", under.head.z - 384);
}
