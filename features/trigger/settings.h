// features/trigger/settings.h - trigger's settings ("trigger.*"), its health
// and what it is doing, handed from the worker to the page through a Triple.
#pragma once
#include "platform/feature.h"
#include "platform/settings.h"
#include "platform/snapshot.h"
#include <windows.h>   // VK_*

namespace gk::trigger {

inline Feature feature{"trigger", "Trigger", "Clicks when a target is under the crosshair."};

// One switch: on means it clicks. No separate "armed" step.
inline cfg::Bool enabled{"trigger.enabled", "Trigger", false, "Clicks when a target is already under the crosshair."};
inline cfg::Bool heroes{"trigger.targets.heroes", "Heroes", false};
inline cfg::Bool troopers{"trigger.targets.troopers", "Troopers", false};
inline cfg::Bool orbs{"trigger.targets.orbs", "Soul orbs", true};
inline cfg::Bool visible_only{"trigger.visible_only", "Visible only", true,
                              "Clicks only when the game's line-of-sight trace reaches the target along your "
                              "crosshair. Off, a target lined up behind a wall is clicked too."};
inline cfg::Bool skip_invisible{"trigger.skip_invisible", "Skip invisible heroes", true,
                                "Doesn't click on a hero hidden from you until they show."};
inline cfg::Bool skip_invulnerable{"trigger.skip_invulnerable", "Skip what bullets can't hurt", true,
                                   "Doesn't click on a hero your bullets can't hurt right now: invulnerable, immune "
                                   "to bullets or out of the game."};
inline cfg::Bool lead{"trigger.lead", "Lead moving targets", true,
                      "Clicks when the bullet you'd fire now meets the target: your gun's bullet speed and drop, "
                      "the target's movement stepped forward. Off, it clicks on where the target is."};
inline cfg::Bool require_key{"trigger.require_key", "Only while a key is held", false};
inline cfg::Key key{"trigger.key", "Trigger key", VK_XBUTTON1};   // Mouse 4
inline cfg::Int interval{"trigger.interval_ms", "Click interval", 90, {.lo = 20, .hi = 500, .fmt = "%d ms"},
                          "The shortest time between two clicks."};
inline cfg::Float region{"trigger.region", "Target region", .75f, {.lo = .2f, .hi = 1, .fmt = "%.2f"},
                         "How much of the target's box counts as on target."};

struct Live {
    double time = 0;               // gk::now() of the last tick; 0 = none yet
    const char* state = "Idle";    // string literals only
    char target[24]{};             // under the crosshair, "" for nothing
    long clicks = 0;
};
inline Triple<Live> live;          // writer: the worker (trigger.cpp); reader: the render thread

} // namespace gk::trigger
