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
// Bit 0: the handle the game's own code writes for the entity has a serial
// one below the identity's (entities::ref_handle).
inline Offset flags{"CEntityIdentity", "m_flags", 0x30};
inline Size size{"CEntityIdentity", 0x70};                                     // the chunk stride
} // namespace identity

namespace entity {
inline Offset scene_node{"C_BaseEntity", "m_pGameSceneNode", 0x330};
inline Offset max_health{"C_BaseEntity", "m_iMaxHealth", 0x350};
inline Offset health{"C_BaseEntity", "m_iHealth", 0x354};
inline Offset life_state{"C_BaseEntity", "m_lifeState", 0x35C};
inline Offset team{"C_BaseEntity", "m_iTeamNum", 0x3EF};
// Predicted: right for the local pawn, always 0 on every other pawn.
inline Offset abs_velocity{"C_BaseEntity", "m_vecAbsVelocity", 0x400};
// CNetworkVelocityVector: every pawn's velocity as the server sends it.
inline Offset net_velocity{"C_BaseEntity", "m_vecVelocity", 0x438};
inline Offset flags{"C_BaseEntity", "m_fFlags", 0x3FC};                 // bit 0 FL_ONGROUND, sent for every pawn
inline Offset gravity_scale{"C_BaseEntity", "m_flActualGravityScale", 0x55C};
inline Offset owner{"C_BaseEntity", "m_hOwnerEntity", 0x51C};
inline Offset create_time{"C_BaseEntity", "m_flCreateTime", 0x3E8};
inline Offset collision{"C_BaseModelEntity", "m_Collision", 0x858};
inline Offset modifier_prop{"C_BaseEntity", "m_pModifierProp", 0x348};     // CModifierProperty*
inline Offset takes_damage{"C_BaseEntity", "m_bTakesDamage", 0x35D};
// The local pawn's is the game's clock for cooldowns (m_flCooldownEnd is in
// the same time).
inline Offset sim_time{"C_BaseEntity", "m_flSimulationTime", 0x3C0};
} // namespace entity

// An ability's entity projectile in flight (Telekinesis' homing orb, Nox
// Nostra's bats): sent to every client.
namespace projectile {
inline Offset ability{"C_CitadelProjectile", "m_abilityID", 0xC40};
inline Offset initial_velocity{"C_CitadelProjectile", "m_vInitialVelocity", 0xC28};
inline Offset initial_position{"C_CitadelProjectile", "m_vInitialPosition", 0xC34};
inline Offset spawn{"C_CitadelProjectile", "m_vecSpawnPosition", 0xC50};
inline Offset speed{"C_CitadelProjectile", "m_flProjectileSpeed", 0xC5C};
inline Offset lifetime{"C_CitadelProjectile", "m_flMaxLifetime", 0xC60};
} // namespace projectile

// CNetworkVelocityVector: each axis a CNetworkedQuantizedFloat, its value first.
namespace net_velocity {
inline Offset x{"CNetworkVelocityVector", "m_vecX", 0x10};
inline Offset y{"CNetworkVelocityVector", "m_vecY", 0x18};
inline Offset z{"CNetworkVelocityVector", "m_vecZ", 0x20};
} // namespace net_velocity

// CModifierProperty: a unit's modifiers and the states they set. The masks
// are bit vectors over the MODIFIER_STATE_ enum (game/states.h).
namespace modifier_prop {
inline Offset modifiers{"CModifierProperty", "m_vecModifiers", 0x40};   // CUtlVector<CBaseModifier*>
inline Offset owner{"CModifierProperty", "m_hOwner", 0x38};
inline Offset enabled{"CModifierProperty", "m_bvEnabledStateMask", 0x40EC};
inline Offset predicted{"CModifierProperty", "m_bvEnabledPredictedStateMask", 0x414C};
// Your own pawn's: the client's modifier value sums filter it (game/modifier_values).
inline Offset predicted_owner{"CModifierProperty", "m_bPredictedOwner", 0x40D1};
} // namespace modifier_prop

