// features/abilities/settings.h - the ability assists' settings.
//
// Every ability that can be assisted has a switch and a mode
// ("abilities.<id>.on", ".mode", built from game/kit), shown in its own card on
// its hero's page. Most abilities are aimed (pSilent, Steer camera, Wait for
// crosshair); a few have modes of their own (Assassinate, Stone Form). A
// setting follows its ability, not the slot: Silver's werewolf abilities have
// their own, and a copied ultimate (Sinclair's) uses its owner's.
//
// Shared settings are "assist.*"; an ability's own "vindicta.*", "haze.*",
// "ivy.*".
#pragma once
#include "game/kit.h"
#include "platform/settings.h"

namespace gk::abilities {

// ---- shared ----
extern cfg::Bool assist;          // the master switch: nothing is assisted or drawn without it
extern cfg::Bool visible_only;    // targets only what line of sight confirms (combat/sight, Refuse)
extern cfg::Choice request;       // Press and queue / Hold until cast
extern cfg::Float cone;           // degrees around the crosshair a target may be in
extern cfg::Int timeout;          // ms a queued cast waits for a target
extern cfg::Float cancel;         // degrees of pulling away that drop the request
extern cfg::Bool prediction;      // the lead marker for projectile casts
extern cfg::Bool yaw_only;        // Steer camera leaves pitch alone
extern cfg::Float response, speed, alignment;   // Steer camera's motion
extern cfg::Float indicator_range;   // metres: lethal indicators only on enemies this close

// ---- each assisted ability: a switch and a mode ----
// An aimed ability's mode.
enum Aiming : int { Silent, Steer, Wait };
// Vindicta's Assassinate: Trigger fires while you are scoped on a target the
// charge kills; pSilent aims the shot at a target in the cone.
enum Snipe : int { SnipeTrigger, SnipeSilent };
// Ivy's Stone Form has no mode: while it's on and you're in Stone Form, it
// moves you over the target. "Only while I hold 3" is a Hold bind on its
// switch (binds never consume their key, so the game still casts).
enum StoneTarget : int { StoneClosest, StoneCrosshair };

struct Assist {
    cfg::Bool* on;      // "abilities.<id>.on", labelled with the ability's name
    cfg::Choice* mode;  // "abilities.<id>.mode"; null for an ability with no modes
};
// An ability's assist, or null when nothing can assist it (passives, most
// abilities cast around the caster). The menu lists only abilities with one.
const Assist* assist_of(const game::kit::Ability& a);
inline bool assisted(const game::kit::Ability& a) { return assist_of(a) != nullptr; }

// ---- an ability's own ----
extern cfg::Float snipe_cone;      // pSilent: degrees around the crosshair a target may be in
extern cfg::Bool snipe_draw;       // pSilent, scoped: the cone replaces aim's FOV circle
extern cfg::Color snipe_color;
extern cfg::Bool snipe_auto;       // pSilent: fires by itself once lethal
extern cfg::Bool snipe_wait;       // a shot you fire waits until it kills
extern cfg::Float snipe_margin;    // HP on top of theirs the shot must deal
extern cfg::Int snipe_dwell;       // ms a target must stay lethal before the shot
extern cfg::Bool snipe_esp;        // indicator: the charge needed to kill
extern cfg::Bool dagger_esp;       // indicator: a ready dagger would kill
extern cfg::Float dagger_margin;
extern cfg::Bool owl_esp;          // indicator: a Guided Owl would kill them now
extern cfg::Bool owl_wide;         // ...anywhere on the map, past the indicator range
extern cfg::Bool owl_notify;       // a notice when someone becomes lethal to the owl
extern cfg::Choice stone_target;   // StoneTarget: the closest enemy, or the one nearest the crosshair
extern cfg::Float stone_range;     // units along the ground: no enemy farther is picked
extern cfg::Float stone_strength, stone_lead;

} // namespace gk::abilities
