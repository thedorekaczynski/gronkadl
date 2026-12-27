// game/items: the table written by tools/items.py, against the engine's own
// name token, and the check every console item name passes.
#include "game/items.h"
#include "game/kit.h"
#include "game/modifiers.h"
#include "game/properties.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>

using namespace gk;
using namespace gk::test;
namespace items = gk::game::items;

GK_SIM_TEST(104, "items: conditional bonuses keep their distinct units") {
    auto has = [](const char* name, const char* key, float expected) {
        const auto* item = items::by_name(name);
        float value = 0;
        return item && items::property(*item, key, value) && value == expected;
    };
    check(has("upgrade_arcane_surge", "TechRadiusMultiplierBuff", 12) &&
          has("upgrade_arcane_surge", "TechRangeMultiplierBuff", 12) &&
          has("upgrade_arcane_surge", "BonusAbilityDurationPercent", 15), "range, radius and duration");
    check(has("upgrade_kinetic_sash", "BonusFireRate", 25) &&
          has("upgrade_kinetic_sash", "BonusClipSize", 6), "fire rate and clip size");
    check(has("upgrade_quick_silver", "Damage", 44) &&
          has("upgrade_quick_silver", "AmmoReloadPercent", 100) &&
          has("upgrade_quick_silver", "BonusFireRate", 10), "damage, reload and fire rate");
}

GK_SIM_TEST(104, "items: shop names and active icons agree") {
    int missing = 0, different = 0;
    for (const auto& i : items::all()) {
        if (!i.sold) continue;
        if (!i.display[0]) ++missing;
        if (i.active) {
            const auto* icon = game::kit::ability(i.name);
            if (!icon || std::strcmp(icon->name, i.display)) ++different;
        }
    }
    check(!missing, "every purchasable item has a display name", "%d missing", missing);
    check(!different, "active item icons carry the shop name", "%d different", different);
    const auto* rounds = items::by_name("upgrade_icicle_rounds");
    if (rounds) {
        float cd = 0, damage = 0;
        check(rounds->broker_tier == 1 && rounds->cost == 0 && !rounds->active &&
              items::property(*rounds, "AbilityCooldown", cd) && cd == 5 &&
              items::property(*rounds, "ProcBonusMagicDamage", damage) && damage == 75,
              "Icicle Rounds uses the Broker price and has a separate effect on cooldown");
    }
}

GK_TEST(104, "items: active spirit modifiers are concrete classes in the client") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found"); return; }
    for (const auto& rule : items::spirit_rules()) {
        if (!rule.modifier) {
            check(items::by_id(rule.item) != nullptr, "item found", "0x%08X", rule.item);
            continue;
        }
        const std::string rtti = std::string(".?AV") + rule.modifier + "@@";
        check(items::by_id(rule.item) && mem::rtti_vtable(img.m, rtti.c_str()) != 0,
              "item and modifier class found", "%s", rule.modifier);
    }
}

GK_SIM_TEST(104, "items: temporary resist changes and immunity, never a damage factor") {
    using E = items::SpiritEffect;
    game::modifiers::Spirit s;
    s.apply({1, "", E::Resist});
    check(s.resist_changed && !s.immune, "a stat change only marks a measured hit as possibly stale");
    s.apply({4, "", E::Immune});
    check(s.immune, "spirit immunity");
    // Every item whose modifiers change spirit resist for a while has a rule:
    // the ones that change it on you, and the debuffs others put on you.
    auto rule_for = [](const char* name) {
        const items::Item* it = items::by_name(name);
        for (const auto& rule : items::spirit_rules())
            if (it && rule.item == it->id && rule.effect == E::Resist) return true;
        return false;
    };
    for (const char* name : {"upgrade_colossus", "upgrade_spirit_sap", "upgrade_to_all_a_good_night",
                             "upgrade_jack_in_the_box", "upgrade_acolytes_glove"})
        check(rule_for(name), "a timed resist change has a rule", "%s", name);
    // Immunity is one exact modifier, never any of an item's.
    bool exact = true;
    for (const auto& rule : items::spirit_rules())
        if (rule.effect == E::Immune && !rule.modifier) exact = false;
    check(exact, "every immunity names its modifier class");
}

GK_SIM_TEST(104, "items: every row's id is the engine's token of its name") {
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

GK_SIM_TEST(104, "items: by name and by id find the same row") {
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

GK_SIM_TEST(104, "items: each item's own numbers and the items it builds from") {
    const items::Item* a = items::by_name("upgrade_high_velocity_mag");
    float speed = 0;
    const bool has = a && items::property(*a, "BonusBulletSpeedPercent", speed);   // before the check, which prints it
    check(has && speed == 45, "High-Velocity Rounds: BonusBulletSpeedPercent 45, from its VData", "%.1f", speed);
    bool provides = false;
    if (a)
        for (const items::Property& p : items::properties(*a))
            provides |= !std::strcmp(p.name, "BonusBulletSpeedPercent") &&
                        !std::strcmp(p.provides, "MODIFIER_VALUE_BONUS_BULLET_SPEED_PERCENT");
    check(provides, "and the stat it adds to");
    float none = 7;
    check(a && !items::property(*a, "TechPower", none) && none == 7, "a 0 isn't one of its numbers");

    // upgrade_magic_shock is built from upgrade_magic_burst: holding that,
    // the difference.
    const items::Item* shock = items::by_name("upgrade_magic_shock");
    const items::Item* burst = items::by_name("upgrade_magic_burst");
    check(shock && burst && items::parts(*shock).size() == 1 && items::parts(*shock)[0] == burst->id,
          "upgrade_magic_shock builds from upgrade_magic_burst");
    if (!shock || !burst) return;
    const items::Item* held[] = {a, burst};
    check(items::cost_with(*shock, held, 2) == shock->cost - burst->cost, "holding the part: the difference", "%d",
          items::cost_with(*shock, held, 2));
    check(items::cost_with(*shock, held, 1) == shock->cost, "without it: the full price");
    int dangling = 0;
    for (const items::Item& i : items::all())
        for (const uint32_t p : items::parts(i)) dangling += items::by_id(p) == nullptr;
    check(dangling == 0, "every part is an item in the table", "%d not", dangling);
}

GK_SIM_TEST(104, "items: the name check lets only an internal name through") {
    check(items::plausible_name("upgrade_sharpshooter"), "lowercase, digits, '_'");
    check(!items::plausible_name(""), "empty: no");
    check(!items::plausible_name("a;quit"), "a ';' (a second command): no");
    check(!items::plausible_name("a b"), "a space (a second argument): no");
    check(!items::plausible_name("Upgrade"), "uppercase: no");
    check(!items::plausible_name("a\"b"), "a quote: no");
    check(!items::plausible_name(std::string(64, 'a')), "64 characters: no");
    check(items::plausible_name(std::string(63, 'a')), "63: yes");
}
