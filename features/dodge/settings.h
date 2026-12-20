// Dash and per-hero defenses. Keep the guard order in sync with the picker.
#pragma once
#include "platform/feature.h"
#include "platform/settings.h"

namespace gk::dodge {

inline Feature feature{"dodge", "Dash dodge",
                       "Dashes clear of incoming shots and predicted impact areas."};

inline cfg::Bool dash{"dodge.dash", "Dash out of the way", false,
                      "Dash when staying on your path would get you hit and a dash can clear the attack. "
                      "Timing depends on the distance to safety and your dash speed."};
inline cfg::Int dash_keep{"dodge.dash.keep", "Keep stamina", 0, {.lo = 0, .hi = 3, .fmt = "%d"},
                          "Dashes only while this much stamina would be left after it, for your own movement."};
inline cfg::Text dash_on{"dodge.dash.on", "Also dashed from", "",
                         "Enemy abilities and items dashed from though they don't disable and aren't ultimates: "
                         "their icons, clicked on the card."};
inline cfg::Text dash_off{"dodge.dash.off", "Never dashed from", "",
                          "Enemy abilities and items never dashed from: their icons, clicked on the card."};

// Ivy's Stone Form: cast by itself against what its invulnerability stops.
inline cfg::Bool stone{"ivy.dodge", "Ivy auto dodge", false,
                       "Cast Stone Form before a selected hit. Timing depends on the incoming attack and landing."};
inline cfg::Text stone_on{"ivy.dodge.on", "Also dodged", "",
                          "Enemy abilities and items dodged though they don't disable and aren't ultimates: their "
                          "icons, clicked on the card."};
inline cfg::Text stone_off{"ivy.dodge.off", "Never dodged", "",
                           "Enemy abilities and items never dodged: their icons, clicked on the card."};

// Mirage's Dust Devil: ridden out by itself against what its invulnerability
// stops.
inline cfg::Bool devil{"mirage.dodge", "Mirage auto dodge", false,
                       "Cast Dust Devil before a selected hit. Obstacles can shorten the trip."};
inline cfg::Text devil_on{"mirage.dodge.on", "Also dodged", "",
                          "Enemy abilities and items dodged though they don't disable and aren't ultimates: their "
                          "icons, clicked on the card."};
inline cfg::Text devil_off{"mirage.dodge.off", "Never dodged", "",
                           "Enemy abilities and items never dodged: their icons, clicked on the card."};

inline cfg::Bool shadow{"yamato.dodge", "Yamato auto dodge", false,
                        "Spends your ultimate to block a hit during the transformation channel."};
inline cfg::Text shadow_on{"yamato.dodge.on", "Also dodged", "", "Extra attacks to answer."};
inline cfg::Text shadow_off{"yamato.dodge.off", "Never dodged", "", "Attacks to leave alone."};

inline cfg::Bool calico{"calico.dodge", "Calico auto dodge", false, "Spends your ultimate to disappear during the hit."};
inline cfg::Text calico_on{"calico.dodge.on", "Also dodged", "", "Extra attacks to answer."};
inline cfg::Text calico_off{"calico.dodge.off", "Never dodged", "", "Attacks to leave alone."};

inline cfg::Bool pocket{"pocket.dodge", "Pocket auto dodge", false, "Enters the satchel after its cast delay. Another action can end it early."};
inline cfg::Text pocket_on{"pocket.dodge.on", "Also dodged", "", "Extra attacks to answer."};
inline cfg::Text pocket_off{"pocket.dodge.off", "Never dodged", "", "Attacks to leave alone."};

inline cfg::Bool dynamo{"dynamo.dodge", "Dynamo auto dodge", false,
                        "Casts Quantum Entanglement before a selected hit: nothing lands while it lasts, and you can't "
                        "act. It carries you toward your aim."};
inline cfg::Text dynamo_on{"dynamo.dodge.on", "Also dodged", "", "Extra attacks to answer."};
inline cfg::Text dynamo_off{"dynamo.dodge.off", "Never dodged", "", "Attacks to leave alone."};

inline cfg::Bool mina{"mina.dodge", "Mina auto dodge", false, "Flies toward your aim. Pick a valid destination."};
inline cfg::Text mina_on{"mina.dodge.on", "Also dodged", "", "Extra attacks to answer."};
inline cfg::Text mina_off{"mina.dodge.off", "Never dodged", "", "Attacks to leave alone."};

// Each guard dodge's settings, by its ability (features/combat/guards), and
// the line its card says it does.
struct GuardSet {
    const char* id;
    cfg::Bool& on;
    cfg::Text& also;
    cfg::Text& never;
    const char* does;
};
inline const GuardSet kGuardSets[] = {
    {"citadel_ability_tengu_stone_form", stone, stone_on, stone_off,
     "Time Stone Form to block the selected attacks just before impact."},
    {"mirage_tornado", devil, devil_on, devil_off,
     "Time Dust Devil so its travel overlaps the incoming hit."},
    {"citadel_ability_infinity_slash", shadow, shadow_on, shadow_off,
     "Spends your ultimate. Only the transformation channel protects you."},
    {"ability_nano_shadow_pulse", calico, calico_on, calico_off,
     "Spends your ultimate to disappear during the hit."},
    {"synth_pulse", pocket, pocket_on, pocket_off,
     "Enters the satchel after its cast delay. Another action can end it early."},
    {"citadel_ability_void_sphere", dynamo, dynamo_on, dynamo_off,
     "Nothing lands while it lasts, and you can't act. Carries you toward your aim."},
    {"ability_vampirebat_batblink", mina, mina_on, mina_off,
     "Flies toward your aim. Pick a valid destination."},
};
inline constexpr int kGuardSetCount = int(sizeof kGuardSets / sizeof kGuardSets[0]);

} // namespace gk::dodge
