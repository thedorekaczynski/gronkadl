// game/skeleton.h - bones of a live model: the per-model rig (from the
// game's CModel metadata, chosen by game/rig.h) and the current pose.
//
//   scene node (a CSkeletonInstance)
//     m_modelState.m_hModel -> ResourceBinding_t -> CModel
//         bone names + int16 parents, both with counts that must agree
//     m_modelState + 0x80 -> bones, stride 0x20: position, scale, rotation
//                            (game/hitboxes.h has what shows the layout)
//
// Worker thread: the rig cache is not shared.
#pragma once
#include "core/base.h"
#include "game/hitboxes.h"
#include "game/rig.h"
#include <cstdint>

namespace gk::game::skeleton {

struct Rig {
    uintptr_t model = 0;
    int bones = 0;                 // in the model
    int kept = 0;                  // the body's bones (rig::select)
    char hero[24]{};               // the body's namespace, "" for most
    rig::Drawing draw;             // its lines, over the bones they use
    // The model's head hitbox (game/hitboxes.h) and its bone's index; null
    // and -1 for a model the table doesn't have or whose bone isn't there.
    const hitboxes::Head* head_box = nullptr;
    int head_bone = -1;
    mutable bool told_set = false; // the log said once that another set is in use
};

// The rig of the model on this scene node, or null when its metadata doesn't
// check out (no skeleton is better than a wrong one). Cached per model.
const Rig* rig_of(uintptr_t scene_node);

// Current bottle bone inside the hyperline carrier's damage capsule, when readable.
bool carrier_bottle(uintptr_t scene_node, V3 origin, V3& out);

// The current position of the rig's bones: out[s] for slot s of
// rig.draw.bone (rig::Drawing::kMaxBones at most). Only those bones are read,
// in runs. `ok[s]` says which are finite and near `origin`. False when the
// pose array is unreadable.
bool pose(uintptr_t scene_node, const Rig& rig, V3 origin, V3* out, bool* ok);

// The current transform of the rig's head hitbox bone. False when the rig has
// no head hitbox, the node's hitbox set (m_nHitboxSet) isn't the one the
// table read it from or can't be read, or the bone's position isn't finite
// and near `origin`.
bool head_bone(uintptr_t scene_node, const Rig& rig, V3 origin, hitboxes::Bone& out);

// The model's path ("models/heroes/atlas/atlas.vmdl") into `out`.
bool model_path(uintptr_t scene_node, char* out, size_t n);

// Forget every cached rig (a new world: models are reloaded).
void forget();
int cached();

} // namespace gk::game::skeleton