namespace modifier {
inline Offset serial{"CBaseModifier", "m_nSerialNumber", 0x28};
inline Offset applied{"CBaseModifier", "m_flLastAppliedTime", 0x2C};
inline Offset duration{"CBaseModifier", "m_flDuration", 0x34};
inline Offset caster{"CBaseModifier", "m_hCaster", 0x38};
inline Offset ability{"CBaseModifier", "m_hAbility", 0x3C};
inline Offset charge_radius{"CCitadel_Modifier_StaticCharge", "m_flRadius", 0x408};
inline Offset escape_target{"CCitadel_Modifier_LockDown_Debuff", "m_vEscapeTarget", 0x560};
inline Offset subclass{"CBaseModifier", "m_nAbilitySubclassID", 0x5C};
inline Offset disabled{"CBaseModifier", "m_bDisabled", 0x71};
// The next-cast bonus (game/modifiers' cast_bonuses): the ability it is for.
inline Offset cast_bonus_ability{"CModifier_Upgrade_ArcaneSurge_AbilityWatcher", "m_hBuffedAbility", 0x140};
} // namespace modifier

// A hit's CTakeDamageInfo: where the game's own code fills a modifier
// value sum's context from it (game/modifier_values checks those reads).
namespace damage_info {
inline Offset attacker{"CTakeDamageInfo", "m_hAttacker", 0x3C};
inline Offset ability{"CTakeDamageInfo", "m_hAbility", 0x40};
inline Offset damage{"CTakeDamageInfo", "m_flDamage", 0x44};
} // namespace damage_info

// A unit's barrier: the barrier tracker modifier keeps what is left of it.
namespace barrier {
inline Offset current{"CCitadel_Modifier_BarrierTracker", "m_flCurrentHealth", 0x144};
} // namespace barrier

// Vindicta's Assassinate: when the scope went up (0: not scoped).
namespace hornet_snipe {
inline Offset scope_start{"CCitadel_Ability_Hornet_Snipe", "m_flScopeStartTime", 0x1FEC};
// On its VData: seconds of scope before the charge starts rising.
inline Offset min_scope{"CAbilityHornetSnipeVData", "m_flMinScopeTimeToShoot", 0x1468};
} // namespace hornet_snipe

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
inline Offset scale{"CGameSceneNode", "m_flScale", 0xC4};       // sent; a soul bag's grows with its souls
// uint8, sent: the index of the model's hitbox set in use (game/hitboxes.h).
inline Offset hitbox_set{"CSkeletonInstance", "m_nHitboxSet", 0x40C};
} // namespace node

namespace pawn {
inline Offset view_offset{"C_CitadelPlayerPawn", "m_vecViewOffset", 0xA88};
inline Offset eye_angles{"C_CitadelPlayerPawn", "m_angEyeAngles", 0x1118};
inline Offset controller{"C_CitadelPlayerPawn", "m_hController", 0x1050};
// Inline in the pawn: the component, then its ability handles.
inline Offset ability_component{"C_CitadelPlayerPawn", "m_CCitadelAbilityComponent", 0x1440};
// CPlayer_MovementServices*: the pawn's movement, with the newest command
// number the server says it ran (movement::last_command).
inline Offset movement_services{"C_BasePlayerPawn", "m_pMovementServices", 0xEC0};
// int32[ECurrencyCount], sent only to the pawn's own player and those
// watching them (game/souls.h).
inline Offset currencies{"C_CitadelPlayerPawn", "m_nCurrencies", 0x1244};
} // namespace pawn

namespace movement {
inline Offset last_command{"CPlayer_MovementServices", "m_nLastCommandNumberProcessed", 0x188};
} // namespace movement

namespace ability_component {
// C_NetworkUtlVectorBase<CHandle>: an int count, then a pointer to uint32
// handles (container ABI, not a field: layout::kNetVec*).
inline Offset abilities{"CCitadelAbilityComponent", "m_vecAbilities", 0x68};
// AbilityResource_t, inline: stamina (what a dash spends).
inline Offset stamina{"CCitadelAbilityComponent", "m_ResourceStamina", 0xE8};
} // namespace ability_component

namespace resource {
inline Offset current{"AbilityResource_t", "m_flCurrentValue", 0x8};
inline Offset max{"AbilityResource_t", "m_flMaxValue", 0x10};
} // namespace resource

