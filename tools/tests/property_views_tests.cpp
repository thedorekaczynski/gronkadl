// game/properties: the property views and the game's evaluator found by
// shape in the installed client.dll, and refused when the shape is broken.
#include "core/mem.h"
#include "game/fields.h"
#include "game/items.h"
#include "game/layout.h"
#include "game/properties.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>

using namespace gk;
using namespace gk::test;
namespace pr = gk::game::properties;
namespace L = gk::game::layout;

GK_TEST(99, "property views: found in the installed client.dll") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const pr::Views v = pr::locate(img.m);
    check((bool)v, "the evaluator and the view array", "%s", v.why);
    if (!v) return;
    printf("        %s\n", v.why);
    check(v.init && v.remove, "the initializer and the remover", "");
    check(mem::function_size(img.m, v.evaluate) > 0, "the evaluator has an unwind entry", "");
    check(v.array > v.evaluate, "the array is data past the code", "array +0x%llX",
          (unsigned long long)(v.array - img.m.base));
    // Mapped as data the array is the image's zero-initialized slot: no views.
    const int count = mem::rv<int>(v.array);
    check(count == 0, "no views in an image nothing ran in", "%d", count);
}

GK_TEST(99, "property views: a broken shape is refused") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const pr::Views v = pr::locate(img.m);
    if (!v) { check(false, "found first", "%s", v.why); return; }

    // The evaluator caching somewhere else: it is not called.
    img.duplicate();
    const size_t en = mem::function_size(img.m, v.evaluate);
    const uintptr_t store = mem::find_in(img.in_copy(v.evaluate), en, L::kViewEvaluateStore);
    check(store != 0, "the evaluator's store is in its body", "");
    if (store) {
        *(uint8_t*)(store + 4) = 0x3C;   // movss [rbx+3Ch]
        const pr::Views moved = pr::locate(img.c);
        check(!moved, "a value stored at another offset is refused", "%s", moved.why);
    }

    // The remover gone: a walk could meet dead views, so nothing is used.
    img.duplicate();
    uintptr_t hits[8];
    const int n = mem::scan_all(img.c, L::kViewRemoveSig, hits, 8);
    int broke = 0;
    for (int i = 0; i < n && i < 8; ++i)
        if (mem::rip(hits[i], 2, 6) == img.in_copy(v.array)) {
            *(uint8_t*)(hits[i] + 0x14) = 0x90;   // cmp [rax],rdi no more
            ++broke;
        }
    check(broke == 1, "one remover names the array", "%d", broke);
    const pr::Views no_remover = pr::locate(img.c);
    check(!no_remover, "without its remover the array isn't walked", "%s", no_remover.why);

    // The initializer appending to an array whose allocation count isn't
    // beside it: not the array.
    img.duplicate();
    const size_t in = mem::function_size(img.m, v.init);
    const uintptr_t append = mem::find_in(img.in_copy(v.init), in, L::kViewInitAppend);
    check(append != 0, "the append is in the initializer", "");
    if (append) {
        int32_t d;
        std::memcpy(&d, (void*)(append + 9), 4);
        d += 8;
        std::memcpy((void*)(append + 9), &d, 4);
        const pr::Views other = pr::locate(img.c);
        check(!other, "an append to something else is refused", "%s", other.why);
    }
}

GK_TEST(99, "ability values with no entity: the formula found in the installed client.dll") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const pr::Views v = pr::locate(img.m);
    if (!v) { check(false, "the views first", "%s", v.why); return; }
    check(v.formula(), "GetValueWithUpgrades, the context builder and the VData lookup", "%s", v.formula_why);
    if (!v.formula()) return;
    printf("        %s\n", v.formula_why);
    check(v.category > 0 && v.category < 64, "a VData category from the refresh", "%d", v.category);
    for (const uintptr_t fn : {v.with_upgrades, v.build_context, v.by_id})
        check(mem::function_size(img.m, fn) > 0, "each is a function with an unwind entry", "+0x%llX",
              (unsigned long long)(fn - img.m.base));
    check(v.with_upgrades != v.evaluate && v.build_context != v.by_id, "three different functions", "");
    check(v.stat != 0, "the stat calculator it asks", "%s", v.stat_why);
    check(v.stat && mem::function_size(img.m, v.stat) > 0 && v.stat != v.build_context, "a function of its own", "");
}

