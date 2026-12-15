// game/fields.h - every schema field the game layer reads, by name.
//
// The numbers are the offsets in a schema dump of a past build. They are a
// check and a fallback; game/schema.cpp looks every one up in the running
// game, and gk_tests compares them with the installed client.
// A field is declared on the class the code reads it from; inherited fields
// resolve through the bases.
//
// Add a field here, not inline, so a game update shows up in one log section.
#pragma once
#include "game/schema.h"

namespace gk::game::fields {
using schema::Offset;
using schema::Size;

namespace identity {
inline Offset entity{"CEntityInstance", "m_pEntity", 0x10};                    // the CEntityIdentity*
inline Offset name_index{"CEntityIdentity", "m_nameStringTableIndex", 0x14};
inline Offset designer{"CEntityIdentity", "m_designerName", 0x20};             // "citadel_pickup_assigned_gold"
inline Size size{"CEntityIdentity", 0x70};                                     // the chunk stride
} // namespace identity

namespace entity {
inline Offset scene_node{"C_BaseEntity", "m_pGameSceneNode", 0x330};
inline Offset max_health{"C_BaseEntity", "m_iMaxHealth", 0x350};
inline Offset health{"C_BaseEntity", "m_iHealth", 0x354};
inline Offset life_state{"C_BaseEntity", "m_lifeState", 0x35C};
inline Offset team{"C_BaseEntity", "m_iTeamNum", 0x3EF};
inline Offset velocity{"C_BaseEntity", "m_vecAbsVelocity", 0x400};
inline Offset owner{"C_BaseEntity", "m_hOwnerEntity", 0x51C};
inline Offset collision{"C_BaseModelEntity", "m_Collision", 0x858};
inline Offset modifier_prop{"C_BaseEntity", "m_pModifierProp", 0x348};     // CModifierProperty*
inline Offset takes_damage{"C_BaseEntity", "m_bTakesDamage", 0x35D};
// The local pawn's is the game's clock for cooldowns (m_flCooldownEnd is in
// the same time).
inline Offset sim_time{"C_BaseEntity", "m_flSimulationTime", 0x3C0};
} // namespace entity

// CModifierProperty: a unit's modifiers and the states they set. The masks
// are bit vectors over the MODIFIER_STATE_ enum (game/states.h).
namespace modifier_prop {
inline Offset owner{"CModifierProperty", "m_hOwner", 0x38};
inline Offset enabled{"CModifierProperty", "m_bvEnabledStateMask", 0x3FEC};
inline Offset predicted{"CModifierProperty", "m_bvEnabledPredictedStateMask", 0x404C};
} // namespace modifier_prop

namespace collision {
inline Offset mins{"CCollisionProperty", "m_vecMins", 0x40};
inline Offset maxs{"CCollisionProperty", "m_vecMaxs", 0x4C};
} // namespace collision

namespace node {
inline Offset abs_origin{"CGameSceneNode", "m_vecAbsOrigin", 0xC8};
inline Offset dormant{"CGameSceneNode", "m_bDormant", 0x103};
inline Offset model_state{"CSkeletonInstance", "m_modelState", 0x140};
inline Offset model{"CModelState", "m_hModel", 0xA0};             // inside m_modelState
inline Offset model_name{"CModelState", "m_ModelName", 0xA8};     // inside m_modelState
} // namespace node

namespace pawn {
inline Offset view_offset{"C_CitadelPlayerPawn", "m_vecViewOffset", 0xA88};
inline Offset eye_angles{"C_CitadelPlayerPawn", "m_angEyeAngles", 0x1118};
inline Offset controller{"C_CitadelPlayerPawn", "m_hController", 0x1050};
// Inline in the pawn: the component, then its ability handles.
inline Offset ability_component{"C_CitadelPlayerPawn", "m_CCitadelAbilityComponent", 0x1440};
} // namespace pawn

namespace ability_component {
// C_NetworkUtlVectorBase<CHandle>: an int count, then a pointer to uint32
// handles (container ABI, not a field: layout::kNetVec*).
inline Offset abilities{"CCitadelAbilityComponent", "m_vecAbilities", 0x68};
} // namespace ability_component

namespace ability {
inline Offset cooling{"C_CitadelBaseAbility", "m_bIsCoolingDownInternal", 0x71D};
inline Offset cooldown_start{"C_CitadelBaseAbility", "m_flCooldownStart", 0x768};   // game time
inline Offset cooldown_end{"C_CitadelBaseAbility", "m_flCooldownEnd", 0x76C};
inline Offset slot{"C_CitadelBaseAbility", "m_eAbilitySlot", 0x788};                // int16 EAbilitySlots_t
inline Offset charges{"C_CitadelBaseAbility", "m_iRemainingCharges", 0x790};
} // namespace ability

namespace stone_form {
inline Offset landed{"CCitadel_Ability_Tengu_StoneForm", "m_bLanded", 0x1BD8};
inline Offset falling{"CCitadel_Ability_Tengu_StoneForm", "m_bFalling", 0x1BD9};
inline Offset in_stone{"CCitadel_Ability_Tengu_StoneForm", "m_bInStoneForm", 0x1BDA};
} // namespace stone_form

// CItemXP: the soul orb. A shot takes it only inside this window (game time,
// World::clock's); before it the orb is still rising out of the body, after
// it the orb is spent though the entity can linger.
namespace xp_orb {
inline Offset attackable{"CItemXP", "m_flAttackableTime", 0xC14};
inline Offset attackable_end{"CItemXP", "m_flEndAttackableTime", 0xC18};
} // namespace xp_orb

// Sinner's Sacrifice, the soul machine a shot pays out from. m_iVaultState is
// a bare int: the client has no enum naming its values (the world probe logs
// the ones seen).
namespace sinner {
inline Offset vault_state{"C_NPC_Neutral_SinnersSacrifice", "m_iVaultState", 0x1BA0};
inline Offset gold_on_damage{"C_NPC_Neutral_SinnersSacrifice", "m_nGoldToGiveOnDamage", 0x1BA4};
} // namespace sinner

namespace controller {
inline Offset pawn{"CCitadelPlayerController", "m_hPawn", 0x6BC};
inline Offset is_hltv{"CCitadelPlayerController", "m_bIsHLTV", 0x6F0};
inline Offset connected{"CCitadelPlayerController", "m_iConnected", 0x6F4};          // PlayerConnectedState, int32
inline Offset player_name{"CCitadelPlayerController", "m_iszPlayerName", 0x6FC};      // char[], up to 0x8C
inline Offset steam_id{"CCitadelPlayerController", "m_steamID", 0x788};               // uint64; 0 for a bot
inline Offset is_local{"CCitadelPlayerController", "m_bIsLocalPlayerController", 0x790};
inline Offset hero_pawn{"CCitadelPlayerController", "m_hHeroPawn", 0x8C0};
inline Offset player_data{"CCitadelPlayerController", "m_PlayerDataGlobal", 0x908};
} // namespace controller

// PlayerDataGlobal_t, inside the controller at controller::player_data. Its
// m_iHealthMax is the hero's real maximum; the pawn's own can be base-only.
namespace player_data {
inline Offset level{"PlayerDataGlobal_t", "m_iLevel", 0x8};
inline Offset health_max{"PlayerDataGlobal_t", "m_iHealthMax", 0x10};
// The hero the player plays (kit::Hero::id). A hex swaps the model, not this.
inline Offset hero_id{"PlayerDataGlobal_t", "m_nHeroID", 0x1C};
inline Offset souls{"PlayerDataGlobal_t", "m_iGoldNetWorth", 0x2C};
inline Offset health{"PlayerDataGlobal_t", "m_iHealth", 0x54};
inline Offset kills{"PlayerDataGlobal_t", "m_iPlayerKills", 0x58};
inline Offset assists{"PlayerDataGlobal_t", "m_iPlayerAssists", 0x60};
inline Offset deaths{"PlayerDataGlobal_t", "m_iDeaths", 0x64};
inline Offset denies{"PlayerDataGlobal_t", "m_iDenies", 0x68};
inline Offset last_hits{"PlayerDataGlobal_t", "m_iLastHits", 0x6C};
inline Offset alive{"PlayerDataGlobal_t", "m_bAlive", 0x74};
inline Offset hero_damage{"PlayerDataGlobal_t", "m_iHeroDamage", 0x90};
inline Offset healing{"PlayerDataGlobal_t", "m_iHeroHealing", 0x94};
inline Offset objective_damage{"PlayerDataGlobal_t", "m_iObjectiveDamage", 0x9C};
// Every player's ultimate, sent to everyone (their ability entities aren't).
inline Offset ult_trained{"PlayerDataGlobal_t", "m_bUltimateTrained", 0x7C};
inline Offset ult_cooldown_start{"PlayerDataGlobal_t", "m_flUltimateCooldownStart", 0x80};
inline Offset ult_cooldown_end{"PlayerDataGlobal_t", "m_flUltimateCooldownEnd", 0x84};
} // namespace player_data

// A player's camera, on whichever pawn the controller has now (m_hPawn): the
// hero, or the observer pawn while dead or spectating. Both inherit it.
namespace observer {
inline Offset services{"C_BasePlayerPawn", "m_pObserverServices", 0xE98};   // CPlayer_ObserverServices*
inline Offset mode{"CPlayer_ObserverServices", "m_iObserverMode", 0x48};     // OBS_MODE_, read as a byte
inline Offset target{"CPlayer_ObserverServices", "m_hObserverTarget", 0x4C}; // an entity handle
} // namespace observer

} // namespace gk::game::fields