namespace weapon {
// The entity's VData follows its subclass id: client.dll loads [entity+0x390]
// right after the 0x388 id where it reads a weapon's or an ability's VData.
inline Offset subclass{"C_BaseEntity", "m_nSubclassID", 0x388};
inline Offset infos{"CitadelAbilityVData", "m_mapWeaponInfos", 0x198};           // CUtlOrderedMap<symbol, CCitadelWeaponInfo>
inline Size info_size{"CCitadelWeaponInfo", 0x918};
inline Offset shot_number{"CCitadel_Ability_PrimaryWeapon", "m_nShotNumber", 0x185C};   // counts the gun's shots
inline Offset recoil{"CCitadel_Ability_PrimaryWeapon", "m_angRecoilAngles", 0x18A4};    // pitch, yaw: added to each shot
inline Offset clip{"CCitadel_Ability_PrimaryWeapon", "m_iClip", 0x1830};                // rounds left in the magazine
inline Offset in_reload{"CCitadel_Ability_PrimaryWeapon", "m_bInReload", 0x1860};
// The spread, in degrees: the client's spread function scales the current
// spread and adds the penalty and the fire spread (game/spread).
inline Offset current_spread{"CCitadel_Ability_PrimaryWeapon", "m_currentSpread", 0x18D4};
inline Offset spread_penalty{"CCitadel_Ability_PrimaryWeapon", "m_flSpreadPenalty", 0x1844};
inline Offset fire_spread{"CCitadel_Ability_PrimaryWeapon", "m_currentFireSpread", 0x18DC};
// The active reload window (game time): the client's window function reads
// these while m_bInReload and m_bCanActiveReload (features/reload).
inline Offset can_active_reload{"CCitadel_Ability_PrimaryWeapon", "m_bCanActiveReload", 0x186C};
inline Offset delay_start{"CCitadel_Ability_PrimaryWeapon", "m_flNextAttackDelayStartTime", 0x1874};
inline Offset delay_end{"CCitadel_Ability_PrimaryWeapon", "m_flNextAttackDelayEndTime", 0x1878};
inline Offset delay_paused{"CCitadel_Ability_PrimaryWeapon", "m_flAttackDelayPauseTotalTime", 0x187C};
// From the gun's VData: where in the reload the window sits (a fraction)
// and how long it is open (seconds).
inline Offset reload_timing_start{"CCitadel_Ability_PrimaryWeaponVData", "m_flActionReloadTimingStart", 0x1100};
inline Offset reload_timing_duration{"CCitadel_Ability_PrimaryWeaponVData", "m_flActionReloadTimingDuration", 0x1104};
// An ability's entity projectiles (C_CitadelProjectile): the same ordered map.
inline Offset projectiles{"CitadelAbilityVData", "m_mapProjectileInfos", 0x1C0};
inline Size projectile_size{"CCitadelProjectileVData", 0x3D8};
} // namespace weapon

// An ability's properties (Damage, AbilityCastDelay, Radius) as its VData
// writes them: text, "8m" in metres.
namespace ability_property {
inline Offset map{"CitadelAbilityVData", "m_mapAbilityProperties", 0x3E8};
inline Size size{"CitadelAbilityProperty_t", 0x100};
inline Offset value{"CitadelAbilityProperty_t", "m_strValue", 0x10};   // CUtlString: char*
inline Offset required_bits{"CitadelAbilityProperty_t", "m_nRequiredUpgradeBits", 0x6A};   // uint16
} // namespace ability_property

// One entry of PlayerDataGlobal_t::m_vecAbilityUpgradeState: an ability by
// its id (the string token of its VData name) and its upgrade info (the
// upgrade bits in the high 16 bits), sent for every player.
namespace upgrade_state {
inline Offset item_id{"AbilityUpgradeState_t", "m_ItemID", 0x30};
inline Offset info{"AbilityUpgradeState_t", "m_nUpgradeInfo", 0x34};
inline Size size{"AbilityUpgradeState_t", 0x38};
} // namespace upgrade_state

// CCitadelProjectileVData: how an entity projectile flies.
namespace projectile_info {
inline Offset gravity_scale{"CCitadelProjectileVData", "m_flGravityScale", 0x34};
inline Offset speed{"CCitadelProjectileVData", "m_flSpeed", 0x40};
inline Offset up_speed{"CCitadelProjectileVData", "m_flUpSpeed", 0x44};
inline Offset range{"CCitadelProjectileVData", "m_flMaxLinearRange", 0x48};
inline Offset vertical_bias{"CCitadelProjectileVData", "m_flVerticalAimBias", 0x50};
inline Offset trigger_radius{"CCitadelProjectileVData", "m_flTriggerRadius", 0x60};
inline Offset tracking{"CCitadelProjectileVData", "m_flTrackingDuration", 0x3BC};
} // namespace projectile_info

