// game/roster.h - which entities are worth reading: heroes, troopers, soul
// orbs.
//
// Discovery walks every entity slot, which is the expensive part (32k slots,
// an RTTI walk on the candidates), so it runs ten times a second; the world
// is rebuilt from the roster's handles every tick. Troopers and orbs cost
// more to find than heroes (orbs have no health to filter on), so they are
// only looked for while something asks for them.
#pragma once
#include <cstdint>
#include <span>

namespace gk::game::roster {

enum class Kind : uint8_t {
    Hero, Trooper, Orb, Crate, Sinner, GroundOrb, Owl, Projectile, SoulDrop, MidBoss, Deadhead, Ghoul, Count
};
constexpr int kKinds = static_cast<int>(Kind::Count);

// Crate variants, and a Sinner's Sacrifice in a hideout.
enum Variant : uint8_t { kPlain = 0, kHideout = 1, kParade = 2, kTroll = 3 };

struct Entry {
    uint32_t handle;
    Kind kind;
    uint8_t variant = kPlain;
};

// What an entity is, from its C++ class name (RTTI, as mem::rtti_name gives
// it). False for anything that is none of ours.
//
//   Hero     C_CitadelPlayerPawn.
//   Trooper  C_NPC_Trooper and C_NPC_TrooperBoss, the lane troopers; the
//            neutral camps (C_NPC_TrooperNeutral*) are not troopers.
//   Orb      CItemXP, entity "item_xp": the air orb, the soul orb a
//            trooper, hero or objective sends up, which a shot secures or
//            denies (prefabs xp_orb, xp_orb_trooper, ... in
//            scripts/misc.vdata).
//   GroundOrb  C_Citadel_Pickup_AssignedCurrencies, prefab
//            "dropped_soul_orb": the ground orb, which the server's
//            trooper-death code spawns under the trooper with the missed
//            bounty. Never shot: collected by its team only
//            (m_bSameTeamOnly), vacuumed in from 659 units, gone after 18 s
//            (more later in a match). The player data books the two apart
//            (m_iCreepGoldAirOrb, m_iCreepGoldGroundOrb).
//   Crate    C_Citadel_BreakableProp and its variants (_Hideout,
//            _ParadeFloatBox, _PunchableTroll): the breakable boxes.
//   Sinner   C_NPC_Neutral_SinnersSacrifice (and _Hideout): Sinner's
//            Sacrifice, the machine that pays souls per hit.
//   Owl      C_Citadel_Projectile_Guided_Arrow: Grey Talon's Guided Owl
//            (ability_guided_arrow) in flight.
//   MidBoss  C_NPC_MidBoss, entity "npc_super_neutral": the Mid-Boss.
//   Deadhead CNecro_HauntingSkullEntity, entity "npc_necro_hauntingskull":
//            a skull Graves' Jar of Dead sends out (a C_BaseModelEntity,
//            not a projectile), on its caster's team, with health.
//   Ghoul    CNPC_NecroSkele (no C_ prefix), entity "npc_necro_skele": a
//            zombie Graves raises (Borrowed Decree, Grasping Hands), an NPC
//            like a trooper, on its caster's team. Only Graves' code makes
//            either class.
//   Projectile  any other C_CitadelProjectile or class derived from it (by
//            its RTTI bases, not its name): an ability's entity projectile
//            in flight, Telekinesis' homing orb, Nox Nostra's bats.
bool classify(const char* cls, Kind& kind, uint8_t* variant = nullptr);
inline constexpr const char* kProjectileBase = "C_CitadelProjectile";

// The classes classify() names exactly, for the check against the
// installed client (gk_tests).
inline constexpr const char* kClasses[] = {"C_CitadelPlayerPawn",
                                           "C_NPC_Trooper",
                                           "C_NPC_TrooperBoss",
                                           "CItemXP",
                                           "C_Citadel_Pickup_AssignedCurrencies",
                                           "C_Citadel_Pickup_SoulBag",
                                           "C_Citadel_BreakableProp",
                                           "C_NPC_Neutral_SinnersSacrifice",
                                           "C_Citadel_Projectile_Guided_Arrow",
                                           "C_NPC_MidBoss",
                                           "CNecro_HauntingSkullEntity",
                                           "CNPC_NecroSkele"};

// Any thread, every tick it matters: keep finding this kind. A kind nobody
// asked for in the last second is dropped from discovery.
void want(Kind k);

// Worker. Walks the entities when a walk is due; `local_pawn` is left out.
void tick(uintptr_t local_pawn);
std::span<const Entry> entries();
void forget();

struct Stats {
    int walked, heroes, troopers, orbs, ground_orbs, crates, sinners, owls, projectiles, drops, deadheads, ghouls;
    float ms;
};
Stats stats();

} // namespace gk::game::roster
