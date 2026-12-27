#include "game/skeleton.h"
#include "game/fields.h"
#include "game/layout.h"
#include "game/rig.h"
#include "core/log.h"
#include "core/mem.h"
#include "platform/probe.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace gk::game::skeleton {
namespace {
struct Entry { Rig rig; bool ok; };
constexpr int kCache = 96;
Entry g_cache[kCache];
int g_n = 0;
Probe p_rigs{"Game", "Rigs"};

uintptr_t model_of(uintptr_t node) {
    const uintptr_t binding = mem::rv<uintptr_t>(node + fields::node::model_state + fields::node::model);
    if (binding < 0x10000) return 0;
    const uintptr_t model = mem::rv<uintptr_t>(binding);
    return model > 0x10000 ? model : 0;
}

bool plausible_name(const char* s) {
    size_t k = 0;
    for (; s[k]; ++k) {
        const char c = s[k];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-'))
            return false;
    }
    return k >= 2 && k <= 40 && isalpha((unsigned char)s[0]);
}

// Reads and checks the model's metadata into `r`; rig::select decides what
// is the hero's body. False: no skeleton for it.
bool build(uintptr_t model, const char* path, Rig& r) {
    using namespace layout;
    const int names = mem::rv<int>(model + kModelBoneNameCount), parents = mem::rv<int>(model + kModelBoneParentCount);
    if (names != parents || names < 1 || names > rig::kMaxBones) return false;
    const uintptr_t name_arr = mem::rv<uintptr_t>(model + kModelBoneNames);
    const uintptr_t parent_arr = mem::rv<uintptr_t>(model + kModelBoneParents);
    if (name_arr < 0x10000 || parent_arr < 0x10000) return false;
    const int n = names;
    static int16_t raw[rig::kMaxBones];
    static int parent[rig::kMaxBones], link[rig::kMaxBones];
    static bool keep[rig::kMaxBones];
    static char text[rig::kMaxBones][64];
    static const char* name[rig::kMaxBones];
    if (!mem::read(parent_arr, raw, sizeof(int16_t) * n)) return false;
    for (int i = 0; i < n; ++i) parent[i] = raw[i];
    if (!rig::check_parents(parent, n)) return false;
    for (int i = 0; i < n; ++i) {
        name[i] = nullptr;
        char* nm = text[i];
        memset(nm, 0, 64);
        const uintptr_t s = mem::rv<uintptr_t>(name_arr + 8ull * i);
        if (s < 0x10000 || (!mem::read(s, nm, 64) && !mem::read(s, nm, 24))) continue;
        nm[63] = 0;
        if (plausible_name(nm)) name[i] = nm;
    }

    r = {};
    r.model = model;
    r.bones = n;
    // The hyperline carrier has one damage capsule on the hanging bottle.
    // Its three-bone chain has already passed check_parents.
    if (n == 3) {
        if (raw[0] != -1 || !name[0] || !name[1] || !name[2] || strcmp(name[0], "root_motion") ||
            strcmp(name[1], "zipline_drive") || strcmp(name[2], "bottle")) return false;
        r.draw.bones = 1;
        r.draw.bone[0] = 2;
        return true;
    }
    const rig::Selection sel = rig::select(path, name, parent, n, keep, link);
    r.kept = sel.kept;
    snprintf(r.hero, sizeof r.hero, "%s", sel.hero);
    r.draw = rig::draw(keep, link, sel, n);
    if (sel.kept < 6 || r.draw.lines < 4) return false;
    // The head hitbox's bone, by its name in this model.
    const hitboxes::Head* box = hitboxes::head_of(path);
    if (box && hitboxes::head_group(box->group))
        for (int i = 0; i < n; ++i)
            if (name[i] && !strcmp(name[i], box->bone)) {
                r.head_box = box;
                r.head_bone = i;
                break;
            }
    GK_INFO("[skeleton] %s: %d of %d bones, %d lines%s%s%s%s%s", path && path[0] ? path : "a model", sel.kept, n,
            r.draw.lines, sel.hero[0] ? ", namespace " : "", sel.hero, r.draw.clipped ? ", clipped" : "",
            r.head_box ? ", head hitbox on " : box ? ", its head hitbox's bone is missing" : "",
            r.head_box ? r.head_box->bone : "");
    return true;
}

const Rig* cached_rig(uintptr_t node, uintptr_t model) {
    if (!model) return nullptr;
    for (int i = 0; i < g_n; ++i)
        if (g_cache[i].rig.model == model) return g_cache[i].ok ? &g_cache[i].rig : nullptr;
    Entry& e = g_cache[g_n < kCache ? g_n++ : (int)(model % kCache)];   // full: evict one
    char path[260] = "";
    model_path(node, path, sizeof path);
    e.ok = build(model, path, e.rig);
    e.rig.model = model;
    if (!e.ok) GK_INFO("[skeleton] %s: its bone metadata doesn't check out; no skeleton for it", path[0] ? path : "a model");
    int boxes = 0;
    for (int i = 0; i < g_n; ++i) boxes += g_cache[i].ok && g_cache[i].rig.head_box;
    p_rigs.set("%d models cached, %d with a head hitbox", g_n, boxes);
    return e.ok ? &e.rig : nullptr;
}
} // namespace