// CCitadelWeaponInfo: how the bullet flies.
namespace weapon_info {
inline Offset handler{"CCitadelWeaponInfo", "m_eBulletHandlerType", 0xC};
inline Offset bullets{"CCitadelWeaponInfo", "m_iBullets", 0x18};
inline Offset perfect_first{"CCitadelWeaponInfo", "m_bFirstShotPerfectAccuracy", 0x1AC};
inline Offset range{"CCitadelWeaponInfo", "m_flRange", 0x50};
inline Offset charges_up{"CCitadelWeaponInfo", "m_bChargesUp", 0xBA};
inline Offset speed{"CCitadelWeaponInfo", "m_flBulletSpeed", 0xD8};
inline Offset speed_random{"CCitadelWeaponInfo", "m_flBulletSpeedRandomFactor", 0xDC};
inline Offset gravity_scale{"CCitadelWeaponInfo", "m_flBulletGravityScale", 0xE0};
inline Offset radius{"CCitadelWeaponInfo", "m_flBulletRadius", 0xE4};
inline Offset radius_world{"CCitadelWeaponInfo", "m_flBulletRadiusVsWorld", 0xE8};
inline Offset lifetime{"CCitadelWeaponInfo", "m_flBulletLifetime", 0xEC};
inline Offset vertical_bias{"CCitadelWeaponInfo", "m_flVerticalAimBias", 0xF0};
inline Offset inherit{"CCitadelWeaponInfo", "m_flBulletInheritShooterVelocityScale", 0xF4};
inline Offset gravity_curve{"CCitadelWeaponInfo", "m_bUseBulletGravityScaleCurve", 0xF8};
inline Offset speed_curve{"CCitadelWeaponInfo", "m_bUseBulletSpeedScaleCurve", 0x140};
} // namespace weapon_info

namespace ability {
inline Offset cooling{"C_CitadelBaseAbility", "m_bIsCoolingDownInternal", 0x71D};
inline Offset cooldown_start{"C_CitadelBaseAbility", "m_flCooldownStart", 0x768};   // game time
inline Offset cooldown_end{"C_CitadelBaseAbility", "m_flCooldownEnd", 0x76C};
inline Offset slot{"C_CitadelBaseAbility", "m_eAbilitySlot", 0x788};                // int16 EAbilitySlots_t
inline Offset charges{"C_CitadelBaseAbility", "m_iRemainingCharges", 0x790};
// Casting: in the cast delay from its start until the cast completes, when
// the game reads the aim and fires.
inline Offset in_cast_delay{"C_CitadelBaseAbility", "m_bInCastDelay", 0x749};
inline Offset channeling{"C_CitadelBaseAbility", "m_bChanneling", 0x748};
inline Offset cast_completed{"C_CitadelBaseAbility", "m_flCastCompletedTime", 0x778};
inline Offset cast_delay_start{"C_CitadelBaseAbility", "m_flCastDelayStartTime", 0x780};
inline Offset channel_start{"C_CitadelBaseAbility", "m_flChannelStartTime", 0x77C};
inline Offset toggle_state{"C_CitadelBaseAbility", "m_bToggleState", 0x764};
// Read by the game's own cast check (game/orders) to find it: its trained
// bits (the word at +2), and when its post-cast delay ends.
inline Offset upgrade_info{"C_CitadelBaseAbility", "m_nUpgradeInfo", 0x760};
inline Offset post_cast_end{"C_CitadelBaseAbility", "m_flPostCastDelayEndTime", 0x78C};
} // namespace ability

namespace stone_form {
inline Offset landed{"CCitadel_Ability_Tengu_StoneForm", "m_bLanded", 0x1BD8};
inline Offset falling{"CCitadel_Ability_Tengu_StoneForm", "m_bFalling", 0x1BD9};
inline Offset in_stone{"CCitadel_Ability_Tengu_StoneForm", "m_bInStoneForm", 0x1BDA};
// In its VData: how fast the rise closes on LiftHeight (a constructor default).
inline Offset rising_time{"CCitadel_Ability_Tengu_StoneFormVData", "m_flRisingTime", 0x143C};
} // namespace stone_form

