// game/kit: the game's own hero and ability table (kit.generated.h and
// assets/game_art.png, from tools/game_art.py). A bad regeneration shows here
// before it shows as a "?" icon or a missing hero page.
#include "game/heroes.h"
#include "game/kit.h"
#include "tools/tests/test.h"
#include <cstdio>
#include <cstring>
#include <set>
#include <string>

using namespace gk::game;
using namespace gk::test;

namespace {
bool inside(const kit::Cell& c) {
    return c.w > 0 && c.h > 0 && c.x + c.w <= kit::atlas_w() && c.y + c.h <= kit::atlas_h();
}
uint32_t be32(const unsigned char* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
} // namespace

GK_TEST(60, "kit: every hero has its four, in slot order") {
    const auto heroes = kit::heroes();
    check(heroes.size() >= 40, "the released heroes are there", "%zu", heroes.size());
    int bad = 0;
    for (const kit::Hero& h : heroes)
        for (int s = 0; s < 4; ++s) {
            const kit::Ability* a = kit::signature(h, s);
            if (!a || a->slot != s || a->form != 0 || strcmp(a->hero, h.code) || !a->name[0]) {
                if (++bad <= 3) check(false, "a signature ability", "%s slot %d", h.name, s + 1);
            }
        }
    check(bad == 0, "each has slots 1-4 filled with its own named abilities", "%d wrong", bad);
    for (size_t i = 1; i < heroes.size(); ++i)
        if (_stricmp(heroes[i - 1].name, heroes[i].name) > 0) { check(false, "sorted by name", "%s before %s", heroes[i - 1].name, heroes[i].name); return; }
    check(true, "sorted by name");
}

GK_TEST(60, "kit: ids are unique, every picture is inside the atlas") {
    std::set<std::string> ids;
    int dupes = 0, outside = 0;
    for (const kit::Ability& a : kit::abilities()) {
        if (!ids.insert(a.id).second) ++dupes;
        if (!inside(a.icon)) ++outside;
    }
    for (const kit::Hero& h : kit::heroes()) outside += !inside(h.icon) + !inside(h.card);
    check(dupes == 0, "no ability is listed twice (each has its own setting)", "%d", dupes);
    // The server names a player's hero by this number (m_nHeroID); a hexed
    // hero is named through it.
    int id_bad = 0;
    for (const kit::Hero& h : kit::heroes()) id_bad += h.id <= 0 || kit::hero_by_id(h.id) != &h;
    check(id_bad == 0 && !kit::hero_by_id(0), "every hero has its own hero id, and 0 is nobody", "%d bad", id_bad);
    check(outside == 0, "every icon, portrait and card lies inside the atlas", "%d outside", outside);
    // A page is 2048 square and gfx/images.cpp keeps a 1 px gutter on each side.
    check(kit::atlas_h() <= 2046 && kit::atlas_w() <= 2046, "the atlas fits one image page", "%dx%d", kit::atlas_w(), kit::atlas_h());

    // The PNG that ships is the one the table was cut from.
    const std::string png = slurp(GK_SOURCE_DIR "/assets/game_art.png");
    const auto* p = (const unsigned char*)png.data();
    const bool header = png.size() > 24 && !memcmp(p, "\x89PNG\r\n\x1a\n", 8) && !memcmp(p + 12, "IHDR", 4);
    check(header && (int)be32(p + 16) == kit::atlas_w() && (int)be32(p + 20) == kit::atlas_h(),
          "assets/game_art.png is the size the table says", "%ux%u", header ? be32(p + 16) : 0, header ? be32(p + 20) : 0);
}

GK_TEST(60, "kit: complete release portraits and abilities") {
    for (const char* name : {"Nurse Harrow", "Violet", "Baba"}) {
        const auto* hero = kit::hero_named(name);
        check(hero && kit::hero_by_id(hero->id) == hero && inside(hero->icon) && inside(hero->card),
              "portrait and card", "%s", name);
        if (!hero) continue;
        std::set<std::pair<int, int>> cells;
        for (int i = 0; i < 4; ++i) {
            const auto* slot = kit::signature(*hero, i);
            if (slot && inside(slot->icon) && slot->name[0]) cells.emplace(slot->icon.x, slot->icon.y);
        }
        check(cells.size() == 4, "four distinct icons", "%s", name);
    }
    check(!kit::hero("genericperson"), "generic placeholder is excluded");
}

GK_TEST(60, "kit: Silver's werewolf form") {
    const kit::Hero* silver = kit::hero_named("silver");
    check(silver != nullptr, "Silver is found by name, any case");
    if (!silver) return;
    const auto forms = kit::forms_of(*silver);
    check(forms.size() == 1 && !strcmp(forms[0].by, "ability_werewolf_transformation") && !strcmp(forms[0].name, "Werewolf"),
          "one form, brought by Lycan Curse", "%zu", forms.size());
    if (forms.empty()) return;
    const auto all = kit::abilities();
    bool slots = forms[0].count == 3;
    for (int i = 0; slots && i < forms[0].count; ++i) {
        const kit::Ability& a = all[forms[0].first + i];
        slots = a.slot == i && a.form == 1 && !strcmp(a.hero, silver->code);
    }
    check(slots, "it replaces slots 1-3, and they are hers");
    const kit::Ability* lycan = kit::ability("ability_werewolf_transformation");
    check(lycan && lycan->slot == 3 && kit::owner(*lycan) == silver, "Lycan Curse is her ultimate");
    check(kit::forms_of(*kit::hero_named("Haze")).empty(), "a hero without a form has none");
}

GK_TEST(60, "kit: the hero you play is found from its model's name") {
    // The local player's hero comes from game/heroes (the model) and is looked
    // up here by name: the two tables must agree on every released hero.
    size_t n = 0;
    const heroes::Name* names = heroes::table(&n);
    int missing = 0;
    for (const kit::Hero& h : kit::heroes()) {
        bool found = false;
        for (size_t i = 0; i < n && !found; ++i) found = !_stricmp(names[i].name, h.name);
        if (!found && ++missing <= 3) check(false, "a kit hero the model table names", "%s", h.name);
    }
    check(missing == 0, "every kit hero's name is one game/heroes gives", "%d missing", missing);
    check(kit::hero_named("MO & KRILL") && kit::hero_named("Nobody") == nullptr, "lookups ignore case and miss cleanly");
}

GK_TEST(60, "kit: how each ability is aimed") {
    const kit::Ability* dagger = kit::ability("ability_sleep_dagger");
    const kit::Ability* fixation = kit::ability("citadel_ability_fixation");
    const kit::Ability* bola = kit::ability("ability_werewolf_netshot");
    check(dagger && dagger->aim == kit::Aim::Projectile && dagger->aimed(), "Sleep Dagger is a projectile");
    check(bola && bola->aim == kit::Aim::Projectile, "Entangling Bola, fired as a bullet, is a projectile too");
    check(!fixation || (fixation->aim == kit::Aim::Passive && !fixation->aimed()), "a passive is never aimed");
    int aimed = 0;
    for (const kit::Ability& a : kit::abilities()) aimed += a.aimed();
    check(aimed > 60 && aimed < (int)kit::abilities().size(), "some abilities are aimed, not all", "%d of %zu", aimed,
          kit::abilities().size());
}
