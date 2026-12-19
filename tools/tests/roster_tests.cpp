// game/roster: what an entity is, from its class name, and that every class
// it names exists in the installed client.dll.
#include "game/roster.h"
#include "game/melee.h"
#include "game/world.h"
#include "tools/tests/test.h"
#include <string>

using namespace gk::game;
using namespace gk::test;

namespace {
bool is(const char* cls, roster::Kind want) {
    roster::Kind k{};
    return roster::classify(cls, k) && k == want;
}
bool none(const char* cls) {
    roster::Kind k{};
    return !roster::classify(cls, k);
}
} // namespace

GK_TEST(90, "world: player bags are separate from trooper orbs") {
    Unit bag;
    bag.kind = UnitKind::SoulDrop;
    check(!available_soul_drop(bag), "unknown reward hidden");
    bag.drop_value = 425;
    for (int team : {0, 2, 3}) {
        bag.team = team;
        check(available_soul_drop(bag), "reward does not depend on team");
    }
    bag.dormant = true;
    check(!available_soul_drop(bag), "stale bag hidden");
    bag.dormant = false;
    bag.alive = false;
    check(!available_soul_drop(bag), "collected bag hidden");
    bag.alive = true;
    bag.kind = UnitKind::GroundOrb;
    check(!available_soul_drop(bag), "trooper reward stays on its own switch");
}

GK_TEST(90, "world: ground pickup ownership and observed parry cooldown") {
    using melee::observed_cooldown;
    check(observed_cooldown(100, 99, 103, 0, false) == 103, "remote cooldown without a local active duration or flag");
    check(observed_cooldown(100, 0, 103, 99, true) == 103, "flag and observed parry when start is absent");
    check(observed_cooldown(100, 0, 103, 0, false) == 0, "unconfirmed deadline");
    check(observed_cooldown(100, 99, 100, 99, true) == 0, "ready even if the flag lingers");
    check(observed_cooldown(100, 101, 105, 0, false) == 0, "clock reset does not show a future parry");
    check(observed_cooldown(100, 99, 0, 99, true) == 0, "early cooldown cancellation");
    Unit u;
    u.kind = UnitKind::GroundOrb;
    LocalPlayer me;
    me.valid = true;
    check(!own_ground_orb(u, me), "two unknown teams never match");
    me.team = 2;
    u.team = 3;
    check(!own_ground_orb(u, me), "enemy pickup hidden");
    me.team = 3;
    check(own_ground_orb(u, me), "friendly pickup shown");
    me.valid = false;
    check(!own_ground_orb(u, me), "an invalid player cannot claim a pickup");
    me.valid = true;
    me.team = u.team = 2;
    check(own_ground_orb(u, me), "other team friendly pickup");
    u.kind = UnitKind::Orb;
    check(!own_ground_orb(u, me), "air orb outside this filter");
    Hero h;
    h.alive = true;
    check(parry_remaining(h, 100) == 0, "no parry by default");
    h.parry_end = 102.5f;
    check(parry_remaining(h, 100) == 2.5f, "countdown from game time");
    check(parry_remaining(h, 0) == 0 && parry_remaining(h, 102.5f) == 0, "unknown clock or ready");
    h.parry_end = 101.25f;
    check(parry_remaining(h, 101) == .25f, "reduced cooldown");
    h.alive = false;
    check(parry_remaining(h, 101) == 0, "death hides the old timer");
    h.alive = true;
    h.parry_end = 0;
    check(parry_remaining(h, 101) == 0, "early reset removes countdown");
}

GK_TEST(90, "roster: classes") {
    check(is("C_CitadelPlayerPawn", roster::Kind::Hero), "a player pawn is a hero");
    check(none("CCitadelFamiliarClonePlayerPawn") && none("C_BasePlayerPawn"), "not its relatives");
    check(is("C_NPC_Trooper", roster::Kind::Trooper) && is("C_NPC_TrooperBoss", roster::Kind::Trooper),
          "lane troopers, the boss included");
    check(none("C_NPC_TrooperNeutral") && none("C_NPC_TrooperNeutralNodeMover"), "not the neutral camps");
    check(is("CItemXP", roster::Kind::Orb), "the air orb is CItemXP");
    check(is("C_Citadel_Pickup_AssignedCurrencies", roster::Kind::GroundOrb),
          "the ground orb is the missed bounty under a dead trooper");
    check(is("C_Citadel_Pickup_SoulBag", roster::Kind::SoulDrop), "a player drop has its own reward");
    check(none("C_Citadel_Pickup_Gold") && none("C_Citadel_Pickup_Health") && none("C_Citadel_PickupItemSpawner"),
          "no other pickup");
    check(is("C_Citadel_Projectile_Guided_Arrow", roster::Kind::Owl), "Grey Talon's owl in flight");
    check(none("C_Citadel_Projectile_Archer_ChargedShot") && none("C_CitadelProjectile"), "not his other projectiles");
}

