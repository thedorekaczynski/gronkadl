// features/esp/settings.h - player, trooper, soul orb and Guided Owl ESP
// settings ("esp.*").
#pragma once
#include "features/esp/layout.h"
#include "platform/feature.h"
#include "platform/settings.h"

namespace gk::esp {

// The id is the folder's name: a fault in any file here marks this Failed.
inline Feature feature{"esp", "ESP", "Boxes, health, names and skeletons over heroes; troopers and soul orbs."};

// ---- players ----
inline cfg::Bool enabled{"esp.enabled", "Player ESP", true};
inline cfg::Bool box{"esp.box", "Box", true};
inline cfg::Color box_visible{"esp.color.visible", "Visible", rgb(0xef3b3b)};
inline cfg::Color box_hidden{"esp.color.hidden", "Behind cover", rgb(0xf0a92e, .85f)};
inline cfg::Color box_team{"esp.color.team", "Teammates", rgb(0x3ecf8e, .9f), "Shown unless Enemies only is on."};
inline cfg::Choice box_style{"esp.box.style", "Box style", 0, {"Corners", "Full", "Rounded"}};
inline cfg::Choice box_fit{"esp.box.fit", "Box fit", 0, {"Tight body", "Full bounds"},
                           "Tight body runs from the feet to the top of the head, so it follows crouching. "
                           "Full bounds is the collision hull."};
inline cfg::Bool hero_name{"esp.hero_name", "Hero name", true};
inline cfg::Bool player_name{"esp.player_name", "Player name", false};
inline cfg::Color name_color{"esp.color.name", "Name colour", rgb(0xeceef0)};
inline cfg::Bool health{"esp.health", "Health bar", true};
inline cfg::Bool health_text{"esp.health.text", "Health number", false};
inline cfg::Float health_width{"esp.health.width", "Bar width", 4, {.lo = 1, .hi = 8, .fmt = "%.0f px"}};
inline cfg::Bool skeleton{"esp.skeleton", "Skeleton", false};
inline cfg::Color skeleton_color{"esp.color.skeleton", "Skeleton colour", rgb(0xffffff, .8f)};
inline cfg::Bool portrait{"esp.portrait", "Hero portrait", false, "The hero's picture beside the box."};
inline cfg::Bool abilities{"esp.abilities", "Ability cooldowns", true, "Their abilities, dimmed while on cooldown."};
inline cfg::Bool upgrades{"esp.abilities.upgrades", "Upgrade pips", true,
                          "Under each ability, a mark for each of its three upgrades: lit once bought."};
inline cfg::Bool unspent{"esp.unspent", "Unspent souls", false, "The current spendable balance when known."};
inline cfg::Bool distance{"esp.distance", "Distance", false, "How far the hero is from you, in metres."};
inline cfg::Bool parry_timer{"esp.parry", "Parry cooldown", true, "Shows the remaining time until the next parry."};
inline cfg::Color parry_color{"esp.color.parry", "Parry colour", rgb(0x55d9ff)};
inline cfg::Bool status{"esp.status", "Invulnerable, invisible", true,
                        "A word over the hero while they can't be hurt (Invulnerable, Bullet immune, Spirit immune) "
                        "or are hidden from you (Invisible)."};
inline cfg::Bool enemies_only{"esp.enemies_only", "Enemies only", false};
inline cfg::Bool visible_only{"esp.visible_only", "Only heroes in sight", false};
inline cfg::Float hide_text_below{"esp.hide_text_below", "Hide labels below", 28, {.lo = 0, .hi = 160, .fmt = "%.0f px"},
                                  "Boxes shorter than this lose their labels. Boxes stay at any range."};

// Where each element sits around the box (features/esp/layout): a side and an
// order, 0 nearest. Set by dragging, on the menu preview; never shown
// as a list.
struct Spot { cfg::Choice side; cfg::Int order; };
inline Spot spot[layout::kElements] = {
    {{"esp.layout.health.side", "Health bar side", layout::Left, {"Left", "Right", "Top", "Bottom"}},
     {"esp.layout.health.order", "Health bar order", 0, {.lo = 0, .hi = 9}}},
    {{"esp.layout.hero_name.side", "Hero name side", layout::Top, {"Left", "Right", "Top", "Bottom"}},
     {"esp.layout.hero_name.order", "Hero name order", 0, {.lo = 0, .hi = 9}}},
    {{"esp.layout.player_name.side", "Player name side", layout::Top, {"Left", "Right", "Top", "Bottom"}},
     {"esp.layout.player_name.order", "Player name order", 1, {.lo = 0, .hi = 9}}},
    {{"esp.layout.portrait.side", "Portrait side", layout::Right, {"Left", "Right", "Top", "Bottom"}},
     {"esp.layout.portrait.order", "Portrait order", 0, {.lo = 0, .hi = 9}}},
    {{"esp.layout.abilities.side", "Abilities side", layout::Bottom, {"Left", "Right", "Top", "Bottom"}},
     {"esp.layout.abilities.order", "Abilities order", 0, {.lo = 0, .hi = 9}}},
    // Beside the bar's top, in the lane past it.
    {{"esp.layout.health_number.side", "Health number side", layout::Left, {"Left", "Right", "Top", "Bottom"}},
     {"esp.layout.health_number.order", "Health number order", 1, {.lo = 0, .hi = 9}}},
    // Under the abilities.
    {{"esp.layout.distance.side", "Distance side", layout::Bottom, {"Left", "Right", "Top", "Bottom"}},
     {"esp.layout.distance.order", "Distance order", 1, {.lo = 0, .hi = 9}}},
    // Over the names.
    {{"esp.layout.status.side", "Status side", layout::Top, {"Left", "Right", "Top", "Bottom"}},
     {"esp.layout.status.order", "Status order", 2, {.lo = 0, .hi = 9}}},
    {{"esp.layout.parry.side", "Parry side", layout::Top, {"Left", "Right", "Top", "Bottom"}},
     {"esp.layout.parry.order", "Parry order", 3, {.lo = 0, .hi = 9}}},
    {{"esp.layout.unspent.side", "Unspent souls side", layout::Bottom, {"Left", "Right", "Top", "Bottom"}},
     {"esp.layout.unspent.order", "Unspent souls order", 4, {.lo = 0, .hi = 9}}},
};
static_assert(sizeof spot / sizeof spot[0] == layout::kElements, "a saved spot for every element");

// ---- troopers and soul orbs ----
inline cfg::Bool troopers{"esp.troopers", "Troopers", false};
inline cfg::Color trooper_color{"esp.color.trooper", "Trooper colour", rgb(0x4d9bf0)};
inline cfg::Bool orbs{"esp.orbs", "Air orbs", false, "The soul orbs that float up: shoot one to secure or deny it."};
inline cfg::Color orb_color{"esp.color.orb", "Air orb colour", rgb(0x8be9ff)};
inline cfg::Bool soul_drops{"esp.soul_drops", "Dropped souls", false, "Show the soul count on bags dropped by players on either team."};
inline cfg::Color drop_color{"esp.color.soul_drop", "Dropped souls colour", rgb(0x83efd4)};
inline cfg::Bool ground_orbs{"esp.ground_orbs", "Ground orbs", false,
                             "The souls a trooper leaves on the ground: its team collects them by walking close."};
inline cfg::Bool own_ground{"esp.ground_orbs.own", "Our team only", true, "Hide enemy and unassigned ground orbs."};
inline cfg::Color ground_orb_color{"esp.color.ground_orb", "Ground orb colour", rgb(0xf2c94c)};
inline cfg::Choice orb_style{"esp.orbs.style", "Orb marker", 3, {"Box", "Corners", "Cross", "Dot"},
                             "Dot is a small mark with no box: the quietest."};
inline cfg::Float orb_range{"esp.orbs.range", "Range", 3000, {.lo = 500, .hi = 12000, .fmt = "%.0f u", .step = 100},
                             "Orbs further away than this aren't drawn."};

// ---- abilities in the world ----
inline cfg::Bool owl{"esp.owl", "Guided Owl", false, "Grey Talon's ultimate in flight: where the owl is."};
inline cfg::Color owl_color{"esp.color.owl", "Owl colour", rgb(0xff7a45)};

} // namespace gk::esp