GK_TEST(99, "hero stats: a calculator that reads something else is refused") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const pr::Views v = pr::locate(img.m);
    if (!v.stat) { check(false, "found first", "%s", v.stat_why); return; }
    img.duplicate();
    const uintptr_t mods = mem::find_in(img.in_copy(v.stat), mem::function_size(img.m, v.stat), L::kStatModifiers);
    check(mods != 0, "it reads the modifier property", "");
    if (!mods) return;
    *(uint8_t*)(mods + L::kStatModifiersDisp) += 8;
    const pr::Views other = pr::locate(img.c);
    check(other.formula() && !other.stat, "the stat calculator is refused, the formula kept", "%s", other.stat_why);
}

GK_TEST(99, "ability values with no entity: a broken shape is refused") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const pr::Views v = pr::locate(img.m);
    if (!v.formula()) { check(false, "found first", "%s", v.formula_why); return; }

    // The required bits read from another field: not the formula we know.
    img.duplicate();
    const size_t wn = mem::function_size(img.m, v.with_upgrades);
    const uintptr_t bits = mem::find_in(img.in_copy(v.with_upgrades), wn, L::kWithUpgradesBits);
    check(bits != 0, "the required-bits check is in GetValueWithUpgrades", "");
    if (bits) {
        *(uint8_t*)(bits + L::kWithUpgradesBitsDisp) += 2;
        const pr::Views moved = pr::locate(img.c);
        check((bool)moved && !moved.formula(), "bits read elsewhere: the formula is refused, the views kept", "%s",
              moved.formula_why);
    }

    // The context builder reading another field than the modifier property.
    img.duplicate();
    const size_t bn = mem::function_size(img.m, v.build_context);
    const uintptr_t mods = mem::find_in(img.in_copy(v.build_context), bn, L::kContextModifiers);
    check(mods != 0, "the modifier-property read is in the builder", "");
    if (mods) {
        *(uint8_t*)(mods + L::kContextModifiersDisp) += 8;
        const pr::Views other = pr::locate(img.c);
        check(!other.formula(), "a context from another field is refused", "%s", other.formula_why);
    }

    // The builder writing past the room a context has here, on either path.
    for (const char* end_shape : {L::kContextEnd, L::kContextEndNone}) {
        img.duplicate();
        const uintptr_t end = mem::find_in(img.in_copy(v.build_context), bn, end_shape);
        check(end != 0, "the builder's last stores end its context", "");
        if (!end) continue;
        *(uint8_t*)(end + L::kContextEndWide) += 0x10;
        *(uint8_t*)(end + L::kContextEndLast) += 0x10;
        const pr::Views longer = pr::locate(img.c);
        check(!longer.formula(), "a builder that writes 0x10 bytes more is refused", "%s", longer.formula_why);
    }

    // The refresh no longer marking itself done: our view would be rebuilt
    // under us, so it isn't used.
    img.duplicate();
    const uintptr_t call = mem::find_in(v.evaluate, mem::function_size(img.m, v.evaluate), L::kRefreshCall);
    const uintptr_t refresh = call ? mem::rip(call + 2, 1, 5) : 0;
    const uintptr_t done_at = refresh ? mem::find_in(refresh, mem::function_size(img.m, refresh), L::kRefreshDone) : 0;
    const uintptr_t done = done_at ? img.in_copy(done_at) : 0;
    check(done != 0, "the refresh sets its done flag", "");
    if (done) {
        *(uint8_t*)(done + 2) = 0x3B;   // mov byte [rdi+3Bh],1
        const pr::Views redone = pr::locate(img.c);
        check(!redone.formula(), "a refresh that marks another byte is refused", "%s", redone.formula_why);
    }
}