GK_TEST(90, "roster: crates and Sinner's Sacrifices") {
    roster::Kind k{};
    uint8_t v = 99;
    check(roster::classify("C_Citadel_BreakableProp", k, &v) && k == roster::Kind::Crate && v == roster::kPlain, "a crate");
    check(roster::classify("C_Citadel_BreakableProp_Hideout", k, &v) && k == roster::Kind::Crate && v == roster::kHideout,
          "a hideout crate");
    check(roster::classify("C_Citadel_BreakableProp_ParadeFloatBox", k, &v) && v == roster::kParade, "the parade box");
    check(roster::classify("C_Citadel_BreakableProp_PunchableTroll", k, &v) && v == roster::kTroll, "the troll");
    check(none("C_Citadel_BreakableProp_SomethingNew"), "an unknown variant is left out, not guessed at");
    check(none("C_BreakableProp"), "the engine's plain breakable is not a crate");
    check(roster::classify("C_NPC_Neutral_SinnersSacrifice", k, &v) && k == roster::Kind::Sinner && v == roster::kPlain,
          "Sinner's Sacrifice");
    check(roster::classify("C_NPC_Neutral_SinnersSacrifice_Hideout", k, &v) && k == roster::Kind::Sinner &&
              v == roster::kHideout,
          "and the hideout one");
    check(none("C_NPC_TrooperNeutral"), "not the neutral camp it derives from");
}

// A map places more crates than a snapshot holds (dl_midtown: 681): the
// troopers and orbs stay, then the crates and Sacrifices nearest to you.
GK_TEST(90, "world: the units kept when they don't all fit") {
    constexpr int n = kMaxUnits + 300;
    static Unit u[n];
    for (int i = 0; i < n; ++i) {
        u[i] = {};
        u[i].handle = (uint32_t)i;
        u[i].kind = i % 50 == 0 ? UnitKind::Trooper : (i % 7 == 0 ? UnitKind::Sinner : UnitKind::Crate);
        u[i].origin = {(float)(n - i) * 100, 0, 0};   // the last ones nearest to the origin
    }
    world::keep_nearest(u, n, {0, 0, 0});
    int troopers = 0;
    float farthest_kept = 0, nearest_left = 1e30f;
    for (int i = 0; i < n; ++i) {
        if (i < kMaxUnits) {
            troopers += u[i].kind == UnitKind::Trooper;
            if (u[i].kind != UnitKind::Trooper && u[i].origin.x > farthest_kept) farthest_kept = u[i].origin.x;
        } else {
            check(u[i].kind != UnitKind::Trooper, "no trooper is left out for a crate");
            if (u[i].origin.x < nearest_left) nearest_left = u[i].origin.x;
        }
    }
    check(troopers == (n + 49) / 50, "every trooper kept", "%d", troopers);
    check(farthest_kept < nearest_left, "every crate kept is nearer than every one left out", "%.0f < %.0f",
          farthest_kept, nearest_left);

    Unit few[3]{};
    for (int i = 0; i < 3; ++i) few[i].handle = (uint32_t)i;
    world::keep_nearest(few, 3, {});
    check(few[0].handle == 0 && few[2].handle == 2, "when they all fit: left as they are");
}

// A rename in an update shows up here before anyone loads the game.
GK_TEST(90, "roster: its classes in the installed client.dll") {
    const std::string dll = deadlock_client();
    if (dll.empty()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const std::string image = slurp(dll);
    for (const char* cls : roster::kClasses) {
        const std::string rtti = std::string(".?AV") + cls + "@@";
        check(image.find(rtti) != std::string::npos, cls, "no RTTI type %s", rtti.c_str());
    }
}
