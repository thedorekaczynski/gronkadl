// game/rig on every installed hero body and form model (rigs.generated.h,
// from tools/rig_fixture.py): the skeleton the ESP would draw for each, and
// the specific non-human cases checked by name.
#include "game/rig.h"
#include "game/rig_plans.h"
#include "game/skeleton.h"
#include "tools/tests/test.h"
#include "tools/tests/rigs.generated.h"
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace gk::game;
using namespace gk::test;

namespace {
struct Loaded {
    std::string path;
    int n = 0;
    std::vector<const char*> name;
    std::vector<int> parent, link;
    std::unique_ptr<bool[]> keep;
    rig::Selection sel;
    bool checked = false;

    int count_kept(const char* part) const {
        int k = 0;
        for (int i = 0; i < n; ++i) if (keep[i] && strstr(name[i], part)) ++k;
        return k;
    }
    bool kept(const char* bone) const {
        for (int i = 0; i < n; ++i) if (keep[i] && !strcmp(name[i], bone)) return true;
        return false;
    }
    const char* head() const { return sel.head >= 0 ? name[sel.head] : "(none)"; }
};

Loaded load(const rigfixture::Model& m) {
    Loaded l;
    l.path = m.path;
    l.n = m.count;
    for (const char* s = m.names; (int)l.name.size() < m.count; s += strlen(s) + 1) l.name.push_back(s);
    l.parent.assign(m.parents, m.parents + m.count);
    l.link.resize(m.count);
    l.keep = std::make_unique<bool[]>(m.count);
    l.checked = rig::check_parents(l.parent.data(), l.n);
    l.sel = rig::select(m.path, l.name.data(), l.parent.data(), l.n, l.keep.get(), l.link.data());
    return l;
}

const Loaded* find(const std::vector<Loaded>& all, const char* part) {
    for (const Loaded& l : all) if (strstr(l.path.c_str(), part)) return &l;
    return nullptr;
}

std::vector<Loaded> load_all() {
    std::vector<Loaded> all;
    for (int i = 0; i < rigfixture::kCount; ++i) all.push_back(load(rigfixture::kModels[i]));
    return all;
}
} // namespace

GK_TEST(73, "rig: every installed hero model") {
    const std::vector<Loaded> all = load_all();
    int bad = 0;
    for (const Loaded& l : all) {
        int roots = 0, links = 0;
        for (int i = 0; i < l.n; ++i)
            if (l.keep[i]) { if (l.link[i] < 0) ++roots; else ++links; }
        const char* why = !l.checked              ? "parents rejected"
                          : l.sel.kept < 12       ? "fewer than 12 bones"
                          : roots != 1            ? "not one connected body"
                          : l.sel.head < 0        ? "no head"
                          : links > rig::Drawing::kMaxLines ? "more lines than a drawing holds"
                                                  : nullptr;
        if (why) { check(false, l.path.c_str(), "%s (%d kept, %d roots)", why, l.sel.kept, roots); ++bad; }
    }
    check(bad == 0, "each is one connected body with a head, its parents accepted",
          "%d models, %d wrong", (int)all.size(), bad);

    // The drawing: every line is a kept bone to its link, over bones listed
    // once, ascending; bones anywhere in the model (Geist's head_end is 522).
    int wrong = 0, far = 0, read = 0;
    for (const Loaded& l : all) {
        const rig::Drawing d = rig::draw(l.keep.get(), l.link.data(), l.sel.head, l.n);
        bool ok = !d.clipped && d.lines == l.sel.kept - 1 && d.head >= 0 && d.bone[d.head] == l.sel.head;
        for (int s = 1; s < d.bones; ++s) ok &= d.bone[s] > d.bone[s - 1];
        for (int i = 0; i < d.lines; ++i) ok &= l.link[d.bone[d.from[i]]] == d.bone[d.to[i]];
        if (!ok) { check(false, l.path.c_str(), "drawing doesn't match the selection"); ++wrong; }
        if (d.bones && d.bone[d.bones - 1] >= 256) ++far;
        read += d.bones;
    }
    check(wrong == 0, "each selection packs into a drawing: lines over the bones they use");
    check(far > 0, "bones past 256 are drawn too", "%d models reach past it, "
          "%.0f bones read per hero on average", far, (double)read / (double)all.size());

    int riders = 0;
    for (const Loaded& l : all)
        for (const char* r : {"minion", "owl_", "cat_", "frog_", "pidge", "magic_", "darm_", "handle", "cloak"})
            riders += l.count_kept(r);
    check(riders == 0, "no rider, pet, held or worn thing is drawn as a hero", "%d such bones kept", riders);
}

