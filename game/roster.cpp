#include "game/roster.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/world.h"
#include "core/clock.h"
#include "core/mem.h"
#include "platform/probe.h"
#include <atomic>
#include <cstring>

namespace gk::game::roster {
namespace {
constexpr double kWalkEvery = .1;     // 10 Hz
constexpr double kWantFor = 1.0;
constexpr int kMax = kMaxHeroes + kMaxUnits;

Entry g_entries[kMax];
int g_n = 0;
double g_next_walk = 0;
std::atomic<double> g_wanted[kKinds]{};
Stats g_stats{};
Probe p_roster{"Game", "Roster"};
Probe p_summons{"Game", "Roster summons"};

bool wanted(Kind k) { return now() - g_wanted[(int)k].load(std::memory_order_relaxed) < kWantFor; }
} // namespace

bool classify(const char* cls, Kind& kind, uint8_t* variant) {
    uint8_t v = kPlain;
    bool ok = true;
    if (!strcmp(cls, "C_CitadelPlayerPawn")) kind = Kind::Hero;
    else if (!strcmp(cls, "C_NPC_Trooper") || !strcmp(cls, "C_NPC_TrooperBoss")) kind = Kind::Trooper;
    else if (!strcmp(cls, "C_Citadel_Pickup_SoulBag")) kind = Kind::SoulDrop;
    else if (!strcmp(cls, "CItemXP")) kind = Kind::Orb;
    else if (!strcmp(cls, "C_Citadel_Pickup_AssignedCurrencies")) kind = Kind::GroundOrb;
    else if (!strcmp(cls, "C_Citadel_Projectile_Guided_Arrow")) kind = Kind::Owl;
    else if (!strcmp(cls, "C_NPC_MidBoss")) kind = Kind::MidBoss;
    else if (!strcmp(cls, "CNecro_HauntingSkullEntity")) kind = Kind::Deadhead;
    else if (!strcmp(cls, "CNPC_NecroSkele")) kind = Kind::Ghoul;
    else if (!strncmp(cls, "C_Citadel_BreakableProp", 23)) {
        const char* rest = cls + 23;
        kind = Kind::Crate;
        if (!strcmp(rest, "_Hideout")) v = kHideout;
        else if (!strcmp(rest, "_ParadeFloatBox")) v = kParade;
        else if (!strcmp(rest, "_PunchableTroll")) v = kTroll;
        else ok = !*rest;   // an unknown variant is left out, not guessed at
    } else if (!strncmp(cls, "C_NPC_Neutral_SinnersSacrifice", 30)) {
        const char* rest = cls + 30;
        kind = Kind::Sinner;
        if (!strcmp(rest, "_Hideout")) v = kHideout;
        else ok = !*rest;
    } else ok = false;
    if (ok && variant) *variant = v;
    return ok;
}

void want(Kind k) { g_wanted[(int)k].store(now(), std::memory_order_relaxed); }

void tick(uintptr_t local_pawn) {
    const double t = now();
    if (t < g_next_walk) return;
    g_next_walk = t + kWalkEvery;
    bool want_kind[kKinds];
    for (int k = 0; k < kKinds; ++k) want_kind[k] = wanted((Kind)k);
    // Orbs, ground orbs and the owl have no health: looking for any of them
    // costs the RTTI walk on everything.
    const bool healthless = want_kind[(int)Kind::Orb] || want_kind[(int)Kind::GroundOrb] || want_kind[(int)Kind::Owl] ||
                            want_kind[(int)Kind::Projectile] || want_kind[(int)Kind::SoulDrop];
    Entry heroes[kMaxHeroes], units[kMaxUnits];
    int nh = 0, nu = 0;
    Stats s{};
    // A hero pawn's own max health can read 0 (the player data holds the
    // real one), so a hero is never ruled out by it: every hero pawn is the
    // local pawn's class, told apart by its vtable without the RTTI walk.
    static uintptr_t s_hero_vtable = 0;
    if (local_pawn) {
        const char* cls = ents::class_name(local_pawn);
        Kind k;
        if (cls && classify(cls, k, nullptr) && k == Kind::Hero) s_hero_vtable = mem::rv<uintptr_t>(local_pawn);
    }
    ents::each([&](uintptr_t e, int) {
        ++s.walked;
        if (e == local_pawn) return true;
        // Two reads rule out most of the list before an RTTI walk.
        const int mx = mem::rv<int>(e + fields::entity::max_health);
        const bool healthy = mx > 0 && mx <= 50000;
        if (!healthy && !healthless && !(s_hero_vtable && mem::rv<uintptr_t>(e) == s_hero_vtable)) return true;
        const char* cls = ents::class_name(e);
        Kind kind;
        uint8_t variant = kPlain;
        if (!cls) return true;
        if (!classify(cls, kind, &variant)) {
            if (!want_kind[(int)Kind::Projectile] || !mem::rtti_is(e, kProjectileBase)) return true;
            kind = Kind::Projectile;
        }
        if (kind == Kind::Hero) {
            if (nh < kMaxHeroes) heroes[nh++] = {ents::handle_of(e), kind, variant};
        } else if (want_kind[(int)kind]) {
            if (nu < kMaxUnits) units[nu++] = {ents::handle_of(e), kind, variant};
        }
        return true;
    });
    // Heroes first: a full list never drops a hero for a trooper.
    g_n = 0;
    for (int i = 0; i < nh; ++i) if (heroes[i].handle) g_entries[g_n++] = heroes[i];
    for (int i = 0; i < nu && g_n < kMax; ++i) if (units[i].handle) g_entries[g_n++] = units[i];
    s.heroes = nh;
    for (int i = 0; i < nu; ++i)
        switch (units[i].kind) {
        case Kind::Trooper: ++s.troopers; break;
        case Kind::Orb: ++s.orbs; break;
        case Kind::SoulDrop: ++s.drops; break;
        case Kind::GroundOrb: ++s.ground_orbs; break;
        case Kind::Crate: ++s.crates; break;
        case Kind::Sinner: ++s.sinners; break;
        case Kind::Owl: ++s.owls; break;
        case Kind::Projectile: ++s.projectiles; break;
        case Kind::Deadhead: ++s.deadheads; break;
        case Kind::Ghoul: ++s.ghouls; break;
        default: break;
        }
    s.ms = (float)((now() - t) * 1000);
    g_stats = s;
    p_roster.set("%d heroes, %d troopers, %d air orbs, %d ground orbs, %d bags, %d crates, %d sinners, %d owls, %d projectiles",
                 s.heroes, s.troopers, s.orbs, s.ground_orbs, s.drops, s.crates, s.sinners, s.owls, s.projectiles);
    p_summons.set("%d Deadheads, %d Ghouls; walk %.2f ms over %d slots", s.deadheads, s.ghouls, s.ms, s.walked);
}

std::span<const Entry> entries() { return {g_entries, (size_t)g_n}; }
void forget() { g_n = 0; g_next_walk = 0; p_roster.set("empty"); }
Stats stats() { return g_stats; }

} // namespace gk::game::roster