const Rig* rig_of(uintptr_t node) { return cached_rig(node, model_of(node)); }

bool carrier_bottle(uintptr_t node, V3 origin, V3& out) {
    const uintptr_t model = model_of(node);
    // Leave ordinary troopers out of the rig cache.
    if (!model || mem::rv<int>(model + layout::kModelBoneNameCount) != 3) return false;
    const Rig* r = cached_rig(node, model);
    bool ok = false;
    return r && r->bones == 3 && r->draw.bones == 1 && pose(node, *r, origin, &out, &ok) && ok;
}

bool pose(uintptr_t node, const Rig& rig, V3 origin, V3* out, bool* ok) {
    const uintptr_t arr = mem::rv<uintptr_t>(node + fields::node::model_state + layout::kBoneArrayInModelState);
    const rig::Drawing& d = rig.draw;
    if (arr < 0x10000 || d.bones <= 0 || rig.bones <= 0) return false;
    // Runs of nearby bones are one read: a few unused bones in a gap cost
    // less than another guarded read.
    constexpr int kGap = 4, kRun = 64;
    alignas(16) static thread_local uint8_t buf[kRun * layout::kBoneStride];
    bool any = false;
    for (int s = 0; s < d.bones;) {
        const int first = d.bone[s];
        int e = s;
        while (e + 1 < d.bones && d.bone[e + 1] - d.bone[e] <= kGap && d.bone[e + 1] - first < kRun) ++e;
        const int count = d.bone[e] - first + 1;
        const bool read = first + count <= rig.bones &&
                          mem::read(arr + (uintptr_t)first * layout::kBoneStride, buf, (size_t)count * layout::kBoneStride);
        for (int k = s; k <= e; ++k) {
            ok[k] = false;
            if (!read) continue;
            memcpy(&out[k], buf + (size_t)(d.bone[k] - first) * layout::kBoneStride, sizeof(V3));
            const V3 v = out[k];
            // A bone parked away from the model (an effect, a prop) is that
            // bone's problem, not the pose's.
            ok[k] = std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && distance(v, origin) < 400;
            any |= ok[k];
        }
        s = e + 1;
    }
    return any;
}

static_assert(sizeof(hitboxes::Bone) == layout::kBoneStride, "a bone is read whole");

bool head_bone(uintptr_t node, const Rig& rig, V3 origin, hitboxes::Bone& out) {
    if (!rig.head_box || rig.head_bone < 0 || rig.head_bone >= rig.bones || !fields::node::hitbox_set.usable())
        return false;
    uint8_t set = 0;
    if (!mem::read(node + fields::node::hitbox_set, &set, 1)) return false;
    if (set != rig.head_box->set) {
        if (!rig.told_set)
            GK_INFO("[skeleton] %s: hitbox set %d in use, not %d; its head aim point stays the joint", rig.head_box->model,
                    set, rig.head_box->set);
        rig.told_set = true;
        return false;
    }
    const uintptr_t arr = mem::rv<uintptr_t>(node + fields::node::model_state + layout::kBoneArrayInModelState);
    hitboxes::Bone b;
    if (arr < 0x10000 || !mem::read(arr + (uintptr_t)rig.head_bone * layout::kBoneStride, &b, sizeof b)) return false;
    const V3 p = b.position;
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || distance(p, origin) >= 400) return false;
    out = b;
    return true;
}

bool model_path(uintptr_t node, char* out, size_t n) {
    const uintptr_t s = mem::rv<uintptr_t>(node + fields::node::model_state + fields::node::model_name);
    if (s < 0x10000 || n == 0) return false;
    if (!mem::read(s, out, n) && !mem::read(s, out, n = std::min<size_t>(n, 64))) return false;
    out[n - 1] = 0;
    return out[0] != 0;
}

void forget() { g_n = 0; p_rigs.set("none cached"); }
int cached() { return g_n; }

} // namespace gk::game::skeleton
