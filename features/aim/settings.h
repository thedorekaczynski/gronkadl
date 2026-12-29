// features/aim/settings.h - everything the user sets for aim, and the live
// state the aim page shows. The settings are the config's "aim.*" keys.
#pragma once
#include "platform/settings.h"

namespace gk::aim {

// How aim works while it is on. Whether it is on is `enabled`, a switch like
// every other feature's: no separate "armed" step, no "Off" mode.
enum Mode { PSilent, Observe };
enum Point_ { Head, Chest, Pelvis, Closest };
enum Selection { ClosestToCrosshair, LowestHealth, HighestHealth };

// ---- unsafe mode (limits.h) ----
// Without it, the Head aim point, a Hit chance over 75% and headshots over
// 45% of engagements can't be chosen: the menu greys Head out and its
// sliders end at the caps, a key's value too, and pSilent applies the same.
constexpr int kSafeHitChance = 75;       // percent of shots
constexpr float kSafeHeadCeiling = 45;   // percent of engagements
// No key: held on a key it would lock everything again each time it's let go.
inline cfg::Bool unsafe_mode{"aim.unsafe", "Unsafe mode", false,
                             "Unlocks the Head aim point, Hit chance over 75% and headshots over 45%.", cfg::NoBind};
inline int chance_top() { return unsafe_mode ? 100 : kSafeHitChance; }
inline float ceiling_top() { return unsafe_mode ? 100.f : kSafeHeadCeiling; }
inline uint32_t point_locks() { return unsafe_mode ? 0u : 1u << Head; }
inline constexpr char kNeedsUnsafe[] = "Needs Unsafe mode.";

// ---- general ----
// On is on: there's no aim key to hold as well. It ships with no key; bind
// one from its right-click menu (Toggle to flip it, Hold for while it's down).
inline cfg::Bool enabled{"aim.enabled", "Aim", false, "While on, each shot you fire goes onto the target."};
inline cfg::Choice mode{"aim.mode", "Mode", PSilent, {"pSilent", "Observe"},
                        "pSilent aims your shots, not your view. Observe only shows targets."};

// ---- targets ----
inline cfg::Bool heroes{"aim.targets.heroes", "Heroes", true};
inline cfg::Bool troopers{"aim.targets.troopers", "Troopers", false,
                          "Ranked after heroes and Graves' summons, whatever the priority."};
inline cfg::Bool orbs{"aim.targets.orbs", "Soul orbs", false, "Ranked after everything else."};
inline cfg::Bool deadheads{"aim.targets.deadheads", "Deadheads", false,
                           "Graves' Jar of Dead skulls. Ranked after heroes."};
inline cfg::Bool ghouls{"aim.targets.ghouls", "Ghouls", false,
                        "Graves' zombies. Ranked after heroes."};
inline cfg::Bool enemies_only{"aim.enemies_only", "Enemies only", true};
inline cfg::Bool skip_invisible{"aim.skip_invisible", "Skip invisible heroes", true,
                                "Leaves out a hero hidden from you until they show."};
inline cfg::Bool skip_invulnerable{"aim.skip_invulnerable", "Skip what bullets can't hurt", true,
                                   "Leaves out a hero your bullets can't hurt right now."};
inline cfg::Bool visible_only{"aim.visible_only", "Visible only", true,
                              "Needs a visible body part. A blocked or unconfirmed path leaves the shot to you."};
inline cfg::Bool backtrack{"aim.backtrack", "Backtrack", false,
                           "A hero who just went out of sight is shot where they were, up to about 0.1 s ago."};
inline cfg::Choice point{"aim.point", "Aim point", Chest, {"Head", "Chest", "Pelvis", "Nearest bone"},
                         "Nearest bone picks the visible bone closest to the crosshair.", {point_locks, kNeedsUnsafe}};
inline cfg::Choice selection{"aim.selection", "Priority", ClosestToCrosshair,
                             {"Crosshair", "Lowest health", "Highest health"},
                             "How a new target is chosen. Ties on health go by crosshair distance."};
inline cfg::Bool limit_heads{"aim.headshots.limit", "Limit headshots", true,
                             "Per engagement, Head may aim at the chest instead. Always on without Unsafe mode."};
inline cfg::Float head_ceiling{"aim.headshots.ceiling", "Headshot ceiling", 45,
                               {.lo = 0, .hi = 100, .fmt = "%.0f%%", .top = ceiling_top},
                               "How often an engagement may target the head. At most 45% without Unsafe mode."};
inline cfg::Float fov{"aim.fov", "Field of view", 20, {.lo = .1f, .hi = 180, .fmt = "%.1f\xC2\xB0", .log = true},
                      "The full cone: 90\xC2\xB0 reaches 45\xC2\xB0 from the crosshair."};

// ---- overlay ----
inline cfg::Bool show_fov{"aim.overlay.fov", "FOV circle", true};
inline cfg::Color fov_color{"aim.overlay.fov_color", "Circle colour", rgb(0xffffff, .35f)};
inline cfg::Bool show_correction{"aim.overlay.correction", "Correction trail", false,
                                 "Shows how far and which way each shot was turned."};
inline cfg::Color correction_color{"aim.overlay.correction_color", "Trail colour", rgb(0xef3b3b, .9f)};

// ---- feel (pSilent) ----
enum Profile { Legit, Aggressive };
constexpr float smoothing_for(int selected) { return selected == Legit ? 65.f : 0.f; }
inline cfg::Choice profile{"aim.profile", "Profile", Aggressive, {"Legit", "Aggressive"},
                           "Legit eases shots onto the target; Aggressive puts them straight on."};
inline constexpr char chance_help[] =
    "How many shots aim at the target; the rest go just past. Set per profile, at most 75% without Unsafe mode.";
// The default is one Unsafe mode's absence allows, so a reset sticks.
inline cfg::Int legit_chance{"aim.legit.hit_chance", "Hit chance", kSafeHitChance,
                              {.fmt = "%d%%", .top = chance_top}, chance_help};
inline cfg::Int aggressive_chance{"aim.aggressive.hit_chance", "Hit chance", kSafeHitChance,
                                  {.fmt = "%d%%", .top = chance_top}, chance_help};
inline cfg::Int& hit_chance(int selected) { return selected == Legit ? legit_chance : aggressive_chance; }
inline cfg::Bool humanize{"aim.humanize", "Human hand", false,
                          "On Legit: a reaction delay, a shorter first move and a slight tremor."};
inline cfg::Bool retain{"aim.retain", "Keep target while firing", true,
                        "Stays on the target you started a burst on."};

// ---- limit correction (limits.h) ----
// Distances at the target: the same angle allows less on a far target than
// on a near one.
inline cfg::Bool bounds_enabled{"aim.bounds.enabled", "Limit correction", false,
                                "Caps how far a shot is turned off your crosshair, measured at the target's "
                                "distance. A turn past a limit leaves the shot to you."};
inline cfg::Float bounds_x{"aim.bounds.x", "X limit", 100, {.lo = 10, .hi = 500, .fmt = "%.0f u"},
                           "How far a shot may be turned along your line of sight, at the target's distance. "
                           "Lower refuses more."};
inline cfg::Float bounds_y{"aim.bounds.y", "Y limit", 80, {.lo = 10, .hi = 500, .fmt = "%.0f u"},
                           "How far a shot may be turned sideways, at the target's distance. Lower refuses more."};
inline cfg::Float bounds_z{"aim.bounds.z", "Z limit", 80, {.lo = 10, .hi = 500, .fmt = "%.0f u"},
                           "How far a shot may be turned up or down, at the target's distance. Lower refuses more."};
inline cfg::Float bounds_total{"aim.bounds.total", "Total limit", 170, {.lo = 10, .hi = 500, .fmt = "%.0f u"},
                               "How far a shot may be turned in all, at the target's distance. Lower refuses more."};

} // namespace gk::aim
