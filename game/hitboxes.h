// game/hitboxes.h - where a hero's head hitbox is: its shape from the hero's
// model (tools/hitboxes.py writes the table), placed by its bone's current
// transform. Pure: gk_tests covers it.
//
// The head bone's joint sits at the bottom of the skull, where the neck
// starts; the head hitbox's centre is the point with the most room around it
// that still counts as a head hit.
//
// A bone as CModelState keeps it (the array game/skeleton.cpp reads), 0x20
// bytes: position, a uniform scale, then the rotation as a quaternion x y z w.
// What shows it in the game's own code:
//   - client.dll's CSkeletonInstance::GetTransformsForHitboxList copies each
//     hitbox's bone, all 0x20 bytes, from that array into the transforms the
//     hitbox trace uses; a hitbox with no bone gets the scene node's
//     m_nodeToWorld, and a translation-only one the node's rotation in the
//     second half;
//   - vphysics2.dll places a hitbox sphere with that transform as
//     position + scale * rotate(q, centre), radius * scale, where
//     rotate(q, v) = v + w t + q.xyz x t, t = 2 q.xyz x v (q.xyz from +0x10,
//     w at +0x1C, the scale at +0x0C).
#pragma once
#include "core/base.h"
#include <cstddef>
#include <cstdint>

namespace gk::game::hitboxes {

enum class Shape : uint8_t { Box = 0, Sphere = 1, Capsule = 2 };   // CHitBox::m_nShapeType

// One hero model's head hitbox, in its bone's space.
struct Head {
    const char* model;   // "models/heroes_wip/abrams/abrams.vmdl", as CModelState::m_ModelName reads
    const char* bone;    // CHitBox::m_sBoneName
    uint8_t set;         // its set's index; CSkeletonInstance::m_nHitboxSet picks the set in use
    Shape shape;
    int8_t group;        // its hit group (Hitgroup_t)
    V3 a, b;             // a box's min and max, a capsule's ends, a sphere's centre (a)
    float radius;        // a sphere's or capsule's; 0 for a box
};

// A bone in the model state's array.
struct Bone {
    V3 position;
    float scale = 1;
    float q[4]{0, 0, 0, 1};   // x y z w
};
static_assert(sizeof(Bone) == 0x20, "the model state's bone stride");

// The head hitbox of the model at `model_path`; null for a model the table
// doesn't have (a skin, a form, an unreleased hero).
const Head* head_of(const char* model_path);

// Whether `group` is a head hit group, by the client's own numbers
// (HITGROUP_HEAD, HITGROUP_HEAD_NO_RESIST, resolved by name).
bool head_group(int group);

// The centre of the shape, in its bone's space.
V3 centre(const Head& h);

// `v` turned by `q` (x y z w) the way the game turns a hitbox: no
// normalising, so an unnormalised quaternion turns and scales as it does there.
V3 rotate(const float q[4], V3 v);

// The head hitbox's centre in the world: bone.position + scale * rotate(q,
// centre). False, and `out` untouched, when the bone doesn't read as a
// transform: anything not finite, a quaternion far from unit length, a scale
// outside 0.01..100.
bool place(const Bone& bone, const Head& h, V3& out);

// The table, for tests and the Developer page.
const Head* table(size_t* count);

} // namespace gk::game::hitboxes
