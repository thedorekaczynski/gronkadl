// game/modifier_values: GetAllDamageMultiplier and the sum the client reads
// ALL_DAMAGE_TAKEN_REDUCTION with, found by shape in the installed
// client.dll and refused when the shape is broken; what a reduction's sum
// leaves of a hit.
#include "core/mem.h"
#include "game/enums.h"
#include "game/fields.h"
#include "game/layout.h"
#include "game/modifier_values.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace mv = gk::game::modifier_values;
namespace L = gk::game::layout;

namespace {
bool about(float a, float b) { return std::fabs(a - b) <= 1e-4f; }

// The two values' numbers in the image's enum.
bool numbers(const Image& img, int& multiplier, int& reduction) {
    const game::enums::Table t = game::enums::read(img.m, mv::all_damage_multiplier.prefix());
    const game::enums::Entry* m = t.ok ? t.find(mv::all_damage_multiplier.name()) : nullptr;
    const game::enums::Entry* r = t.ok ? t.find(mv::all_damage_taken_reduction.name()) : nullptr;
    if (!m || !r) return false;
    multiplier = (int)m->value;
    reduction = (int)r->value;
    return true;
}

// The one read of the reduction in an image, by its shape.
uintptr_t taken_site(mem::Module m) {
    uintptr_t hits[4];
    return mem::scan_all(m, L::kTakenReductionSig, hits, 4) == 1 ? hits[0] : 0;
}

void put32(uintptr_t at, uint32_t v) { std::memcpy((void*)at, &v, sizeof v); }

// The schema's offsets as the code knows them (tools/schema.py --check
// holds them to the installed schema).
mv::Offsets offsets() {
    namespace f = game::fields;
    mv::Offsets o;
    o.predicted_owner = (int)f::modifier_prop::predicted_owner;
    o.attacker = (int)f::damage_info::attacker;
    o.ability = (int)f::damage_info::ability;
    o.damage = (int)f::damage_info::damage;
    o.identity = (int)f::identity::entity;
    return o;
}
mv::Found find_in_image(mem::Module m, int mul, int red) { return mv::locate(m, mul, red, offsets()); }

// Every match of `shape` in the function at `fn` of `m`, as found in `in`
// (the image or its copy).
int every(mem::Module m, uintptr_t fn, uintptr_t in, const char* shape, uintptr_t (&out)[8]) {
    const size_t n = mem::function_size(m, fn);
    int count = 0;
    for (uintptr_t at = in; n && count < 8;) {
        const uintptr_t hit = mem::find_in(at, in + n - at, shape);
        if (!hit) break;
        out[count++] = hit;
        at = hit + 1;
    }
    return count;
}
} // namespace

GK_TEST(99, "modifier values: found in the installed client.dll") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    int mul = 0, red = 0;
    const bool named = numbers(img, mul, red);
    check(named, "the enum names ALL_DAMAGE_MULTIPLIER and ALL_DAMAGE_TAKEN_REDUCTION", "%d, %d", mul, red);
    check(mul == mv::all_damage_multiplier.checked() && red == mv::all_damage_taken_reduction.checked(),
          "both as checked", "%d (checked %lld), %d (checked %lld)", mul,
          (long long)mv::all_damage_multiplier.checked(), red, (long long)mv::all_damage_taken_reduction.checked());
    const mv::Found f = find_in_image(img.m, mul, red);
    check((bool)f, "GetAllDamageMultiplier and the reduction's sum", "%s", f.why);
    if (!f) return;
    printf("        %s\n", f.why);
    check(f.multiplier != f.sum, "two different functions", "");
    check(mem::function_size(img.m, f.multiplier) > 0 && mem::function_size(img.m, f.sum) > 0,
          "each with an unwind entry", "");
    check(f.divisor == 100, "every provider's value is a percent", "%g", f.divisor);
    check(f.params > 0 && f.params < L::kContextSize, "the context's modifier part is inside the stat context",
          "+0x%X", f.params);
    check(f.holder && !mem::is_code(img.m, f.holder), "the predicted owner's filter: its table's holder is data",
          "client+0x%llX, bits at +0x%X", (unsigned long long)(f.holder - img.m.base), f.table);
    check(f.filler && f.filler != f.multiplier && f.filler != f.sum && mem::function_size(img.m, f.filler) > 0,
          "the filler of a hit's modifier part, a function of its own", "client+0x%llX",
          (unsigned long long)(f.filler - img.m.base));
    const auto inside = [&](int s) { return s > 0 && s % 4 == 0 && f.params + s + 4 <= L::kContextSize; };
    check(inside(f.ability) && inside(f.target) && inside(f.damage) && f.ability != f.target &&
              f.ability != f.damage && f.target != f.damage,
          "the ability, the unit hit and the damage each in a slot of their own inside the part",
          "+0x%X, +0x%X, +0x%X", f.ability, f.target, f.damage);
}

