// features/abilities/settings.h - the ability assists' settings.
//
// Everything is per ability, on its card on its hero's page: nothing is
// shared between abilities or heroes. Every ability that can be assisted has
// a switch ("abilities.<id>.on"); an aimed one also its mode and its own
// aiming ("abilities.<id>.cone" and the rest, the Aimed block below); a few
// have modes of their own (Assassinate, Stone Form). A setting follows its
// ability, not the slot: Silver's werewolf abilities have their own, and a
// copied ultimate (Sinclair's) uses its owner's.
//
// A hero's own extras are "vindicta.*", "haze.*", "talon.*", "ivy.*".
#pragma once
#include "game/kit.h"
#include "platform/settings.h"
#include <string>

namespace gk::abilities {

// An aimed ability's mode.
enum Aiming : int { Silent, Steer, Wait };
enum Request : int { RequestPress, RequestHold };
// Where on the hero an aimed cast goes (a ground cast always goes to the feet).
enum AimPoint : int { AimHead, AimChest, AimPelvis };
// Shiv's Killing Blow: pSilent aims your press at an enemy it executes; Auto
// kill casts it by itself on one in range.
enum Blow : int { BlowSilent, BlowAuto };
// Vindicta's Assassinate: Trigger fires while you are scoped on a target the
// charge kills; pSilent aims the shot at a target in the cone; Dynamic aims
// your shot like pSilent and fires by itself at any target in the cone the
// charge kills.
enum Snipe : int { SnipeTrigger, SnipeSilent, SnipeDynamic };
// Who a pSilent or Dynamic shot goes to among the enemies in the cone.
enum SnipePriority : int { SnipeNearest, SnipeLowest };
// Ivy's Stone Form has no mode: while it's on and you're in Stone Form, it
// moves you over the target. "Only while I hold 3" is a Hold bind on its
// switch (binds never consume their key, so the game still casts).
enum StoneTarget : int { StoneClosest, StoneCrosshair };

// An aimed ability's own aiming, all of it under "abilities.<id>.".
struct Aimed {
    explicit Aimed(const game::kit::Ability& a);
    // The paths first: the settings keep pointers to them.
    std::string p_visible, p_cone, p_point, p_circle, p_color, p_sure, p_request, p_timeout, p_cancel,
        p_response, p_speed, p_alignment, p_yaw, p_ready, p_ready_kills;
    cfg::Bool visible_only;   // only what line of sight confirms (combat/sight, Refuse)
    cfg::Float cone;          // degrees around the crosshair a target may be in
    cfg::Choice point;        // AimPoint: where on the hero it goes
    cfg::Bool circle;         // the cone drawn while its cast waits or goes out
    cfg::Color color;
    cfg::Bool sure;           // a projectile: cast only when nothing the target does takes it out (combat/sure)
    cfg::Choice request;      // Request: Press and queue, or Hold
    cfg::Int timeout;         // ms a Press request waits for a target
    cfg::Float cancel;        // degrees of pulling away that drop a waiting request
    cfg::Float response;      // Steer camera: ms to most of the way there
    cfg::Float speed;         // Steer camera: degrees a second at most
    cfg::Float alignment;     // Wait and Steer: degrees from the point that count as on it
    cfg::Bool yaw_only;       // pSilent and Steer turn only yaw; the cast waits for your pitch
    // Its icon in green over an enemy while a cast now would land on them
    // (marks.cpp): ready, in range and sight, and sure with Sure hits only.
    // Its own switch: it shows with the assist off too.
    cfg::Bool ready;
    cfg::Bool ready_kills;    // ...and only while its Damage, after resist and barrier, kills
};

struct Assist {
    cfg::Bool* on;               // "abilities.<id>.on", labelled with the ability's name
    cfg::Choice* mode;           // "abilities.<id>.mode"; null for an ability with no modes
    Aimed* aimed = nullptr;      // an aimed ability with the shared modes; null for one with its own
};
// An ability's assist, or null when nothing can assist it (passives, most
// abilities cast around the caster). The menu lists only abilities with one.
const Assist* assist_of(const game::kit::Ability& a);
inline bool assisted(const game::kit::Ability& a) { return assist_of(a) != nullptr; }

// ---- an ability's own ----
extern cfg::Bool needles_allies, needles_status;
extern cfg::Float snipe_cone;      // pSilent: degrees around the crosshair a target may be in
extern cfg::Bool snipe_draw;       // pSilent, scoped: the cone replaces aim's FOV circle
extern cfg::Color snipe_color;
extern cfg::Choice snipe_priority; // pSilent and Dynamic: SnipePriority
extern cfg::Bool snipe_auto;       // Trigger and pSilent: fires by itself once lethal (Dynamic always does)
extern cfg::Float snipe_margin;    // HP on top of theirs the shot must deal
extern cfg::Bool snipe_esp;        // indicator: the charge needed to kill
extern cfg::Float snipe_range;     // metres: drawn only on enemies this close
extern cfg::Bool owl_esp;         // indicator: a Guided Owl would kill them now
extern cfg::Bool owl_wide;         // ...anywhere on the map
extern cfg::Float owl_range;       // metres, when not map-wide
extern cfg::Bool owl_distance;
extern cfg::Float owl_buffer;
extern cfg::Bool owl_notify;       // a notice when someone becomes lethal to the owl
extern cfg::Bool blow_esp;         // indicator: Killing Blow would execute them
extern cfg::Choice stone_target;   // StoneTarget: the closest enemy, or the one nearest the crosshair
extern cfg::Float stone_range;     // units along the ground: no enemy farther is picked
extern cfg::Float stone_strength;
// Stone Form's dodge is the dodge feature's (features/dodge/settings.h).

} // namespace gk::abilities