// Shiv's Killing Blow: the leap, from its cast completing until it lands.
namespace killing_blow {
inline Offset active{"CCitadel_Ability_Shiv_KillingBlow", "m_bActive", 0x1D31};
inline Offset arrival{"CCitadel_Ability_Shiv_KillingBlow", "m_flArrivalTime", 0x1D68};   // game time
} // namespace killing_blow

// CItemXP: the soul orb. A shot takes it only inside this window (game time,
// World::clock's); before it the orb is still rising out of the body, after
// it the orb is spent though the entity can linger.
namespace xp_orb {
inline Offset attackable{"CItemXP", "m_flAttackableTime", 0xC14};
inline Offset attackable_end{"CItemXP", "m_flEndAttackableTime", 0xC18};
} // namespace xp_orb

// A pickup (the ground orb): once taken, it flies to m_hVacuumTarget.
namespace pickup {
inline Offset active{"C_Citadel_Pickup", "m_bActive", 0xDFC};
inline Offset reward{"C_Citadel_Pickup_SoulBag", "m_iGoldReward", 0xF30};
inline Offset vacuum_target{"C_Citadel_Pickup", "m_hVacuumTarget", 0xE18};
} // namespace pickup

// Sinner's Sacrifice, the soul machine a shot pays out from. m_iVaultState is
// a bare int: the client has no enum naming its values (the world probe logs
// the ones seen).
namespace sinner {
inline Offset vault_state{"C_NPC_Neutral_SinnersSacrifice", "m_iVaultState", 0x1BA0};
inline Offset gold_on_damage{"C_NPC_Neutral_SinnersSacrifice", "m_nGoldToGiveOnDamage", 0x1BA4};
} // namespace sinner

// The Mid-Boss. The server sets m_bHasPlayedLowHealthSound when it plays
// "MidBoss.LowHealth", its roar, the first time a hit leaves it under the
// roar threshold (game/midboss.h).
namespace midboss {
inline Offset roared{"C_NPC_MidBoss", "m_bHasPlayedLowHealthSound", 0x1B60};
// Its VData: the roar threshold, and where a soul lead moves it to.
inline Offset roar_fraction{"CNPC_MidBossVData", "m_flLowHealthSoundHealthFraction", 0xC38};
inline Offset roar_leading{"CNPC_MidBossVData", "m_flLowHealthSoundHealthFractionLeading", 0xC3C};
inline Offset roar_trailing{"CNPC_MidBossVData", "m_flLowHealthSoundHealthFractionTrailing", 0xC40};
} // namespace midboss

// The minimap (game/minimap.h). Each team record keeps a row per entity it
// tracks on the map; the game's minimap update copies them into its icons.
namespace team {
inline Offset fow{"C_CitadelTeam", "m_vecFOWEntities", 0x6C8};   // C_NetworkUtlVectorBase<STeamFOWEntity>
} // namespace team
namespace fow {
inline Offset index{"STeamFOWEntity", "m_nEntIndex", 0x30};
inline Offset team{"STeamFOWEntity", "m_nTeam", 0x34};
inline Offset cls{"STeamFOWEntity", "m_eClass", 0x38};             // Class_T
inline Offset visible{"STeamFOWEntity", "m_bVisibleOnMap", 0x41};
inline Offset health{"STeamFOWEntity", "m_nHealthPercent", 0x54};   // 0..255 of the maximum (the game divides by 255)
inline Offset x{"STeamFOWEntity", "m_nPositionX", 0x55};            // 0..255 across the map's box
inline Offset y{"STeamFOWEntity", "m_nPositionY", 0x56};
inline Size size{"STeamFOWEntity", 0x60};
} // namespace fow
namespace rules {
inline Offset of_proxy{"C_CitadelGameRulesProxy", "m_pGameRules", 0x5F0};
inline Offset winning_team{"C_CitadelGameRules", "m_iWinningTeam", 0xC0};
inline Offset game_state{"C_CitadelGameRules", "m_eGameState", 0x74};
inline Offset game_start{"C_CitadelGameRules", "m_flGameStartTime", 0x60};
inline Offset minimap_mins{"C_CitadelGameRules", "m_vMinimapMins", 0x84};
inline Offset minimap_maxs{"C_CitadelGameRules", "m_vMinimapMaxs", 0x90};
inline Offset paused_ticks{"C_GameRules", "m_nTotalPausedTicks", 0x30};
inline Offset pause_start{"C_GameRules", "m_nPauseStartTick", 0x34};
inline Offset paused{"C_GameRules", "m_bGamePaused", 0x38};
} // namespace rules

