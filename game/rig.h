// game/rig.h - which bones of a model make its stick figure, and how they
// connect. Pure: names and parent indices in, a selection out. gk_tests runs
// it on every installed hero model (tools/rig_fixture.py); game/skeleton.cpp
// feeds it from the game's CModel.
//
// Not every hero is a human. The rules were read off all 234 installed hero
// and form models, and they hold for these body plans:
//   - creature anatomy: Vyper's, Ivy's, Rat King's and the werewolf's tails,
//     Ivy's wings, digitigrade legs (pastern), the hex forms (rabbit, pigeon);
//   - bodies that aren't a spine: Dynamo's arms and head hang off a sphere
//     (main_sphere -> collar -> neck), so links skip the bones between;
//   - riders and pets that are complete skeletons inside the hero's model:
//     Rat King's rats (minion0_pelvis on his spine), Grey Talon's owl,
//     Calico's cat, Pocket's frog, Baba's pigeon. They are other namespaces
//     (below) and are not drawn as the hero.
//
// And there is no fallback rig: a skeleton guessed from bone positions can't
// be told from a wrong one, so a model whose metadata doesn't check out gets
// no skeleton at all.
#pragma once
#include <cstddef>
#include <cstdint>

namespace gk::game::rig {

constexpr int kMaxBones = 1024;     // installed hero and variant models reach 704

// A bone name that is anatomy worth drawing, human or creature (pelvis,
// spine, arm, tail, wing, ...). Rig plumbing (root_motion, *_IKTARGET,
// helpers), held and worn things (handles, cloaks, coat tails, ponytails),
// effects and the face and fingers are not.
bool is_body(const char* bone_name);

// The creature a bone belongs to: its first word, unless that word is
// anatomy or a side. owl_spine_3 -> "owl", minion0_pelvis -> "minion0",
// R_LegAnkle -> "", spine_0 -> "". Lowercase; empty for the unprefixed body.
void namespace_of(const char* bone_name, char* out, size_t n);

// Source 2 lists bones parents first, so parent[i] < i. Entries that break
// that are detached (set to -1) rather than rejecting the tree beside them.
// True when what is left could be a real skeleton: deep, forking, and no
// single bone owning most of it (a zeroed table reads [-1, 0, 0, 0, ...]).
// select() then has to find a named body in it, which garbage never has.
bool check_parents(int* parent, int n);

// For each kept bone, the nearest kept ancestor (-1 for none): a line from a
// hand to its forearm skips the twist and helper bones between them.
void links(const int* parent, const bool* keep, int n, int* link);

struct Selection {
    int kept = 0;        // bones drawn
    int root = -1;       // the body's top bone (its pelvis, usually)
    int head = -1;       // the head bone, or where the eyes are; -1 for none
    int chest = -1;      // aim's chest point: see body_of
    int pelvis = -1;     // aim's pelvis point: see body_of
    char hero[24]{};     // the hero's namespace ("" for most)
};

// The bones to draw for a model, from its names and checked parents:
//  1. body names (is_body), in the hero's namespace or none. The hero's
//     namespace is the first body bone's; per-model plans (rig_plans.h) can
//     add one more;
//  2. of those, only the largest tree under nearest-kept-ancestor links.
// keep[] and link[] (n each) are filled. `model` is the model path, for the
// plans; null is fine.
Selection select(const char* model, const char* const* names, const int* parent, int n, bool* keep, int* link);

// The head among the kept bones: one named "head" (after its namespace and
// side), else the first "head*" that isn't an end bone, else the kept bone
// the eyes hang from (the pigeon form has eyes and a beak on its last torso
// bone and no head bone). -1 when there is none.
int head_of(const char* const* names, const int* parent, const bool* keep, int n);

// Aim's body points among the kept bones, for any body plan:
//   pelvis: a bone named pelvis, else the body's top bone (`root`);
//   chest:  walking up from the head, the first spine, chest or torso bone
//           (on a human the top of the spine); with
//           none (Dynamo's arms and head hang off a sphere), the bone halfway
//           up the head's chain.
// Either is -1 when there is no head or no chain to walk.
void body_of(const char* const* names, const int* parent, const bool* keep, int n, int root, int head, int& chest,
             int& pelvis);

// A selection as lines over the bones they use, so the pose is read for
// those bones only. They sit anywhere in the model: Lady Geist's head_end is
// bone 522 of 704, Baba's hand_L 264; 18 of the 66 installed hero models keep
// bones past 256, so a pose read can't stop there.
struct Drawing {
    static constexpr int kMaxLines = 128;              // Baba and her bench: 86
    static constexpr int kMaxBones = kMaxLines + 2;
    int bones = 0;
    int16_t bone[kMaxBones]{};     // the bones read, ascending
    int lines = 0;
    uint8_t from[kMaxLines]{}, to[kMaxLines]{};   // slots in bone[]
    int head = -1;                 // slot of the head, -1 for none
    int chest = -1, pelvis = -1;   // slots of aim's body points, -1 for none
    bool clipped = false;          // more lines than fit (none installed)
};
Drawing draw(const bool* keep, const int* link, int head, int n);
// The same, reading the selection's chest and pelvis too.
Drawing draw(const bool* keep, const int* link, const Selection& s, int n);

} // namespace gk::game::rig
