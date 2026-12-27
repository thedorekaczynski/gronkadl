// Enum values by name (game/enums), over the installed client.dll mapped as
// data, and the modifier state masks they index (game/modifiers).
//
// The first case is the check that keeps game/states.h honest: every value
// declared there must be the installed client's. When a game update
// renumbers one, this fails until the number is updated (the game itself
// would use the new one anyway: game/enums.cpp reads it).
#include "game/enums.h"
#include "game/modifiers.h"
#include "game/states.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace enums = gk::game::enums;
namespace modifiers = gk::game::modifiers;
namespace states = gk::game::states;

GK_TEST(86, "enums: every declared value is the installed client's") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const enums::Table t = enums::read(img.m, states::kPrefix);
    check(t.ok, "the MODIFIER_STATE_ records are found", "%s", t.why);
    if (!t.ok) return;
    const enums::Entry* count = t.find("COUNT");
    check(count && (int64_t)t.entries.size() >= count->value, "one record per state, COUNT included", "%zu records, COUNT %lld",
          t.entries.size(), count ? (long long)count->value : -1ll);
    // The records run 0, 1, 2... up to COUNT: a sign they're the enum's own.
    int in_order = 0;
    for (size_t i = 0; i < t.entries.size(); ++i) in_order += t.entries[i].value == (int64_t)i;
    check(count && in_order >= count->value, "and they run in order from 0", "%d of %lld", in_order,
          count ? (long long)count->value : -1ll);
    int declared = 0, wrong = 0;
    for (const enums::Value* v = enums::Value::first(); v; v = v->next()) {
        if (strcmp(v->prefix(), states::kPrefix)) continue;
        ++declared;
        const enums::Entry* e = t.find(v->name());
        if (!e || e->value != v->checked()) {
            ++wrong;
            printf("        %s%s: declared %lld, the client has %s%lld\n", v->prefix(), v->name(),
                   (long long)v->checked(), e ? "" : "none ", e ? (long long)e->value : 0ll);
        }
    }
    check(declared > 10 && wrong == 0, "game/states.h matches it", "%d declared, %d wrong", declared, wrong);
}

// The other enums the game layer names (the ability slots, game/abilities):
// each prefix's records read from the installed client, every declared
// value checked against them.
GK_TEST(86, "enums: the other declared values are the installed client's") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    constexpr int kPrefixes = 32;
    const char* seen[kPrefixes] = {};
    int prefixes = 0, unchecked = 0;
    for (const enums::Value* v = enums::Value::first(); v; v = v->next()) {
        if (!strcmp(v->prefix(), states::kPrefix)) continue;
        bool done = false;
        for (int i = 0; i < prefixes; ++i) done |= !strcmp(seen[i], v->prefix());
        if (done) continue;
        if (prefixes == kPrefixes) {
            ++unchecked;
            continue;
        }
        seen[prefixes++] = v->prefix();
        const enums::Table t = enums::read(img.m, v->prefix());
        check(t.ok, "its records are found", "%s: %s", v->prefix(), t.why);
        if (!t.ok) continue;
        int declared = 0, wrong = 0;
        for (const enums::Value* u = enums::Value::first(); u; u = u->next()) {
            if (strcmp(u->prefix(), v->prefix())) continue;
            ++declared;
            const enums::Entry* e = t.find(u->name());
            if (!e || e->value != u->checked()) {
                ++wrong;
                printf("        %s%s: declared %lld, the client has %s%lld\n", u->prefix(), u->name(),
                       (long long)u->checked(), e ? "" : "none ", e ? (long long)e->value : 0ll);
            }
        }
        check(wrong == 0, "every declared value matches", "%s: %d declared, %d wrong", v->prefix(), declared, wrong);
    }
    check(prefixes > 0, "there are some to check", "%d prefixes", prefixes);
    check(unchecked == 0, "and every prefix is checked", "%d values past the first %d prefixes", unchecked, kPrefixes);
}

GK_TEST(86, "enums: a broken record is missing, not misread") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const enums::Table real = enums::read(img.m, states::kPrefix);
    if (!real.ok) { check(false, "the records are found to start from", "%s", real.why); return; }
    // Find SCOPED's record in a copy, then break the run just after it by
    // pointing the next record's name elsewhere: the longer half wins, and a
    // name only in the shorter half reads as absent.
    img.duplicate();
    const uint64_t pref = ((const IMAGE_NT_HEADERS64*)(img.c.base + ((const IMAGE_DOS_HEADER*)img.c.base)->e_lfanew))
                              ->OptionalHeader.ImageBase;
    uintptr_t scoped_record = 0;
    for (size_t off = 0; off + 16 <= img.copy.size() && !scoped_record; off += 8) {
        uint64_t q;
        memcpy(&q, img.copy.data() + off, 8);
        if (q < pref || q - pref >= img.m.size) continue;
        int64_t value;
        memcpy(&value, img.copy.data() + off + 8, 8);
        const char* s = (const char*)img.copy.data() + (q - pref);
        if (value == states::scoped.checked() && !strcmp(s, "MODIFIER_STATE_SCOPED")) scoped_record = off;
    }
    check(scoped_record != 0, "SCOPED's record is in the copy");
    if (!scoped_record) return;
    // Renumber SCOPED, then cut the run ten records below it (state 117):
    // the 240-odd records above the cut are the longer half, so SCOPED stays
    // in the table and SILENCED (17) falls out of it.
    int64_t renumbered = 999;
    memcpy(img.copy.data() + scoped_record + 8, &renumbered, 8);
    memset(img.copy.data() + scoped_record - 0x20 * 10, 0, 8);
    const enums::Table t = enums::read(img.c, states::kPrefix);
    check(t.ok, "the longer half is still read as the table", "%s", t.why);
    const enums::Entry* s = t.find("SCOPED");
    check(s && s->value == 999, "a renumbered value reads as its new number", "%lld", s ? (long long)s->value : -1ll);
    check(!t.find("SILENCED"), "a name below the cut is absent, not guessed");
}

GK_TEST(86, "modifiers: a state is on in either mask, and unknown is never on") {
    modifiers::States s;
    check(!s.known() && !s.has(17), "unread: unknown, and has() is false");
    s.words = 12;
    s.bits[17 / 32] |= 1u << (17 % 32);
    s.bits[355 / 32] |= 1u << (355 % 32);
    check(s.has(17) && !s.has(18), "bit 17 is on, 18 off");
    check(s.has(355), "a state past 352 is seen (a fixed 11 words would miss it)");
    check(!s.has(383 + 1) && !s.has(-1), "out of range is off");
    s.words = 11;
    check(!s.has(355), "and a mask read short doesn't claim it");
}

GK_TEST(86, "modifiers: the mask is as long as the enum, within its room") {
    // The checked values: COUNT 360 -> 12 words; the predicted mask starts
    // 0x60 bytes (24 words) after the enabled one.
    check(modifiers::words() == 12, "360 states take 12 words", "%d", modifiers::words());
}