GK_TEST(99, "modifier values: a broken shape is refused") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    int mul = 0, red = 0;
    if (!numbers(img, mul, red)) { check(false, "the enum first", ""); return; }
    const mv::Found f = find_in_image(img.m, mul, red);
    if (!f) { check(false, "found first", "%s", f.why); return; }

    // The enum renumbered with no code summing the new number.
    const mv::Found renumbered = find_in_image(img.m, mul + 1, red);
    check(!renumbered, "a multiplier number nothing of its shape sums is refused", "%s", renumbered.why);
    const mv::Found other = find_in_image(img.m, mul, red + 1);
    check(!other, "a reduction number its read doesn't sum is refused", "%s", other.why);
    // m_bPredictedOwner moved in the schema while the code tests the old one.
    mv::Offsets o = offsets();
    o.predicted_owner += 1;
    const mv::Found owner_moved = mv::locate(img.m, mul, red, o);
    check(!owner_moved, "a filter on another field than m_bPredictedOwner is refused", "%s", owner_moved.why);
    // The damage info's fields moved while the filler reads the old ones.
    o = offsets();
    o.ability += 4;
    const mv::Found ability_moved = mv::locate(img.m, mul, red, o);
    check(!ability_moved, "a filler that reads another field than m_hAbility is refused", "%s", ability_moved.why);
    o = offsets();
    o.damage += 4;
    const mv::Found damage_moved = mv::locate(img.m, mul, red, o);
    check(!damage_moved, "a filler that reads another field than m_flDamage is refused", "%s", damage_moved.why);

    // The filler putting the ability where it puts the damage.
    img.duplicate();
    uintptr_t at8[8];
    if (every(img.m, f.filler, img.in_copy(f.filler), L::kFillAbility, at8) == 1) {
        *(uint8_t*)(at8[0] + L::kFillAbilitySlot) = (uint8_t)f.damage;
        const mv::Found shared = find_in_image(img.c, mul, red);
        check(!shared, "two parts of a hit in one slot are refused", "%s", shared.why);
    } else check(false, "the filler stores the ability's handle once", "");

    // The reduction's read giving its answer more room than the sum's 0x20
    // bytes, or the sum writing its answer otherwise.
    img.duplicate();
    if (const uintptr_t t = taken_site(img.c)) {
        *(uint8_t*)(t + L::kTakenParams) += 0x10;
        const mv::Found roomier = find_in_image(img.c, mul, red);
        check(!roomier, "an answer with other room than 0x20 bytes is refused", "%s", roomier.why);
    } else check(false, "the reduction's read is in the copy", "");
    img.duplicate();
    const int stores = every(img.m, f.sum, img.in_copy(f.sum), L::kSumAnswerStores, at8);
    check(stores > 0, "the sum writes its answer as two aligned 16-byte stores", "%d", stores);
    if (stores > 0) {
        for (int i = 0; i < stores; ++i) *(uint8_t*)(at8[i] + 10) = 0x20;   // movaps [r12+20h],xmm1
        const mv::Found wider = find_in_image(img.c, mul, red);
        check(!wider, "a sum writing its answer otherwise is refused", "%s", wider.why);
    }

    // The read no longer filling its part from a damage info just before.
    img.duplicate();
    if (const uintptr_t t = taken_site(img.c)) {
        const uintptr_t from = t - L::kFillWindow;
        const uintptr_t call = mem::find_in(from, L::kFillWindow, L::kFillCall);
        check(call != 0, "the filler is called just before the read", "");
        if (call) {
            *(uint8_t*)(call + L::kFillCallParams) += 8;
            const mv::Found unfilled = find_in_image(img.c, mul, red);
            check(!unfilled, "a part filled elsewhere than the one the sum gets is refused", "%s", unfilled.why);
        }
    }

    // GetAllDamageMultiplier summing another value.
    img.duplicate();
    const uintptr_t at = img.in_copy(f.multiplier) + L::kMultiplierAt;
    put32(at + L::kMultiplierBucket, (uint32_t)mul + 1);
    const mv::Found bucket = find_in_image(img.c, mul, red);
    check(!bucket, "a multiplier summing another value is refused", "%s", bucket.why);

    // Its default for no answer starting at 2.0 instead of 1.0.
    img.duplicate();
    const uintptr_t fn = img.in_copy(f.multiplier);
    const uintptr_t lazy = mem::find_in(fn, mem::function_size(img.m, f.multiplier), L::kLazyOne);
    check(lazy != 0, "the multiplier sets its default lazily", "");
    if (lazy) {
        put32(lazy + 6, 0x40000000);   // 2.0
        const mv::Found two = find_in_image(img.c, mul, red);
        check(!two, "a default other than 1.0 is refused", "%s", two.why);
    }

    // The sum it calls no longer checking the cache key.
    img.duplicate();
    const uintptr_t call = img.in_copy(f.multiplier) + L::kMultiplierAt + L::kMultiplierCall;
    const uintptr_t sum = mem::rip(call, 1, 5);
    const size_t sum_n = mem::function_size(img.c, sum);
    const uintptr_t key = sum_n ? mem::find_in(sum, sum_n, L::kSumCacheKey) : 0;
    check(key != 0, "the multiplier's sum checks the cache key", "");
    if (key) {
        *(uint8_t*)(key + 2) ^= 0xFF;
        const mv::Found keyless = find_in_image(img.c, mul, red);
        check(!keyless, "a call to something that isn't a modifier value sum is refused", "%s", keyless.why);
    }

    // The sum's predicted owner filter: its bit test skipping elsewhere than
    // its owner test, or gone.
    img.duplicate();
    const uintptr_t filter = sum_n ? mem::find_in(sum, sum_n, L::kPredictedFilter) : 0;
    check(filter != 0, "the multiplier's sum filters for a predicted owner", "");
    if (filter) {
        *(uint8_t*)(filter + L::kFilterBitSkip) += 2;
        const mv::Found skips = find_in_image(img.c, mul, red);
        check(!skips, "a bit test that skips elsewhere is refused", "%s", skips.why);
        *(uint8_t*)(filter + L::kFilterBitSkip) -= 2;
        *(uint8_t*)(filter + 9) = 0x90;   // mov rdx,r15 no more
        const mv::Found gone = find_in_image(img.c, mul, red);
        check(!gone, "a sum without the known filter is refused", "%s", gone.why);
    }

    // The reduction's read summing another value, taking another constant
    // than 2 for 2 - x, or going to another default.
    img.duplicate();
    uintptr_t t = taken_site(img.c);
    check(t != 0, "the reduction's read is in the copy", "");
    if (t) {
        put32(t + L::kTakenBucket, (uint32_t)red + 1);
        const mv::Found moved = find_in_image(img.c, mul, red);
        check(!moved, "a reduction read of another value is refused", "%s", moved.why);
    }
    img.duplicate();
    t = taken_site(img.c);
    if (t) {
        const float three = 3;
        std::memcpy((void*)mem::rip(t + L::kTakenTwo, 4, 8), &three, sizeof three);
        const mv::Found minus = find_in_image(img.c, mul, red);
        check(!minus, "3 - x instead of 2 - x is refused", "%s", minus.why);
    }
    img.duplicate();
    t = taken_site(img.c);
    if (t) {
        *(uint8_t*)(t + L::kTakenSkip) += 1;
        const mv::Found skip_to = find_in_image(img.c, mul, red);
        check(!skip_to, "no answer going anywhere but the default is refused", "%s", skip_to.why);
    }
}

