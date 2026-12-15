// game/heroes: model path to display name, on the folder spellings the game
// actually uses.
#include "game/heroes.h"
#include "tools/tests/test.h"
#include <cstring>
#include <set>
#include <string>

using namespace gk::game;
using namespace gk::test;

namespace {
void expect(const char* path, const char* want, bool want_known = true, bool want_form = false) {
    char out[48] = "";
    bool known = false, form = false;
    const bool ok = heroes::name_of(path, out, sizeof out, &known, &form);
    char what[200];
    snprintf(what, sizeof what, "%s -> %s%s", path, want, want_form ? " (a form)" : want_known ? "" : " (unknown)");
    check(ok && !strcmp(out, want) && known == want_known && form == want_form, what, "got \"%s\"%s%s", out,
          known ? "" : ", unknown", form ? ", form" : "");
}
} // namespace

GK_TEST(60, "heroes: model paths") {
    expect("models/heroes/atlas/atlas.vmdl", "Abrams");                          // the internal name
    expect("models/heroes_wip/yamato_v2/yamato_v2.vmdl", "Yamato");              // a revision suffix
    expect("models/heroes/atlas_detective/atlas_detective.vmdl", "Abrams");      // a skin suffix
    expect("models/heroes/prof_dynamo/prof_dynamo.vmdl", "Dynamo");              // a skin prefix
    expect("models/heroes/grey_talon/grey_talon.vmdl", "Grey Talon");            // the display name
    expect("models/heroes/digger/digger.vmdl", "Mo & Krill");                    // neither: an alias
    expect("models/heroes/geist/geist.vmdl", "Lady Geist");
    expect("Models\\Heroes\\Hero_Inferno\\Inferno.vmdl", "Infernus");            // case, backslashes, hero_
    expect("models/heroes/baba/baba_pigeon_transform.vmdl", "Pigeon", true, true);   // a form in its wearer's folder
    expect("models/heroes/rabbit/rabbit.vmdl", "Bunny", true, true);
    expect("models/heroes/some_new_guy/some_new_guy.vmdl", "Some New Guy", false);   // not in the table yet
    expect("magician.vmdl", "Sinclair");                                          // no heroes folder at all

    char out[8] = "x";
    check(!heroes::name_of("", out, sizeof out) && !heroes::name_of(nullptr, out, sizeof out), "no path, no name");
    char small[4];
    check(heroes::name_of("models/heroes/atlas/atlas.vmdl", small, sizeof small) && !strcmp(small, "Abr"),
          "a short buffer is filled and terminated", "\"%s\"", small);
}

GK_TEST(61, "heroes: the generated table") {
    size_t n = 0;
    const heroes::Name* t = heroes::table(&n);
    std::set<std::string> codes;
    bool filled = true;
    for (size_t i = 0; i < n; ++i) {
        if (!t[i].code[0] || !t[i].name[0]) filled = false;
        codes.insert(t[i].code);
    }
    check(n >= 40, "the table has the roster", "%zu heroes", n);
    check(filled && codes.size() == n, "every entry has a code and a name, codes unique");
}
