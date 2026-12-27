// game/survival: whether a hit can kill a hero at all, the verdict every
// kill call shares (Assassinate, the ability marks, Killing Blow, the
// scripts' game.spirit_hit).
#include "game/items.h"
#include "game/states.h"
#include "game/survival.h"
#include "tools/tests/test.h"
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace st = gk::game::states;

namespace {

game::Hero enemy() {
    game::Hero h{};
    h.alive = h.known = h.enemy = true;
    h.handle = 0x123;
    h.health = 200;
    h.max_health = 1000;
    h.states.words = 12;
    return h;
}

void put(game::Hero& h, const game::enums::Value& v) {
    const int i = v.get();
    h.states.bits[i >> 5] |= 1u << (i & 31);
}

using game::Fate;
using game::HitKind;

Fate fate(const game::Hero& h, HitKind k, const game::Saves& s = game::kNoSaves) { return game::survival(h, k, s).fate; }

} // namespace

GK_TEST(111, "survival: states, immunities and saves decide whether a hit can kill") {
    const game::Hero plain = enemy();
    check(fate(plain, HitKind::Spirit) == Fate::Dies && fate(plain, HitKind::Bullet) == Fate::Dies &&
              fate(plain, HitKind::Execute) == Fate::Dies,
          "nothing on them, every save known absent: every kind can kill");
    check(game::survival(plain, HitKind::Spirit, game::kNoSaves).dies(), "dies() says so");

    game::Hero unread = enemy();
    unread.states.words = 0;
    check(fate(unread, HitKind::Spirit) == Fate::Unknown, "states unread: unknown, never dies");

    game::Hero untouchable = enemy();
    untouchable.takes_damage = false;
    check(fate(untouchable, HitKind::Bullet) == Fate::CantDie, "takes no damage: can't die");

    game::Hero tech = enemy();
    put(tech, st::tech_invulnerable);
    check(fate(tech, HitKind::Spirit) == Fate::CantDie && fate(tech, HitKind::Bullet) == Fate::Dies &&
              fate(tech, HitKind::Execute) == Fate::CantDie,
          "tech invulnerable: abilities and the execute can't, bullets can");

    game::Hero tech_damage = enemy();
    put(tech_damage, st::tech_damage_invulnerable);
    check(fate(tech_damage, HitKind::Spirit) == Fate::CantDie && fate(tech_damage, HitKind::Execute) == Fate::Dies,
          "tech damage invulnerable: spirit damage can't, the execute isn't stopped by it");

    game::Hero bullets = enemy();
    put(bullets, st::bullet_invulnerable);
    check(fate(bullets, HitKind::Bullet) == Fate::CantDie && fate(bullets, HitKind::Spirit) == Fate::Dies,
          "bullet invulnerable: bullets only");

    for (const game::enums::Value* v : {&st::unkillable, &st::unkillable_hidden}) {
        game::Hero h = enemy();
        put(h, *v);
        check(fate(h, HitKind::Spirit) == Fate::CantDie && fate(h, HitKind::Bullet) == Fate::CantDie &&
                  fate(h, HitKind::Execute) == Fate::CantDie,
              "unkillable: no kind kills, the execute included", "%s", v->name());
    }

    // Each save alone.
    struct Row {
        game::Saves s;
        Fate want;
        const char* what;
    };
    const Row rows[] = {
        {{1, 0, 0, 0, 0}, Fate::CantDie, "Cheat Death just saved them"},
        {{0, 0, 1, 0, 0}, Fate::Saved, "Cheat Death is ready"},
        {{0, 0, 0, 1, 0}, Fate::Saved, "Christmas Miracle is ready"},
        {{0, 0, 0, 0, 1}, Fate::Saved, "Shocking Reanimation is ready"},
        {{0, 1, 0, 0, 0}, Fate::Unknown, "a Mistletoe link may save them"},
        {{-1, 0, 0, 0, 0}, Fate::Unknown, "their modifiers are unreadable"},
        {{0, -1, 0, 0, 0}, Fate::Unknown, "their modifiers are unreadable"},
        {{0, 0, -1, 0, 0}, Fate::Unknown, "whether their Cheat Death is ready is unknown"},
        {{0, 0, 0, -1, 0}, Fate::Unknown, "whether their Christmas Miracle is ready is unknown"},
        {{0, 0, 0, 0, -1}, Fate::Unknown, "whether Shocking Reanimation is ready is unknown"},
        {game::Saves{}, Fate::Unknown, "their modifiers are unreadable"},
    };
    for (const Row& r : rows) {
        const game::Survival v = game::survival(plain, HitKind::Spirit, r.s);
        check(v.fate == r.want && !std::strcmp(v.why, r.what), "a save", "%s: %s, %s", r.what,
              game::fate_name(v.fate), v.why);
    }

    // A known save outranks an unknown one: a ready Cheat Death is enough.
    check(fate(plain, HitKind::Spirit, {0, -1, 1, -1, -1}) == Fate::Saved, "ready Cheat Death, the rest unread: saved");
    // Immunity is named before a save.
    check(!std::strcmp(game::survival(tech, HitKind::Spirit, {0, 0, 1, 0, 0}).why, "abilities can't hurt them now"),
          "immune and Cheat Death ready: the immunity is the reason");

    check(game::Survival{Fate::CantDie}.spared() && game::Survival{Fate::Saved}.spared() &&
              !game::Survival{Fate::Dies}.spared() && !game::Survival{Fate::Unknown}.spared(),
          "spared: can't die or saved, not unknown");
    check(!std::strcmp(game::fate_name(Fate::Dies), "dies") && !std::strcmp(game::fate_name(Fate::CantDie), "cant_die") &&
              !std::strcmp(game::fate_name(Fate::Saved), "saved") && !std::strcmp(game::fate_name(Fate::Unknown), "unknown"),
          "the scripts' names");
}

