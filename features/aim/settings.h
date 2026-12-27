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

// ---- general ----
// On is on: there's no aim key to hold as well. It ships with no key; bind
// one from its right-click menu (Toggle to flip it, Hold for while it's down).
inline cfg::Bool enabled{"aim.enabled", "Aim", false, "While on, each shot you fire goes onto the target."};
inline cfg::Choice mode{"aim.mode", "Mode", PSilent, {"pSilent", "Observe"},
                        "pSilent puts your shots on the target and leaves your view where it is; Observe picks "
                        "targets and shows them, but never corrects."};

// ---- targets ----
inline cfg::Bool heroes{"aim.targets.heroes", "Heroes", true};
inline cfg::Bool troopers{"aim.targets.troopers", "Troopers", false,
                          "Ranked after heroes and Graves' summons, whatever the priority."};
inline cfg::Bool orbs{"aim.targets.orbs", "Soul orbs", false, "Ranked after everything else."};
inline cfg::Bool deadheads{"aim.targets.deadheads", "Deadheads", false,
                           "The skulls Graves' Jar of Dead sends after you. Ranked after heroes."};
inline cfg::Bool ghouls{"aim.targets.ghouls", "Ghouls", false,
                        "The zombies Graves raises with Borrowed Decree and Grasping Hands. Ranked after heroes."};
inline cfg::Bool enemies_only{"aim.enemies_only", "Enemies only", true};
inline cfg::Bool skip_invisible{"aim.skip_invisible", "Skip invisible heroes", true,
                                "Leaves out a hero hidden from you (Shadow Weave, Smoke Bomb, an invisibility item) "
                                "until they show."};
inline cfg::Bool skip_invulnerable{"aim.skip_invulnerable", "Skip what bullets can't hurt", true,
                                   "Leaves out a hero your bullets can't hurt right now: invulnerable, immune to "
                                   "bullets or out of the game."};
inline cfg::Bool visible_only{"aim.visible_only", "Visible only", true,
                              "Checks for a visible body part, then checks the predicted hit from both the camera "
                              "and your hero. A blocked or unconfirmed path leaves the shot to you."};
inline cfg::Bool backtrack{"aim.backtrack", "Backtrack", false,
                           "A hero who has just gone out of sight is shot where they were still in sight, up to "
                           "about a tenth of a second ago (less at a higher ping), and the server judges the shot "
                           "there."};
inline cfg::Choice point{"aim.point", "Aim point", Head, {"Head", "Chest", "Pelvis", "Nearest bone"},
                         "The bone aimed at. Nearest bone picks the visible bone closest to the crosshair."};
inline cfg::Choice selection{"aim.selection", "Priority", ClosestToCrosshair,
                             {"Crosshair", "Lowest health", "Highest health"},
                             "How a new target is chosen: closest to the crosshair, or by health. Equal health falls back to crosshair distance."};
inline cfg::Bool limit_heads{"aim.headshots.limit", "Limit headshots", false,
                             "Decides per engagement whether the head may be targeted; otherwise Head aims at the chest."};
inline cfg::Float head_ceiling{"aim.headshots.ceiling", "Headshot ceiling", 45, {.lo = 0, .hi = 100, .fmt = "%.0f%%"},
                               "How often an engagement may target the head."};
inline cfg::Float fov{"aim.fov", "Field of view", 20, {.lo = .1f, .hi = 180, .fmt = "%.1f\xC2\xB0", .log = true},
                      "The full cone: 90\xC2\xB0 reaches 45\xC2\xB0 from the crosshair."};

// ---- overlay ----
inline cfg::Bool show_fov{"aim.overlay.fov", "FOV circle", true};
inline cfg::Color fov_color{"aim.overlay.fov_color", "Circle colour", rgb(0xffffff, .35f)};
inline cfg::Bool show_correction{"aim.overlay.correction", "Correction trail", false,
                                 "Draws the last corrections as short strokes from the crosshair: "
                                 "how far and which way each shot was turned, fading out."};
inline cfg::Color correction_color{"aim.overlay.correction_color", "Trail colour", rgb(0xef3b3b, .9f)};

// ---- feel (pSilent) ----
enum Profile { Legit, Aggressive };
constexpr float smoothing_for(int selected) { return selected == Legit ? 65.f : 0.f; }
inline cfg::Choice profile{"aim.profile", "Profile", Aggressive, {"Legit", "Aggressive"},
                           "Legit eases your shots onto the target. Aggressive puts them straight on. Either way every "
                           "click fires the moment you make it. Each profile keeps its own Hit chance."};
inline constexpr char chance_help[] =
    "How many of your shots aim at the target. At 70%, 3 shots in 10 go just past it on purpose. "
    "Spread and movement change the real hit rate. Each profile keeps its own value.";
inline cfg::Int legit_chance{"aim.legit.hit_chance", "Hit chance", 100, {.fmt = "%d%%"}, chance_help};
inline cfg::Int aggressive_chance{"aim.aggressive.hit_chance", "Hit chance", 100, {.fmt = "%d%%"}, chance_help};
inline cfg::Int& hit_chance(int selected) { return selected == Legit ? legit_chance : aggressive_chance; }
inline cfg::Bool humanize{"aim.humanize", "Human hand", false,
                          "On Legit, add a reaction delay, a shorter first movement and a slight tremor."};
inline cfg::Bool retain{"aim.retain", "Keep target while firing", true,
                        "Stays on the target you started a burst on, even when another comes closer to the crosshair."};

} // namespace gk::aim
