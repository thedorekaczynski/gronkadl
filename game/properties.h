// game/properties.h - an ability's numbers (Damage, AbilityCastDelay, Radius,
// MoveSpeedMax) by the names its VData gives them.
//
// Every value says where it came from:
//   Live:   the game's own evaluator, on an ability your hero holds: spirit
//           power, items, upgrades and buffs in, as the game uses it.
//   Client: the same evaluator on another hero's ability. It counts what the
//           client knows of that hero; whether their items reach the client
//           is unproven, so a caller shows it as the client's figure.
//   Base:   the VData's text, before any of them.
//   Formula: another player's ability with no entity on the client (the
//           client is sent every player's ultimate state, not their ability
//           entities): the game's own GetValueWithUpgrades on a view of our
//           own, with that player's networked upgrade bits and the stats the
//           game's stat calculator gives for their pawn and that ability
//           (its cache held off: "the stat cache" below). As with Client,
//           whether their items reach the client is unproven.
//
// The evaluator reads a property view: each ability class keeps one per
// property its own code reads (built in its constructor, listed in one array
// in client.dll), so a property its code never reads has no view and answers
// Base. Found by shape at load (game/layout.h, "property views"); every
// lookup checks the view is still in the array before the call.
#pragma once
#include "core/mem.h"
#include <cstdint>