GK_TEST(99, "ability values with no entity: the stat cache's counters found in the installed client.dll") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const pr::Views v = pr::locate(img.m);
    if (!v) { check(false, "the views first", "%s", v.why); return; }
    check(v.no_cache > 0 && v.stat_count > 0, "the counters and how many stats", "%s", v.formula_why);
    if (!v.no_cache) return;
    printf("        counters +0x%X, %d stats\n", v.no_cache, v.stat_count);
    // ETechCooldown is stat 32 (EStatsType): the calculator keeps more than that.
    check(v.stat_count > 32 && v.stat_count >= pr::kStatCountMin && v.stat_count <= pr::kStatCountMax,
          "room for ETechCooldown and the rest", "%d", v.stat_count);
    check(v.no_cache > (int)gk::game::fields::entity::modifier_prop, "an offset inside the modifier property, not the pawn", "");
}

GK_TEST(99, "ability values with no entity: a stat cache of another shape refuses the formula") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const pr::Views v = pr::locate(img.m);
    if (!v.formula()) { check(false, "found first", "%s", v.formula_why); return; }

    // Walk to the worker the way locate does.
    const uintptr_t stat_call = mem::find_in(v.with_upgrades, mem::function_size(img.m, v.with_upgrades), L::kStatCall);
    const uintptr_t stat = stat_call ? mem::rip(stat_call + L::kStatCallAt, 1, 5) : 0;
    const uintptr_t jump = stat ? mem::find_in(stat, mem::function_size(img.m, stat), pr::kStatWorkerJump) : 0;
    const uintptr_t worker = jump ? mem::rip(jump + pr::kStatWorkerJumpAt, 1, 5) : 0;
    const size_t wn = worker ? mem::function_size(img.m, worker) : 0;
    check(wn > 0, "the stat calculator hands over to a worker", "");
    if (!wn) return;

    // The store's gate reading another array: the counters aren't known.
    img.duplicate();
    const uintptr_t gate = mem::find_in(img.in_copy(worker), wn, pr::kNoCacheGate);
    check(gate != 0, "the store's gate is in the worker", "");
    if (gate) {
        *(int32_t*)(gate + pr::kNoCacheGateDisp) += 0x10;
        const pr::Views other = pr::locate(img.c);
        check((bool)other && !other.formula(), "another gate: the formula refused, the views kept", "%s",
              other.formula_why);
    }

    // The lookup reading its counters from somewhere else.
    img.duplicate();
    const uintptr_t call = mem::find_in(worker, wn, pr::kCacheLookupCall);
    const uintptr_t lookup = call ? mem::rip(call + pr::kCacheLookupCallAt, 1, 5) : 0;
    const size_t ln = lookup ? mem::function_size(img.m, lookup) : 0;
    const uintptr_t base = ln ? mem::find_in(img.in_copy(lookup), ln, pr::kCacheLookupBase) : 0;
    check(base != 0, "the lookup adds the counters' offset", "");
    if (base) {
        *(int32_t*)(base + 3) += 0x20;
        const pr::Views other = pr::locate(img.c);
        check(!other.formula(), "a lookup of another array: the formula refused", "%s", other.formula_why);
    }

    // The worker gone from the calculator's tail: nothing to check against.
    img.duplicate();
    const uintptr_t j = mem::find_in(img.in_copy(stat), mem::function_size(img.m, stat), pr::kStatWorkerJump);
    if (j) {
        *(uint8_t*)(j + pr::kStatWorkerJumpAt) = 0xCC;
        const pr::Views other = pr::locate(img.c);
        check(!other.formula(), "no worker: the formula refused", "%s", other.formula_why);
    }
}

