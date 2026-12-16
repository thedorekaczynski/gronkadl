// game/items: the table written by tools/items.py, against the engine's own
// name token, and the check every console item name passes.
#include "game/items.h"
#include "game/properties.h"
#include "tools/tests/test.h"
#include <cstdio>
#include <set>
#include <string>

using namespace gk;
using namespace gk::test;
namespace items = gk::game::items;

GK_TEST(104, "items: every row's id is the engine's token of its name") {
    int rows = 0, wrong = 0, sold = 0;
    const char* first_wrong = "";
    std::set<uint32_t> ids;
    std::set<std::string> names;
    for (const items::Item& i : items::all()) {
        ++rows;
        if (i.sold && !i.street_brawl) ++sold;
        if (game::properties::ability_id(i.name) != i.id && !wrong++) first_wrong = i.name;
        ids.insert(i.id);
        names.insert(i.name);
    }
    check(rows > 100, "the table is there", "%d rows", rows);
    check(wrong == 0, "every id matches", "%d wrong, the first %s", wrong, first_wrong);
    check((int)ids.size() == rows && (int)names.size() == rows, "ids and names are unique");
    check(sold > 50, "items in the shop outside Street Brawl", "%d", sold);
}

GK_TEST(104, "items: by name and by id find the same row") {
    const items::Item* a = items::by_name("upgrade_high_velocity_mag");
    check(a != nullptr, "High-Velocity Rounds by its name");
    if (!a) return;
    check(items::by_id(a->id) == a, "and by its id");
    check(a->tier == 1 && a->slot == items::Slot::Weapon && a->sold, "a tier 1 weapon item, sold", "tier %d", a->tier);
    check(items::by_name("no_such_item") == nullptr, "an unknown name: none");
    check(items::by_id(0) == nullptr, "id 0: none");
    for (const items::Item& i : items::all())
        if (!items::plausible_name(i.name)) {
            check(false, "every name in the table passes the name check", "%s", i.name);
            return;
        }
    check(true, "every name in the table passes the name check");
}

GK_TEST(104, "items: the name check lets only an internal name through") {
    check(items::plausible_name("upgrade_sharpshooter"), "lowercase, digits, '_'");
    check(!items::plausible_name(""), "empty: no");
    check(!items::plausible_name("a;quit"), "a ';' (a second command): no");
    check(!items::plausible_name("a b"), "a space (a second argument): no");
    check(!items::plausible_name("Upgrade"), "uppercase: no");
    check(!items::plausible_name("a\"b"), "a quote: no");
    check(!items::plausible_name(std::string(64, 'a')), "64 characters: no");
    check(items::plausible_name(std::string(63, 'a')), "63: yes");
}