namespace controller {
inline Offset pawn{"CCitadelPlayerController", "m_hPawn", 0x6BC};
// The tick the controller's next command runs on, as the client predicts it.
inline Offset tick_base{"CBasePlayerController", "m_nTickBase", 0x6B8};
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
inline Offset unspent{"PlayerDataGlobal_t", "m_iGold", 0x28};   // souls to spend now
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
// C_UtlVectorEmbeddedNetworkVar<AbilityUpgradeState_t>: count at +0, the
// entries at +8 (how client.dll's own lookup reads it).
inline Offset ability_upgrades{"PlayerDataGlobal_t", "m_vecAbilityUpgradeState", 0x2C0};
// Every shop item the player holds, sent to everyone (their item entities
// aren't): C_NetworkUtlVectorBase<CUtlStringToken>, the count at +0 and the
// tokens at +8; a token is the item's subclass id (the items table's id).
inline Offset upgrades{"PlayerDataGlobal_t", "m_vecUpgrades", 0xA0};
} // namespace player_data

// A player's camera, on whichever pawn the controller has now (m_hPawn): the
// hero, or the observer pawn while dead or spectating. Both inherit it.
namespace observer {
inline Offset services{"C_BasePlayerPawn", "m_pObserverServices", 0xE98};   // CPlayer_ObserverServices*
inline Offset mode{"CPlayer_ObserverServices", "m_iObserverMode", 0x48};     // OBS_MODE_, read as a byte
inline Offset target{"CPlayer_ObserverServices", "m_hObserverTarget", 0x4C}; // an entity handle
} // namespace observer

namespace nurse {
inline Offset equipped{"CCitadel_Ability_Nurse_HealingNeedles", "m_bNeedlesOut", 0x2554};
} // namespace nurse

// The parry ability and its active window.
namespace parry {
inline Offset start{"CCitadel_Ability_MeleeParry", "m_flParryStartTime", 0x16E4};
inline Offset active{"CCitadel_Ability_MeleeParry", "m_flParryActiveTime", 0x16E8};
// Set by the server when the parry blocks an attack: that time plus 0.3 s.
inline Offset success_end{"CCitadel_Ability_MeleeParry", "m_flParrySuccessEndTime", 0x16F0};
inline Offset active_time{"CAbilityMeleeParryVData", "m_flActiveTime", 0x10A0};
} // namespace parry