GK_TEST(74, "rig: heroes that aren't human") {
    const std::vector<Loaded> all = load_all();
    auto expect = [&](const char* model, const char* what, auto&& test) {
        const Loaded* l = find(all, model);
        if (!l) { check(false, what, "%s is not in the fixture (regenerate it?)", model); return; }
        check(test(*l), what, "%s: %d kept, head %s", model, l->sel.kept, l->head());
    };
    expect("/viper/", "Vyper: her tail is drawn", [](const Loaded& l) { return l.count_kept("tail_") >= 8; });
    expect("/ivy/ivy", "Ivy: tail and both wings", [](const Loaded& l) {
        return l.count_kept("tail_") >= 8 && l.kept("wing_2_L") && l.kept("wing_2_R");
    });
    expect("werewolf_transform", "the werewolf: tail and digitigrade legs (pasterns)", [](const Loaded& l) {
        return l.count_kept("tail_") >= 6 && l.kept("pastern_L") && l.kept("pastern_R");
    });
    expect("ratking/ratking.vmdl", "Rat King: his tail, not the rats riding him", [](const Loaded& l) {
        return l.count_kept("tail_") >= 8 && l.count_kept("minion") == 0 && !strcmp(l.head(), "head");
    });
    expect("archer/archer.vmdl", "Grey Talon: him, not the owl on his arm", [](const Loaded& l) {
        return l.count_kept("owl_") == 0 && l.kept("pelvis") && !strcmp(l.head(), "head");
    });
    expect("nano_v2/nano", "Calico: her, not the cat", [](const Loaded& l) { return l.count_kept("cat_") == 0; });
    expect("pocket/pocket", "Pocket: not the frog in the case", [](const Loaded& l) { return l.count_kept("frog_") == 0; });
    expect("dynamo/dynamo.vmdl", "Dynamo: head and arms off his sphere of a body", [](const Loaded& l) {
        return l.kept("head") && l.kept("hand_L") && l.kept("hand_R") && !strcmp(l.head(), "head");
    });
    expect("viscous/viscous", "Viscous: limbs, not the inflated deformation tree",
           [](const Loaded& l) { return l.count_kept("inflated_") == 0 && l.kept("hand_L"); });
    expect("baba/baba.vmdl", "Baba: her and her bench (a plan), not her pigeon", [](const Loaded& l) {
        return !strcmp(l.head(), "baba_head") && l.kept("pelvis") && l.count_kept("pidge") == 0;
    });
    expect("baba_pigeon_transform", "the pigeon hex: no head bone, so the head is where the eyes are",
           [](const Loaded& l) { return !strcmp(l.head(), "pigeon_torso_3"); });
    expect("abilities/rabbit", "the rabbit hex: capitalised names, ears drawn",
           [](const Loaded& l) { return !strcmp(l.head(), "Head") && l.kept("R_ear_3"); });

    int n = 0;
    const rig::Plan* p = rig::plans(&n);
    int found = 0;
    for (int i = 0; i < n; ++i) {
        for (const Loaded& l : all) if (rig::plan_for(l.path.c_str()) == &p[i]) { ++found; break; }
    }
    check(found == n, "every per-model plan names a model in the fixture", "%d of %d", found, n);
}

// Aim's chest and pelvis (rig::body_of) on every model: on the body, in the
// right order up the head's chain, and read by the drawing.
GK_TEST(74, "rig: aim's body points on every installed model") {
    const std::vector<Loaded> all = load_all();
    const auto above = [](const Loaded& l, int low, int high) {   // `low` is an ancestor of `high`
        for (int b = l.parent[high]; b >= 0; b = l.parent[b]) if (b == low) return true;
        return false;
    };
    int bad = 0, spine = 0, chain = 0;
    std::string fallbacks;
    for (const Loaded& l : all) {
        const int c = l.sel.chest, p = l.sel.pelvis;
        const char* why = c < 0 || p < 0                      ? "no chest or pelvis"
                          : !l.keep[c] || !l.keep[p]          ? "a point that isn't drawn"
                          : !above(l, c, l.sel.head)          ? "the chest isn't under the head"
                          : !above(l, p, c)                   ? "the pelvis isn't under the chest"
                                                              : nullptr;
        if (why) { check(false, l.path.c_str(), "%s", why); ++bad; continue; }
        const rig::Drawing d = rig::draw(l.keep.get(), l.link.data(), l.sel, l.n);
        if (d.chest < 0 || d.pelvis < 0 || d.bone[d.chest] != c || d.bone[d.pelvis] != p) {
            check(false, l.path.c_str(), "the drawing doesn't read them");
            ++bad;
            continue;
        }
        char lc[64];
        snprintf(lc, sizeof lc, "%s", l.name[c]);
        for (char& ch : lc) ch = (char)tolower((unsigned char)ch);
        if (strstr(lc, "spine") || strstr(lc, "chest") || strstr(lc, "torso")) ++spine;
        else { ++chain; fallbacks += fallbacks.empty() ? "" : ", "; fallbacks += l.name[c]; }
    }
    check(bad == 0, "each has a chest under its head and a pelvis under that, both drawn",
          "%d models: %d by a spine bone, %d halfway up the chain%s%s", (int)all.size(), spine, chain,
          chain ? " (" : "", chain ? (fallbacks + ")").c_str() : "");
}
