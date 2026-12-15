// game/roster: what an entity is, from its class name, and that every class
// it names exists in the installed client.dll.
#include "game/roster.h"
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

GK_TEST(90, "roster: classes") {
    check(is("C_CitadelPlayerPawn", roster::Kind::Hero), "a player pawn is a hero");
    check(none("CCitadelFamiliarClonePlayerPawn") && none("C_BasePlayerPawn"), "not its relatives");
    check(is("C_NPC_Trooper", roster::Kind::Trooper) && is("C_NPC_TrooperBoss", roster::Kind::Trooper),
          "lane troopers, the boss included");
    check(none("C_NPC_TrooperNeutral") && none("C_NPC_TrooperNeutralNodeMover"), "not the neutral camps");
    check(is("CItemXP", roster::Kind::Orb), "the soul orb is CItemXP");
    check(none("C_Citadel_Pickup_AssignedCurrencies"), "the missed bounty under a dead trooper is not an orb");
    check(none("C_Citadel_Pickup_Gold") && none("C_Citadel_Pickup_Health") && none("C_Citadel_PickupItemSpawner"),
          "nor any other pickup");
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