// ---- the match's server (server.dll), when this process hosts it ----
// Its own layouts: the same names, other numbers. Read through game/server,
// only once server.dll's offsets have resolved.
namespace server {
inline constexpr const char* kModule = "server.dll";
inline Offset subclass{"CBaseEntity", "m_nSubclassID", 0x31C, "server.dll"};
inline Offset owner{"CBaseEntity", "m_hOwnerEntity", 0x3EC, "server.dll"};
inline Offset ability_component{"CCitadelPlayerPawn", "m_CCitadelAbilityComponent", 0x10D8, "server.dll"};
inline Offset abilities{"CCitadelAbilityComponent", "m_vecAbilities", 0x80, "server.dll"};
inline Offset configurable_target{"CCitadelConfigurableTrackedProjectile", "m_hTarget", 0x974, "server.dll"};
inline Offset tracking_target{"CCitadelTrackedProjectile", "m_hTarget", 0x974, "server.dll"};
inline Offset lift_crash{"CCitadel_Ability_PsychicLift", "m_vCrashPosition", 0x1564, "server.dll"};
inline Offset lift_targets{"CCitadel_Ability_PsychicLift", "m_vecLiftTargets", 0x1578, "server.dll"};
// Naptime's gaze: the enemies it holds, rebuilt each tick of the channel.
inline Offset gaze_targets{"CCitadel_Ability_Familiar_Ability01", "m_vecTargetsInCone", 0x14C8, "server.dll"};
inline Offset fire_start{"CCitadel_Ability_FireBomb", "m_flStartTime", 0x1998, "server.dll"};
inline Offset fire_end{"CCitadel_Ability_FireBomb", "m_flDetonateTime", 0x1980, "server.dll"};
inline Offset scaled_time{"CCitadelAutoScaledTime", "m_flTime", 0x8, "server.dll"};
inline Offset dagger_times{"CCitadel_Ability_Unicorn_LuminousStrike", "m_vecNextExplosionTime", 0x14C8, "server.dll"};
inline Offset dagger_points{"CCitadel_Ability_Unicorn_LuminousStrike", "m_vecNextExplosionLocation", 0x14E0, "server.dll"};
// Apollo's state machines (game/server, fencer): each state and its start.
// Riposte: 1 deflecting, 3 waiting for a target, 4 the dash; its target and
// first deflection. Flawless Advance: 1 the dash, 2 the hold, 3 the attack
// dash. Itani Lo Sahn: 1 the windup, 2 the dash.
inline Offset riposte_target{"CCitadel_Ability_Fencer_Riposte", "m_hDashTarget", 0x14D8, "server.dll"};
inline Offset riposte_start{"CCitadel_Ability_Fencer_Riposte", "m_flStateStartTime", 0x14DC, "server.dll"};
inline Offset riposte_state{"CCitadel_Ability_Fencer_Riposte", "m_nCurrentRiposteState", 0x14E0, "server.dll"};
inline Offset riposte_success{"CCitadel_Ability_Fencer_Riposte", "m_flSuccessfulRiposteTime", 0x14E4, "server.dll"};
inline Offset lunge_state{"CAbility_Fencer_Lunge", "m_nCurrentLungeState", 0x14AA, "server.dll"};
inline Offset lunge_start{"CAbility_Fencer_Lunge", "m_flStateStartTime", 0x14AC, "server.dll"};
inline Offset ult_state{"CAbility_Fencer_Ultimate", "m_eUltState", 0x14CC, "server.dll"};
inline Offset ult_start{"CAbility_Fencer_Ultimate", "m_flStateStartTime", 0x14D0, "server.dll"};
inline Offset rules_paused_ticks{"CGameRules", "m_nTotalPausedTicks", 0xD8, "server.dll"};
inline Offset rules_pause_start{"CGameRules", "m_nPauseStartTick", 0xDC, "server.dll"};
inline Offset rules_paused{"CGameRules", "m_bGamePaused", 0xE0, "server.dll"};
inline Size identity_size{"CEntityIdentity", 0x70, "server.dll"};
inline Offset name_index{"CEntityIdentity", "m_nameStringTableIndex", 0x14, "server.dll"};
inline Offset eye_angles{"CCitadelPlayerPawn", "m_angEyeAngles", 0xE78, "server.dll"};
inline Offset property_map{"CitadelAbilityVData", "m_mapAbilityProperties", 0x3E8, "server.dll"};
inline Size property_size{"CitadelAbilityProperty_t", 0x100, "server.dll"};
inline Offset property_value{"CitadelAbilityProperty_t", "m_strValue", 0x10, "server.dll"};
// Where a server entity is: its body component's scene node.
inline Offset body{"CBaseEntity", "m_CBodyComponent", 0x30, "server.dll"};
inline Offset body_node{"CBodyComponent", "m_pSceneNode", 0x8, "server.dll"};
inline Offset abs_origin{"CGameSceneNode", "m_vecAbsOrigin", 0xC8, "server.dll"};
inline Offset team{"CBaseEntity", "m_iTeamNum", 0x348, "server.dll"};
inline Offset sim_time{"CBaseEntity", "m_flSimulationTime", 0x330, "server.dll"};
// What the server keeps of a player's settings for its rewind (game/lagcomp).
inline Offset lerp_time{"CBasePlayerController", "m_fLerpTime", 0x5B0, "server.dll"};
inline Offset lag_compensation{"CBasePlayerController", "m_bLagCompensation", 0x5B4, "server.dll"};
inline Offset tick_base{"CBasePlayerController", "m_nTickBase", 0x4C0, "server.dll"};

// Every ability's cast, as the server runs it (the client is sent its own).
namespace cast {
inline Offset channelling{"CCitadelBaseAbility", "m_bChanneling", 0x608, "server.dll"};
inline Offset in_delay{"CCitadelBaseAbility", "m_bInCastDelay", 0x609, "server.dll"};
inline Offset cooldown_end{"CCitadelBaseAbility", "m_flCooldownEnd", 0x62C, "server.dll"};
// A cooldown paused (an item's while it's disabled): what is left of it.
inline Offset stopped_cooldown{"CCitadelBaseAbility", "m_flStoppedCooldownRemaining", 0x630, "server.dll"};
inline Offset completed{"CCitadelBaseAbility", "m_flCastCompletedTime", 0x638, "server.dll"};
inline Offset channel_start{"CCitadelBaseAbility", "m_flChannelStartTime", 0x63C, "server.dll"};
inline Offset delay_start{"CCitadelBaseAbility", "m_flCastDelayStartTime", 0x640, "server.dll"};
inline Offset delay_scale{"CCitadelBaseAbility", "m_flCastDelaySpeedScale", 0x644, "server.dll"};
} // namespace cast

// CCitadel_Ability_HoldMelee: every hero's melee (its VData sets the hero's
// own). The client is sent these for its own pawn only: the client registers
// them under LocalPlayerOwnerAndObserversExclusive.
inline Offset state_start{"CCitadel_Ability_HoldMelee", "m_flStateStartTime", 0x1638, "server.dll"};
inline Offset dash_start{"CCitadel_Ability_HoldMelee", "m_flDashStartTime", 0x163C, "server.dll"};
inline Offset attack_state{"CCitadel_Ability_HoldMelee", "m_eCurrentAttackState", 0x1640, "server.dll"};
inline Offset attack_type{"CCitadel_Ability_HoldMelee", "m_eCurrentAttackType", 0x1644, "server.dll"};
inline Offset air_dir{"CCitadel_Ability_HoldMelee", "m_vAirDashDir", 0x1648, "server.dll"};
inline Offset goal_dir{"CCitadel_Ability_HoldMelee", "m_vGoalDir", 0x1670, "server.dll"};
inline Size hold_melee_size{"CCitadel_Ability_HoldMelee", 0x16A8, "server.dll"};

inline Offset attacks{"CAbilityHoldMelee_VData", "m_mapAttacks", 0x10C8, "server.dll"};
inline Offset min_dash{"CAbilityHoldMelee_VData", "m_flMinDashTime", 0x10F4, "server.dll"};
inline Offset collision_distance{"CAbilityMeleeVData", "m_flCollisionDistance", 0x109C, "server.dll"};
inline Offset heavy_hold{"CAbilityMeleeVData", "m_flHeavyAttackRequiredHoldTime", 0x10A0, "server.dll"};
inline Offset light_max_hold{"CAbilityMeleeVData", "m_flLightAttackMaxHoldTime", 0x10A4, "server.dll"};

inline Size attack_data{"AttackData_t", 0x548, "server.dll"};
inline Offset heavy{"AttackData_t", "bIsHeavyAttack", 0x18, "server.dll"};
inline Offset can_parry{"AttackData_t", "m_bCanBeParried", 0x19, "server.dll"};
inline Offset only_parrier{"AttackData_t", "m_bParryOnlyBlocksParrier", 0x1A, "server.dll"};
inline Offset parry_stuns{"AttackData_t", "m_bParryStunsAttacker", 0x1B, "server.dll"};
inline Offset cone_half_width{"AttackData_t", "m_flTraceConeHalfWidth", 0x24, "server.dll"};
inline Offset wait_ground{"AttackData_t", "m_bWaitForGroundToTrigger", 0xB8, "server.dll"};

// Puddle Punch (Viscous).
inline Offset punch_at{"CCitadel_Ability_Viscous_Telepunch", "m_vecTeleportPosition", 0x1E48, "server.dll"};
inline Offset punch_normal{"CCitadel_Ability_Viscous_Telepunch", "m_vecTeleportPositionNormal", 0x1E54, "server.dll"};
inline Offset punch_state{"CCitadel_Ability_Viscous_Telepunch", "m_eTelepunchState", 0x1E60, "server.dll"};
inline Offset punch_next{"CCitadel_Ability_Viscous_Telepunch", "m_flNextStateTime", 0x1E64, "server.dll"};
inline Offset punch_telegraph{"CCitadel_Ability_Viscous_TelepunchVData", "m_flEnemyPortalTelegraphTime", 0x1558, "server.dll"};
inline Offset punch_self{"CCitadel_Ability_Viscous_TelepunchVData", "m_flSelfPortalTelegraphTime", 0x155C, "server.dll"};
inline Offset punch_windup{"CCitadel_Ability_Viscous_TelepunchVData", "m_flWindupTime", 0x1560, "server.dll"};
inline Offset punch_attack{"CCitadel_Ability_Viscous_TelepunchVData", "m_flAttackTime", 0x1564, "server.dll"};
} // namespace server

} // namespace gk::game::fields
