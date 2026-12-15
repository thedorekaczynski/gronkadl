#include "game/rig.h"
#include "game/rig_plans.h"
#include <cctype>
#include <cstring>

namespace gk::game::rig {
namespace {
void lower(const char* s, char* out, size_t n) {
    size_t i = 0;
    for (; s[i] && i + 1 < n; ++i) out[i] = (char)tolower((unsigned char)s[i]);
    out[i] = 0;
}

// Substrings, lowercase. Each was read off the installed rigs. No "ear": it
// is inside "forearm" ("_ear_" below is the rabbit's). "ball" stays out of
// here (ball_L/R are toe joints), so "balloon" is named. "tail" and "wing"
// are anatomy now; the worn things that share the word are named instead:
// coat (coattail), cloak (Holliday's cloak_tail), ponytail, detail.
const char* const kJunk[] = {
    "root", "iktarget", "ik_", "tracker", "offset", "hier", "jnt", "attach", "helper", "hlp", "twist", "roll",
    "align", "scale",
    "object_", "prop", "weapon", "gun", "muzzle", "handle", "book", "flask", "muddler", "balloon",
    "cloth", "hair", "ponytail", "skirt", "coat", "cloak", "cape", "sleeve", "scarf", "strap", "belt", "pouch",
    "bag", "hat", "brim", "necklace", "dangle", "detail",
    "fx", "trail",
    "inflated_",   // Viscous's deformation tree, not his limbs
    "finger", "thumb", "index", "middle", "pinky", "jaw", "eye", "brow", "lip", "tongue", "teeth",
    "face", "cheek", "nose", "belly", "breast",
};
// The anatomical stems of the dumped rigs: human, the hex forms' (the
// rabbit's _arm_/_leg_/_ear_/digits, the pigeon's torso chain), and the
// creatures' (tails, wings, the werewolf's pasterns).
const char* const kBody[] = {
    "pelvis", "hip", "spine", "chest", "neck", "head", "clavicle", "shoulder", "arm_upper", "arm_lower",
    "forearm", "elbow", "wrist", "hand", "thigh", "leg_upper", "leg_lower", "knee", "calf", "ankle", "foot",
    "ball", "toe", "_arm_", "_leg_", "_ear_", "digits", "torso", "pastern", "tail", "wing",
};
// Words a bone name may start with and still be the body itself, not a
// creature's namespace: R_LegAnkle, toeD_0_L, Spine_2, wing_0_L.
const char* const kWords[] = {
    "pelvis", "hip", "spine", "chest", "neck", "head", "clavicle", "shoulder", "arm", "forearm", "elbow", "wrist",
    "hand", "thigh", "leg", "knee", "calf", "ankle", "foot", "ball", "toe", "ear", "digits", "torso", "pastern",
    "tail", "wing",
};

bool is_side(const char* t, size_t len) {
    return (len == 1 && (*t == 'l' || *t == 'r')) || (len == 4 && !strncmp(t, "left", 4)) ||
           (len == 5 && !strncmp(t, "right", 5));
}

bool is_word(const char* t, size_t len) {
    for (const char* w : kWords) {
        const size_t wl = strlen(w);
        if (wl <= len && !strncmp(t, w, wl)) return true;
    }
    return false;
}

// The name after its sides and namespace ("baba_head" -> "head").
const char* bare(const char* lc) {
    const char* t = lc;
    for (;;) {
        while (*t == '_') ++t;
        const char* e = t;
        while (*e && *e != '_') ++e;
        if (e == t) return t;
        if (is_side(t, (size_t)(e - t))) { t = e; continue; }
        if (!is_word(t, (size_t)(e - t)) && *e) { t = e; continue; }   // a namespace, with more after it
        return t;
    }
}
} // namespace

bool is_body(const char* name) {
    if (!name || !name[0]) return false;
    char lc[64];
    lower(name, lc, sizeof lc);
    for (const char* j : kJunk) if (strstr(lc, j)) return false;
    for (const char* b : kBody) if (strstr(lc, b)) return true;
    return false;
}

void namespace_of(const char* name, char* out, size_t n) {
    if (!n) return;
    out[0] = 0;
    if (!name) return;
    char lc[64];
    lower(name, lc, sizeof lc);
    const char* t = lc;
    for (;;) {
        while (*t == '_') ++t;
        const char* e = t;
        while (*e && *e != '_') ++e;
        const size_t len = (size_t)(e - t);
        if (!len) return;
        if (is_side(t, len)) { t = e; continue; }
        if (is_word(t, len)) return;
        const size_t k = len < n - 1 ? len : n - 1;
        memcpy(out, t, k);
        out[k] = 0;
        return;
    }
}

bool check_parents(int* pa, int n) {
    if (n < 1 || n > kMaxBones) return false;
    int real = 0;
    for (int i = 0; i < n; ++i) {
        if (pa[i] < -1 || pa[i] >= i) pa[i] = -1;
        if (pa[i] >= 0) ++real;
    }
    // Hyperline's carrier is three bones in a chain (root_motion ->
    // zipline_drive -> bottle): too small for the shape tests, exact anyway.
    if (n == 3) return pa[0] == -1 && pa[1] == 0 && pa[2] == 1;
    // No ratio of parented bones: real rigs carry whole forests of unparented
    // helper and cloth bones (Lady Geist 553 of 704, Yamato 389 of 509), and
    // a rule like "a third parented, under two-thirds roots" rejects both.
    if (real < 8) return false;
    static thread_local int kids[kMaxBones];
    for (int i = 0; i < n; ++i) kids[i] = 0;
    for (int i = 1; i < n; ++i) if (pa[i] >= 0) ++kids[pa[i]];
    int max_kids = 0, branching = 0, forks = 0, max_depth = 0;
    for (int i = 0; i < n; ++i) {
        if (kids[i] > max_kids) max_kids = kids[i];
        if (kids[i]) ++branching;
        if (kids[i] >= 2) ++forks;
        int d = 0;
        for (int k = i; pa[k] >= 0 && d <= n; k = pa[k]) ++d;
        if (d > max_depth) max_depth = d;
    }
    // Every installed rig forks many times over: limbs, but also the IK
    // targets and helpers that hang off shared bones. One long chain is
    // memory that happens to count upwards.
    return max_depth >= 4 && branching >= 6 && forks >= 2 && max_kids <= n / 3 + 2;
}

void links(const int* parent, const bool* keep, int n, int* link) {
    for (int i = 0; i < n; ++i) {
        link[i] = -1;
        if (!keep[i]) continue;
        for (int k = parent[i], guard = 0; k >= 0 && k < n && guard <= n; k = parent[k], ++guard)
            if (keep[k]) { link[i] = k; break; }
    }
}

Selection select(const char* model, const char* const* names, const int* parent, int n, bool* keep, int* link) {
    Selection s;
    if (n <= 0 || n > kMaxBones) return s;
    static thread_local bool body[kMaxBones];
    static thread_local int top[kMaxBones], size[kMaxBones];
    int first = -1;
    for (int i = 0; i < n; ++i) {
        body[i] = names[i] && is_body(names[i]);
        if (body[i] && first < 0) first = i;
        keep[i] = false;
        link[i] = -1;
    }
    if (first < 0) return s;

    // 1. The hero's bones: body names in its namespace, or in none.
    namespace_of(names[first], s.hero, sizeof s.hero);
    const Plan* plan = plan_for(model);
    for (int i = 0; i < n; ++i) {
        if (!body[i]) continue;
        char ns[24];
        namespace_of(names[i], ns, sizeof ns);
        keep[i] = !ns[0] || !strcmp(ns, s.hero) || (plan && plan->also && !strcmp(ns, plan->also));
    }

    // 2. The largest tree of them; anything else is a separate thing.
    links(parent, keep, n, link);
    for (int i = 0; i < n; ++i) size[i] = 0;
    for (int i = 0; i < n; ++i) {
        if (!keep[i]) continue;
        top[i] = link[i] >= 0 && link[i] < i ? top[link[i]] : i;
        ++size[top[i]];
    }
    int root = -1;
    for (int i = 0; i < n; ++i)
        if (size[i] > (root < 0 ? 0 : size[root])) root = i;
    for (int i = 0; i < n; ++i) {
        keep[i] = keep[i] && top[i] == root;
        if (keep[i]) ++s.kept;
    }
    links(parent, keep, n, link);
    s.root = root;
    s.head = head_of(names, parent, keep, n);
    body_of(names, parent, keep, n, root, s.head, s.chest, s.pelvis);
    return s;
}

Drawing draw(const bool* keep, const int* link, int head, int n) {
    Selection s;
    s.head = head;
    return draw(keep, link, s, n);
}

Drawing draw(const bool* keep, const int* link, const Selection& s, int n) {
    const int head = s.head;
    Drawing d;
    static thread_local int16_t slot[kMaxBones];
    // Which bones are used: both ends of every line, and the head.
    static thread_local bool used[kMaxBones];
    int lines = 0;
    for (int i = 0; i < n && i < kMaxBones; ++i) used[i] = false;
    for (int i = 0; i < n && i < kMaxBones; ++i) {
        if (!keep[i] || link[i] < 0) continue;
        if (lines == Drawing::kMaxLines) { d.clipped = true; break; }
        used[i] = used[link[i]] = true;
        ++lines;
    }
    const int points[] = {head, s.chest, s.pelvis};
    for (int b : points)
        if (b >= 0 && b < n && b < kMaxBones) used[b] = true;
    for (int i = 0; i < n && i < kMaxBones; ++i) {
        slot[i] = -1;
        if (used[i] && d.bones < Drawing::kMaxBones) { slot[i] = (int16_t)d.bones; d.bone[d.bones++] = (int16_t)i; }
    }
    for (int i = 0; i < n && i < kMaxBones && d.lines < lines; ++i) {
        if (!keep[i] || link[i] < 0 || slot[i] < 0 || slot[link[i]] < 0) continue;
        d.from[d.lines] = (uint8_t)slot[i];
        d.to[d.lines] = (uint8_t)slot[link[i]];
        ++d.lines;
    }
    const auto slot_of = [&](int b) { return b >= 0 && b < n && b < kMaxBones ? (int)slot[b] : -1; };
    d.head = slot_of(head);
    d.chest = slot_of(s.chest);
    d.pelvis = slot_of(s.pelvis);
    return d;
}

void body_of(const char* const* names, const int* parent, const bool* keep, int n, int root, int head, int& chest,
             int& pelvis) {
    chest = pelvis = -1;
    if (head < 0 || head >= n) return;
    const auto bare_of = [&](int i, char* lc, size_t size) {
        lower(names[i] ? names[i] : "", lc, size);
        return bare(lc);
    };
    for (int i = 0; i < n; ++i) {
        if (!keep[i]) continue;
        char lc[64];
        if (!strcmp(bare_of(i, lc, sizeof lc), "pelvis")) { pelvis = i; break; }
    }
    if (pelvis < 0 && root >= 0 && root < n && keep[root]) pelvis = root;

    // The head's kept ancestors, nearest first, stopping at the pelvis.
    int chain[kMaxBones], depth = 0;
    for (int b = parent[head]; b >= 0 && b < n && depth < kMaxBones; b = parent[b]) {
        if (!keep[b]) continue;
        if (b == pelvis) break;
        chain[depth++] = b;
    }
    for (int i = 0; i < depth; ++i) {
        char lc[64];
        const char* b = bare_of(chain[i], lc, sizeof lc);
        if (!strncmp(b, "spine", 5) || !strncmp(b, "chest", 5) || !strncmp(b, "torso", 5)) { chest = chain[i]; return; }
    }
    if (depth) chest = chain[depth / 2];
}

int head_of(const char* const* names, const int* parent, const bool* keep, int n) {
    int first_headish = -1;
    for (int i = 0; i < n; ++i) {
        if (!keep[i] || !names[i]) continue;
        char lc[64];
        lower(names[i], lc, sizeof lc);
        const char* b = bare(lc);
        if (!strcmp(b, "head")) return i;
        if (first_headish < 0 && !strncmp(b, "head", 4) && !strstr(b, "end")) first_headish = i;
    }
    if (first_headish >= 0) return first_headish;
    // No head bone: where the eyes are.
    for (int i = 0; i < n; ++i) {
        if (!names[i] || parent[i] < 0 || parent[i] >= n || !keep[parent[i]]) continue;
        char lc[64];
        lower(names[i], lc, sizeof lc);
        if (strstr(lc, "eye")) return parent[i];
    }
    return -1;
}

} // namespace gk::game::rig