GK_TEST(99, "ability values with no entity: the stat cache held off and put back") {
    // A modifier property as the game lays the counters out: one int16 per
    // stat. One counter is already up (the game's own), one is not.
    constexpr int kAt = 0x100, kCount = 108;
    static uint8_t mods[0x1000]{};
    int16_t* c = (int16_t*)(mods + kAt);
    c[5] = 2;
    const uintptr_t m = (uintptr_t)mods;
    check(pr::stat_cache_hold(m, kAt, kCount, +1), "held", "");
    bool all = true;
    for (int i = 0; i < kCount; ++i) all = all && c[i] == (i == 5 ? 3 : 1);
    check(all, "every counter one up: no stat read from or stored in the cache", "");
    check(*(int16_t*)(mods + kAt - 2) == 0 && c[kCount] == 0, "nothing outside them touched", "");
    check(pr::stat_cache_hold(m, kAt, kCount, -1), "released", "");
    all = true;
    for (int i = 0; i < kCount; ++i) all = all && c[i] == (i == 5 ? 2 : 0);
    check(all, "each back where it was, the game's own count kept", "");
    check(!pr::stat_cache_hold(0, kAt, kCount, +1), "no modifier property: refused", "");
    check(!pr::stat_cache_hold(m, 0, kCount, +1) && !pr::stat_cache_hold(m, kAt, 4, +1) &&
              !pr::stat_cache_hold(m, kAt, kCount, 2),
          "no offset, too few stats, a step other than one: refused", "");
    check(c[0] == 0 && c[5] == 2, "and left alone", "");
}

GK_TEST(99, "ability values with no entity: what the cache hid, in the game's numbers") {
    // Rapid Recharge's reduction for charged abilities (its VData applies it
    // only to an ability with charges): the share the formula's Assassinate
    // cooldown missed while the evaluator's had it.
    const gk::game::items::Item* rr = gk::game::items::by_name("upgrade_rapid_recharge");
    float charged = 0, between = 0;
    check(rr && gk::game::items::property(*rr, "CooldownReductionOnChargedAbilities", charged) &&
              gk::game::items::property(*rr, "CooldownBetweenChargeReduction", between),
          "Rapid Recharge's two cooldown numbers", "");
    check(charged == 14 && between == 30, "14% on charged abilities, 30% between charges", "%g, %g", charged, between);
    // Assassinate: 55 s, -15 s at tier 1, two charges, 2.5 s between them.
    // The evaluator gave 34.4 s and 1.75 s with the item; the formula 40 s and 1.75 s.
    const float cooldown = (55.f - 15.f) * (1 - charged / 100);
    check(std::fabs(cooldown - 34.4f) < 1e-3f, "(55 - 15) x (1 - 14%) is the evaluator's 34.4", "%g", cooldown);
    check(std::fabs(2.5f * (1 - between / 100) - 1.75f) < 1e-4f, "the charge time the two agreed on", "");
}