namespace gk::game::properties {

enum class Source : uint8_t { None, Live, Client, Base, Formula };
const char* source_name(Source s);   // "live", "client", "base", "formula", "none"

struct Value {
    float v = 0;
    Source source = Source::None;
    bool live() const { return source == Source::Live; }
    explicit operator bool() const { return source != Source::None; }
};

// `ability`'s property `name` now: the evaluator's answer when the ability
// has a view by that name, else the VData's Base. Game thread.
Value get(uintptr_t ability, const char* name);

// The VData's text value, before spirit power, items and upgrades. Distances
// are in units ("8m" is 8 x 39.37).
bool base(uintptr_t ability, const char* name, float& out);

// "0.2" -> 0.2; "8m" -> 314.96 (metres to units); "1.5x" and other suffixes
// refused. Pure.
bool parse(const char* text, float& out);

constexpr float kUnitsPerMetre = 39.37f;

// ---- the views, found by shape ----

struct Views {
    uintptr_t init = 0;       // the view initializer
    uintptr_t evaluate = 0;   // float (view, context)
    uintptr_t remove = 0;     // takes a view out of the array
    uintptr_t array = 0;      // CUtlVector<view*>
    char why[192] = "";
    explicit operator bool() const { return evaluate && array; }
    // The formula, for abilities with no entity: found from the evaluator
    // and its refresh (game/layout.h, "a value with no ability entity").
    uintptr_t with_upgrades = 0;   // float (view, upgrade info, apply stats, context)
    uintptr_t build_context = 0;   // void* (out, pawn, ability id)
    uintptr_t by_id = 0;           // VData* (category, id)
    int category = 0;              // abilities' VData category
    // The stat cache's per-stat "don't cache" counters (int16 each, in the
    // modifier property), held up around each formula call: see "the stat
    // cache" below.
    int no_cache = 0;              // their offset in the modifier property
    int stat_count = 0;            // how many stats the cache keeps
    char formula_why[192] = "";
    bool formula() const { return with_upgrades && build_context && by_id && no_cache && stat_count; }
    // The stat calculator GetValueWithUpgrades asks (game/layout.h, "a
    // hero's stat"); needs the context builder too.
    uintptr_t stat = 0;            // float (stat, context)
    char stat_why[192] = "";
};
// The search itself, over any image (the tests run it on the installed
// client.dll mapped as data).
Views locate(mem::Module image);

// Worker, once client.dll is in: locate, then use it.
void find(mem::Module client);
bool searched();
const char* status();   // where they were found, or why not

// One view of an ability, for the Developer page. Game thread.
struct Entry {
    char name[48];
    Value value;
};
int list(uintptr_t ability, Entry* out, int max);
int view_count();       // views in the array now; -1 when not found. Game thread.

// ---- an ability with no entity: the game's formula ----

// The game's id for an ability: the string token of its VData name
// ("citadel_ability_self_vacuum"), MurmurHash2 of the lowercased name with
// the engine's seed. Pure.
uint32_t ability_id(const char* name);
// That player's upgrade info for the ability, as the game reads it from
// their controller's m_vecAbilityUpgradeState: the bits in the high 16. Not
// listed: bits 1 (no upgrades), as the game takes it. A memory read.
uint32_t upgrade_info(uintptr_t controller, uint32_t id, bool* listed = nullptr);
// The client's EAbilityUpgradeBits: TRAINED 1, then a bit for each tier
// bought, TIER_1 2, TIER_2 4, TIER_3 8 (FULLY_UPGRADED is 15). How many
// tiers the bits hold, 0-3. Pure.
constexpr int tiers_of(uint32_t bits) { return (int)((bits >> 1) & 1) + (int)((bits >> 2) & 1) + (int)((bits >> 3) & 1); }
// How many tiers that player bought for the ability, 0-3; -1 when their
// upgrade state couldn't be read. A memory read.
int upgrade_tiers(uintptr_t controller, uint32_t id);
// The ability's VData by id: the game's own lookup. Game thread.
uintptr_t vdata_by_id(uint32_t id);
bool formula_ready();          // found, and not refused
const char* formula_status();  // where, or why not
// `name` of ability `id` as `pawn` (whose controller is `controller`) would
// have it: Formula, or the VData's Base when the formula can't answer. Game
// thread.
Value formula(uintptr_t pawn, uintptr_t controller, uint32_t id, const char* name);
// The VData's own number for `name` of ability `id`, from its text. Game
// thread.
bool base_by_id(uint32_t id, const char* name, float& out);

// ---- the stat cache ----
// The stat calculator caches each stat in the pawn's modifier property. A
// stat marked MStatValueCachePerAbility_IgnoreParams (ETechCooldown,
// EMaxChargesIncrease, EItemCooldown...) is kept per ability entity, in the
// entity; a context with no entity falls back to one slot per stat in the
// modifier property, and that slot is read back with no check of which
// ability it was computed for. A formula value would get the cooldown
// reduction last computed for any of that hero's abilities: Rapid Recharge's
// reduction for charged abilities (EApplyFilter_OnlyIfHasCharges) or an
// ultimate's own reduction, or neither.
//
// Each stat also has a counter there that, while not 0, makes the calculator
// skip its cache both ways: no read, no store. The formula raises every
// counter by one for its call and lowers it again, so each stat is computed
// for the context's own ability id, as the evaluator does with the entity's
// cache, and nothing is left behind. Found by shape from the stat calculator
// (game/properties.cpp, "the stat cache's shape").
//
// `delta` +1 or -1 to the `count` counters at `mods + offset`. False when
// they couldn't be read or written. Game thread (or a made-up modifier
// property in the tests).
bool stat_cache_hold(uintptr_t mods, int offset, int count, int delta);

// The shape: the stat calculator's tail jump to its worker; in the worker the
// store's gate (movzx eax,word [mods+stat*2+counters]; test ax,ax; jne; cmp
// [ctx+40h],al; jne; cmp qword [ctx+38h],0) and the copy of the per-stat
// stamps (movzx eax,word [mods+stat*2+stamps]; mov [r14+..+4],ax), which sit
// right after the counters, one int16 per stat; the cache lookup it calls
// (lea rcx,[rbp+x]; xorps xmm6,xmm6; call) reading the same counters from
// mods+counters-2 (add rsi,disp32; movzx eax,word [rsi+rdi*2+2]).
inline constexpr const char* kStatWorkerJump = "48 8B 91 ? ? ? ? 48 85 D2 74 ? 4D 8B C3 8B CB 5B E9";
inline constexpr int kStatWorkerJumpAt = 18;
inline constexpr const char* kNoCacheGate =
    "41 0F B7 84 ? ? ? ? ? 66 85 C0 0F 85 ? ? ? ? 38 46 40 0F 85 ? ? ? ? 48 83 7E 38 00";
inline constexpr int kNoCacheGateDisp = 5;
inline constexpr const char* kStatStamps = "0F B7 84 ? ? ? ? ? 66 41 89 44 ? 04";
inline constexpr int kStatStampsDisp = 4;
inline constexpr const char* kCacheLookupCall = "48 8D 4D ? 0F 57 F6 E8";
inline constexpr int kCacheLookupCallAt = 7;
inline constexpr const char* kCacheLookupBase = "48 81 C6 ? ? ? ?";
inline constexpr const char* kCacheLookupRead = "0F B7 44 ? 02 66 85 C0";
inline constexpr int kStatCountMin = 16, kStatCountMax = 512;

// ---- a hero's stats: the game's stat calculator ----

// What the game's movement code reads for a pawn: the stat calculator on a
// context built for the pawn with ability id 0, over the modifiers the client
// keeps for that hero (items and buffs, as far as they reach the client).
// EMaxMoveSpeed and ESprintSpeed come out in units a second, not the VData's
// metres: Ivy's reads 283.46 (her 7.2 m/s x 39.37) and 62.99, and running
// flat out with sprint she measures 346 u/s, their sum. False when the
// calculator wasn't found or the pawn has no modifier property. Game thread.
bool stat(uintptr_t pawn, int stat_id, float& out);
bool stat_ready();
const char* stat_status();

// The context the game's stat code builds for `pawn` and ability `id` (0
// for none): the pawn's handle and the id in a modifier part (where it
// sits is the reader's to say: game/modifier_values takes it from the
// game's own code), the rest the game's defaults, kContextSize bytes (the
// builder's last stores are checked to end there). It names no ability
// entity and no unit hit; game/modifier_values writes those where the
// game's own filler does. False when the builder wasn't found or refused
// the pawn (no modifier property). Game thread.
struct Context {
    alignas(16) uint8_t bytes[0x60]{};
};
bool context(uintptr_t pawn, uint32_t id, Context& out);

// ---- every ability's numbers, for a thread other than the game's ----
// Built on the game's thread four times a second while something reads them
// (want() within the last second): each ability in the heroes' slots, every
// property its VData lists with its base, and the evaluator's value where the
// ability has a view by that name, or the formula's where it has no entity.
constexpr int kSnapAbilities = 48, kSnapValues = 48;
struct Named {
    char name[32]{};
    float value = 0, base = 0;
    Source source = Source::None;   // of `value`: Live, Client, Formula, or Base
    bool has_base = false;
};
struct AbilityValues {
    uint32_t ability = 0;   // its entity handle; 0 when it has none
    uint32_t id = 0;        // the game's id for it (ability_id)
    uint32_t pawn = 0;      // whose: the hero's pawn handle
    int n = 0;
    Named value[kSnapValues];
    const Named* find(const char* name) const;
};
// A hero's stats from the game's stat calculator (game/stats.h kForScripts,
// in its order) and its barrier left, refreshed with its abilities while a
// script reads them (want_stats()).
constexpr int kSnapStats = 32, kSnapHeroes = 32;
struct HeroStats {
    uint32_t pawn = 0;
    float value[kSnapStats]{};
    uint32_t known = 0;     // bit i: value[i] was read
    float barrier = 0;
    bool has_barrier = false;
};
struct Snapshot {
    double time = 0;        // when it was built (core/clock); 0 before the first
    int n = 0;
    AbilityValues ability[kSnapAbilities];
    int heroes = 0;
    HeroStats hero[kSnapHeroes];
    const AbilityValues* find(uint32_t handle) const;
    const AbilityValues* find(uint32_t pawn, uint32_t id) const;
    const HeroStats* stats_of(uint32_t pawn) const;
};
void want();
void want_stats();
const Snapshot& for_scripts();   // its one reader: the scripts' thread
// For tools: a made-up snapshot, as if the game's thread had built it.
void publish(const Snapshot& s);
// Fills `out` (game thread): what the snapshot holds of an ability entity,
// or of ability `id` of `pawn` when it has none.
void collect(uintptr_t ability, AbilityValues& out);
void collect(uintptr_t pawn, uintptr_t controller, uint32_t id, AbilityValues& out);

} // namespace gk::game::properties