GK_SIM_TEST(99, "modifier values: what a damage taken reduction leaves of a hit") {
    check(mv::left_after(0, 0) == 1 && mv::left_after(0, 1.7f) == 1, "no answer: the hit stays whole");
    check(about(mv::left_after(2, 1.65f), .35f), "Long Winter's Nap's 65: 0.35 left", "%.4f", mv::left_after(2, 1.65f));
    check(about(mv::left_after(2, 1.15f), .85f), "Standard Bearer's 15: 0.85 left", "%.4f", mv::left_after(2, 1.15f));
    check(about(mv::left_after(2, 2 - .35f * .85f), .2975f), "both: 0.2975 left", "%.4f",
          mv::left_after(2, 2 - .35f * .85f));
    check(mv::left_after(2, 1) == 1, "a sum of 1: nothing taken off");
    check(about(mv::left_after(2, .9f), 1.1f), "a sum under 1 adds to the hit, as 2 - x does", "%.4f",
          mv::left_after(2, .9f));
    check(mv::left_after(2, 2.5f) == 0, "never below nothing");
    check(mv::left_after(1, 1.5f) < 0 && mv::left_after(2, NAN) < 0 && mv::left_after(2, INFINITY) < 0,
          "an answer that isn't a finite float: unknown");
}

GK_SIM_TEST(99, "modifier values: the prediction filter says filtered, counted or unreadable") {
    // A modifier property with m_bPredictedOwner at +0x10; the filter's bits
    // 0x20 bytes into what the holder points to.
    alignas(8) uint8_t mods[0x20]{};
    alignas(8) uint32_t bits[4]{};
    uintptr_t points = (uintptr_t)bits - 0x20;
    const uintptr_t holder = (uintptr_t)&points;
    const auto run = [&](int value) { return mv::filter_of((uintptr_t)mods, value, 0x10, holder, 0x20); };
    bits[0] = 1u << 25;
    bits[1] = 1u << (44 - 32);
    check(run(25) == mv::Read::Ok && run(44) == mv::Read::Ok, "not a predicted owner: every provider counts");
    mods[0x10] = 1;
    check(run(25) == mv::Read::Filtered && run(44) == mv::Read::Filtered && run(24) == mv::Read::Ok,
          "a predicted owner: only the flagged numbers are filtered");
    points = 0;
    check(run(25) == mv::Read::Unreadable, "a table that can't be read is unreadable, not filtered");
    check(mv::filter_of(0, 25, 0x10, holder, 0x20) == mv::Read::Unreadable &&
              mv::filter_of(8, 25, 0x10, holder, 0x20) == mv::Read::Unreadable,
          "a flag that can't be read is unreadable, not filtered");
}