GK_TEST(99, "ability values with no entity: ids and upgrade bits") {
    // The id a live capture saw in the stat calculator's context while Ivy
    // held her gun: the token of that VData name.
    check(pr::ability_id("citadel_weapon_tengu_set") == 1961353863u, "a VData name's id is its string token", "%u",
          pr::ability_id("citadel_weapon_tengu_set"));
    check(pr::ability_id("Citadel_Weapon_Tengu_Set") == 1961353863u, "case doesn't matter", "");
    check(pr::ability_id("citadel_ability_self_vacuum") == 249410288u, "Singularity", "%u",
          pr::ability_id("citadel_ability_self_vacuum"));
    check(pr::ability_id("") != 0 && pr::ability_id(nullptr) == 0, "empty and null", "");

    // A controller as the game lays it out: the vector of upgrade states in
    // its player data, each entry's id and upgrade info.
    namespace f = gk::game::fields;
    static uint8_t controller[0x1000]{};
    static uint8_t entries[3 * 0x38]{};
    const uintptr_t vec = (uintptr_t)controller + f::controller::player_data + f::player_data::ability_upgrades;
    const int count = 3;
    const uintptr_t data = (uintptr_t)entries;
    std::memcpy((void*)vec, &count, 4);
    std::memcpy((void*)(vec + 8), &data, 8);
    const uint32_t ids[3] = {11, 249410288u, 33};
    const uint32_t infos[3] = {0x00010000, 0x00070002, 0x00030001};
    for (int i = 0; i < 3; ++i) {
        std::memcpy(entries + i * 0x38 + f::upgrade_state::item_id, &ids[i], 4);
        std::memcpy(entries + i * 0x38 + f::upgrade_state::info, &infos[i], 4);
    }
    bool listed = false;
    check(pr::upgrade_info((uintptr_t)controller, 249410288u, &listed) == 0x00070002 && listed,
          "the entry for that id: its info, bits in the high 16", "");
    check(pr::upgrade_info((uintptr_t)controller, 12345, &listed) == 0x00010000 && !listed,
          "not listed: bits 1, no upgrades, as the game takes it", "");
    check(pr::upgrade_info(0, 249410288u) == 0x00010000, "no controller: the same", "");

    // Tiers, by the client's EAbilityUpgradeBits: TRAINED 1, TIER_1..3 2, 4, 8.
    check(pr::tiers_of(0) == 0 && pr::tiers_of(1) == 0, "not trained, or trained with none bought: 0", "");
    check(pr::tiers_of(3) == 1 && pr::tiers_of(7) == 2 && pr::tiers_of(15) == 3, "one, two, all three (FULLY_UPGRADED 15)", "");
    check(pr::tiers_of(0x8001) == 0 && pr::tiers_of(1 | 16) == 0, "bits past the tiers don't count", "");
    check(pr::upgrade_tiers((uintptr_t)controller, 249410288u) == 2, "bits 7 listed: two tiers", "%d",
          pr::upgrade_tiers((uintptr_t)controller, 249410288u));
    check(pr::upgrade_tiers((uintptr_t)controller, 33) == 1, "bits 3: one", "");
    check(pr::upgrade_tiers((uintptr_t)controller, 12345) == 0, "not listed: none bought", "");
    check(pr::upgrade_tiers(0, 249410288u) == -1, "no controller: unknown, not 0", "");
    const int none = 0;
    std::memcpy((void*)vec, &none, 4);
    check(pr::upgrade_tiers((uintptr_t)controller, 249410288u) == 0, "an empty vector: none bought", "");
    const int junk = -5;
    std::memcpy((void*)vec, &junk, 4);
    check(pr::upgrade_tiers((uintptr_t)controller, 249410288u) == -1, "a count that can't be: unknown", "");
    std::memcpy((void*)vec, &count, 4);
    check(pr::source_name(pr::Source::Formula) == std::string("formula"), "the formula's figure says so", "");
}

GK_TEST(99, "scan helpers: every match, and a match inside a range") {
    static const uint8_t code[] = {0x90, 0x48, 0x8D, 0x51, 0x30, 0x90, 0x48, 0x8D, 0x51, 0x30, 0xC3};
    const mem::Module m{(uintptr_t)code, sizeof code};
    uintptr_t hits[4];
    check(mem::scan_all(m, "48 8D 51 30", hits, 4) == 2 && hits[0] == m.base + 1 && hits[1] == m.base + 6,
          "both matches, in order", "");
    check(mem::scan_all(m, "48 8D 51 30", hits, 1) == 2, "the count goes past max", "");
    check(mem::find_in(m.base + 2, sizeof code - 2, "48 8D 51 30") == m.base + 6, "a range starts where it says", "");
    check(mem::find_in(m.base, 5, "48 8D 51 30") == m.base + 1, "a match that ends at the range's end", "");
    check(mem::find_in(m.base, 4, "48 8D 51 30") == 0, "one that runs past it isn't", "");
    check(pr::source_name(pr::Source::Client) == std::string("client"), "the client's figure says so", "");
}
