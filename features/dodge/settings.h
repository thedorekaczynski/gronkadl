// features/dodge/settings.h - the dodges' settings: the dash, any hero
// ("dodge.dash.*"), Ivy's Stone Form ("ivy.dodge.*") and Mirage's Dust
// Devil ("mirage.dodge.*"). What each saw and did is the Developer page's
// (Probes / Abilities: Dash dodge, Stone Form dodge, Dust Devil dodge).
#pragma once
#include "platform/feature.h"
#include "platform/settings.h"

namespace gk::dodge {

inline Feature feature{"dodge", "Dash dodge",
                       "Dashes out of an enemy ability flying straight at you, the way that keeps it farthest off."};

inline cfg::Bool dash{"dodge.dash", "Dash out of the way", false,
                      "Any hero: dashes out of an enemy ability or item flying straight at you (Grapple Arm, Sleep "
                      "Dagger) just before it lands, forward, back, to a side or a diagonal: whichever keeps it "
                      "farthest from you. Only when a dash gets you out of it, and you have the stamina. The framed "
                      "icons below are the ones it dashes from."};
inline cfg::Int dash_early{"dodge.dash.early_ms", "Dash before it lands", 300,
                           {.lo = 120, .hi = 800, .fmt = "%d ms", .step = 20},
                           "How long before the hit the dash goes. Earlier gets you farther out of its way; later "
                           "leaves the caster less time to aim again."};
inline cfg::Int dash_keep{"dodge.dash.keep", "Keep stamina", 0, {.lo = 0, .hi = 3, .fmt = "%d"},
                          "Dashes only while this much stamina would be left after it, for your own movement."};
inline cfg::Text dash_on{"dodge.dash.on", "Also dashed from", "",
                         "Enemy abilities and items dashed from though they don't disable and aren't ultimates: "
                         "their icons, clicked on the card."};
inline cfg::Text dash_off{"dodge.dash.off", "Never dashed from", "",
                          "Enemy abilities and items never dashed from: their icons, clicked on the card."};

// Ivy's Stone Form: cast by itself against what its invulnerability stops.
inline cfg::Bool stone{"ivy.dodge", "Dodge with Stone Form", false,
                       "Casts Stone Form by itself just before an enemy ability or item lands on you that its "
                       "invulnerability stops. The framed icons below are the ones it dodges: ultimates and "
                       "anything that stuns, sleeps, silences, lifts, pulls, roots or hexes, unless you click "
                       "them. Invulnerability starts as you press and lasts until a little after you land."};
inline cfg::Int stone_early{"ivy.dodge.early_ms", "Cast early by", 150, {.lo = 30, .hi = 600, .fmt = "%d ms"},
                            "How long before the hit Stone Form goes up. Earlier is safer against a hit that comes "
                            "sooner than forecast; later leaves more of its invulnerability for what follows."};
inline cfg::Text stone_on{"ivy.dodge.on", "Also dodged", "",
                          "Enemy abilities and items dodged though they don't disable and aren't ultimates: their "
                          "icons, clicked on the card."};
inline cfg::Text stone_off{"ivy.dodge.off", "Never dodged", "",
                           "Enemy abilities and items never dodged: their icons, clicked on the card."};

// Mirage's Dust Devil: ridden out by itself against what its invulnerability
// stops.
inline cfg::Bool devil{"mirage.dodge", "Dodge with Dust Devil", false,
                       "Casts Dust Devil by itself just before an enemy ability or item lands on you that its "
                       "invulnerability stops. You are invulnerable and unstoppable while it carries you 20 m the "
                       "way you face. The framed icons below are the ones it dodges: ultimates and anything that "
                       "stuns, sleeps, silences, lifts, pulls, roots or hexes, unless you click them."};
inline cfg::Int devil_early{"mirage.dodge.early_ms", "Cast early by", 80, {.lo = 20, .hi = 400, .fmt = "%d ms"},
                            "How long before the hit Dust Devil starts carrying you. Its cover lasts under a second, "
                            "so this stays short."};
inline cfg::Text devil_on{"mirage.dodge.on", "Also dodged", "",
                          "Enemy abilities and items dodged though they don't disable and aren't ultimates: their "
                          "icons, clicked on the card."};
inline cfg::Text devil_off{"mirage.dodge.off", "Never dodged", "",
                           "Enemy abilities and items never dodged: their icons, clicked on the card."};

// Each guard dodge's settings, by its ability (features/combat/guards), and
// the line its card says it does.
struct GuardSet {
    const char* id;
    cfg::Bool& on;
    cfg::Int& early;
    cfg::Text& also;
    cfg::Text& never;
    const char* does;
};
inline const GuardSet kGuardSets[] = {
    {"citadel_ability_tengu_stone_form", stone, stone_early, stone_on, stone_off,
     "Turns to stone just before something its invulnerability stops lands on you."},
    {"mirage_tornado", devil, devil_early, devil_on, devil_off,
     "Rides a Dust Devil out just before something lands: invulnerable and unstoppable for the trip."},
};
inline constexpr int kGuardSetCount = int(sizeof kGuardSets / sizeof kGuardSets[0]);

} // namespace gk::dodge
