// features/combat/targets: heroes left out while invisible or while what's
// aimed can't hurt them, from their modifier states.
#include "features/combat/targets.h"
#include "game/states.h"
#include "tools/tests/test.h"

using namespace gk;
using namespace gk::test;
namespace co = gk::combat;
namespace st = gk::game::states;

namespace {

game::Hero enemy(float x) {
    game::Hero h{};
    h.alive = h.known = h.enemy = true;
    h.handle = 0x100 + (uint32_t)x;
    h.origin = {x, 0, 0};
    h.head = {x, 0, 64};
    h.chest = {x, 0, 48};
    h.pelvis = {x, 0, 32};
    h.mins = {-16, -16, 0};
    h.maxs = {16, 16, 72};
    h.health = h.max_health = 500;
    h.states.words = 12;
    return h;
}

void put(game::Hero& h, const game::enums::Value& v) {
    const int i = v.get();
    h.states.bits[i >> 5] |= 1u << (i & 31);
}

} // namespace

GK_TEST(110, "targets: invisible and invulnerable heroes left out when asked") {
    game::World w{};
    w.in_match = true;
    w.local.valid = true;
    w.local.pawn = 1;
    w.heroes = 4;
    w.hero[0] = enemy(500);                      // plain
    w.hero[1] = enemy(600);
    put(w.hero[1], st::invisible);               // hidden
    w.hero[2] = enemy(700);
    put(w.hero[2], st::bullet_invulnerable);     // bullets can't hurt
    w.hero[3] = enemy(800);
    put(w.hero[3], st::tech_invulnerable);       // abilities can't hurt

    check(!co::invisible(w.hero[0]) && co::invisible(w.hero[1]), "invisible reads INVISIBLE_TO_ENEMY");
    check(co::bullet_immune(w.hero[2]) && !co::spirit_immune(w.hero[2]), "bullet invulnerable: bullets only");
    check(co::spirit_immune(w.hero[3]) && !co::bullet_immune(w.hero[3]), "tech invulnerable: abilities only");
    game::Hero full = enemy(0);
    put(full, st::invulnerable);
    check(co::bullet_immune(full) && co::spirit_immune(full), "invulnerable: neither hurts");
    game::Hero unknown = enemy(0);
    unknown.states.words = 0;
    put(unknown, st::invulnerable);
    check(!co::bullet_immune(unknown) && !co::invisible(unknown), "states unknown: never left out on a guess");

    co::Filter f;
    f.point = co::Chest;
    co::Target t[8];
    const V3 eye{0, 0, 48};
    const game::Angles view{0, 0};
    check(co::gather(w, eye, view, f, t, 8) == 4, "nothing asked: all four");
    f.skip_invisible = true;
    int n = co::gather(w, eye, view, f, t, 8);
    bool hidden_out = n == 3;
    for (int i = 0; i < n; ++i) hidden_out &= t[i].index != 1;
    check(hidden_out, "Skip invisible: the hidden one is out");
    f.skip_immune = co::Immune::Bullets;
    n = co::gather(w, eye, view, f, t, 8);
    check(n == 2, "and bullets: the bullet-immune one is out, the tech-immune one stays", "%d", n);
    f.skip_invisible = false;
    f.skip_immune = co::Immune::Spirit;
    n = co::gather(w, eye, view, f, t, 8);
    bool spirit_out = n == 3;
    for (int i = 0; i < n; ++i) spirit_out &= t[i].index != 3;
    check(spirit_out, "a cast: the one abilities can't hurt is out");
}
