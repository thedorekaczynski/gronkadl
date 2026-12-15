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
std::atomic<double> g_wanted[kKinds]{0.0, 0.0, 0.0, 0.0, 0.0};
Stats g_stats{};
Probe p_roster{"Game", "Roster"};

bool wanted(Kind k) { return now() - g_wanted[(int)k].load(std::memory_order_relaxed) < kWantFor; }
} // namespace

bool classify(const char* cls, Kind& kind, uint8_t* variant) {
    uint8_t v = kPlain;
    bool ok = true;
    if (!strcmp(cls, "C_CitadelPlayerPawn")) kind = Kind::Hero;
    else if (!strcmp(cls, "C_NPC_Trooper") || !strcmp(cls, "C_NPC_TrooperBoss")) kind = Kind::Trooper;
    else if (!strcmp(cls, "CItemXP")) kind = Kind::Orb;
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
    const bool troopers = wanted(Kind::Trooper), orbs = wanted(Kind::Orb);
    const bool crates = wanted(Kind::Crate), sinners = wanted(Kind::Sinner);
    Entry heroes[kMaxHeroes], units[kMaxUnits];
    int nh = 0, nu = 0;
    Stats s{};
    ents::each([&](uintptr_t e, int) {
        ++s.walked;
        if (e == local_pawn) return true;
        // Two reads rule out most of the list before an RTTI walk; orbs have
        // no health, so looking for them costs the walk on everything.
        const int mx = mem::rv<int>(e + fields::entity::max_health);
        const bool healthy = mx > 0 && mx <= 50000;
        if (!healthy && !orbs) return true;
        const char* cls = ents::class_name(e);
        Kind kind;
        uint8_t variant = kPlain;
        if (!cls || !classify(cls, kind, &variant)) return true;
        if (kind == Kind::Hero) {
            if (nh < kMaxHeroes) heroes[nh++] = {ents::handle_of(e), kind, variant};
        } else if ((kind == Kind::Trooper && troopers) || (kind == Kind::Orb && orbs) ||
                   (kind == Kind::Crate && crates) || (kind == Kind::Sinner && sinners)) {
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
        case Kind::Crate: ++s.crates; break;
        case Kind::Sinner: ++s.sinners; break;
        default: break;
        }
    s.ms = (float)((now() - t) * 1000);
    g_stats = s;
    p_roster.set("%d heroes, %d troopers, %d orbs, %d crates, %d sinners; walk %.2f ms over %d slots", s.heroes,
                 s.troopers, s.orbs, s.crates, s.sinners, s.ms, s.walked);
}

std::span<const Entry> entries() { return {g_entries, (size_t)g_n}; }
void forget() { g_n = 0; g_next_walk = 0; p_roster.set("empty"); }
Stats stats() { return g_stats; }

} // namespace gk::game::roster