GK_TEST(112, "survival: reading the saves") {
    // No pawn: the modifiers are unread. No server here: items not held
    // can't be known not held (the client isn't sent every enemy's).
    game::Hero h = enemy();
    h.items = 0;
    game::Saves s = game::saves(h, 0, 100);
    check(s.cheat_death_immunity == -1 && s.mistletoe == -1, "no pawn: the modifiers are unknown");
    check(s.cheat_death == -1 && s.miracle == -1, "no server: the items are unknown");
    check(s.revive == 0, "not Victor: no revive");
    check(game::survival(h, HitKind::Spirit, s).fate == Fate::Unknown, "and the verdict is unknown");

    // The player data's item list read (any match, hosted here or not): an
    // item missing from it isn't held.
    game::Hero listed = enemy();
    listed.items = 0;
    listed.items_listed = true;
    const game::Saves ls = game::saves(listed, 0, 100);
    check(ls.cheat_death == 0 && ls.miracle == 0, "listed, neither held: not held, with no server");
    check(game::survival(listed, HitKind::Spirit, {0, 0, ls.cheat_death, ls.miracle, ls.revive}).fate == Fate::Dies,
          "and with the modifiers read clean, the hit kills");
    // Held, with no server to read its cooldown: unknown.
    if (const game::items::Item* cd = game::items::by_name("upgrade_cheat_death")) {
        listed.item[0] = cd->id;
        listed.items = 1;
        check(game::saves(listed, 0, 100).cheat_death == -1, "Cheat Death held, its cooldown unread: unknown");
    } else check(false, "Cheat Death in the items table");

    // Victor: his ultimate, read like every ultimate.
    game::Hero v = enemy();
    std::strcpy(v.name, "Victor");
    v.slot[3].known = true;
    check(game::saves(v, 0, 100).revive == 1, "Victor, trained and off cooldown: ready");
    v.slot[3].cooling = true;
    v.slot[3].cooldown_end = 150;
    check(game::saves(v, 0, 100).revive == 0, "cooling down: not ready");
    check(game::saves(v, 0, 160).revive == 1, "past its end: ready");
    v.slot[3].cooling = false;
    v.slot[3].locked = true;
    check(game::saves(v, 0, 100).revive == 0, "not trained: not ready");
    v.slot[3].known = false;
    check(game::saves(v, 0, 100).revive == -1, "unread: unknown");
}
