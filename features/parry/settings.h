// features/parry/settings.h - auto parry's settings ("parry.*") and its
// health. What it saw and did is the Developer page's (probes, Parry).
#pragma once
#include "platform/feature.h"
#include "platform/settings.h"

namespace gk::parry {

inline Feature feature{"parry", "Auto parry", "Parries melee that will connect."};

inline cfg::Bool enabled{"parry.enabled", "Auto parry", false,
                         "Parries incoming melee hits. Your own parry key takes priority."};
enum LightMode { LightOff, LightSwing, LightPress };
class LightChoice final : public cfg::Choice {
public:
    LightChoice()
        : Choice("parry.light", "Light melee", LightPress, {"Off", "On its swing", "From its press"},
                 "When the parry goes up for a light melee.") {
        helps[LightSwing] = "Waits for the swing, which often leaves no time to parry.";
        helps[LightPress] = "Parries as a close enemy presses melee. A heavy from that press finds it spent.";
    }
    bool parse(std::string_view value) override {
        // A switch's saved value: on parries from the press.
        const bool on = value == "true" || value == "on";
        if (!on && value != "false" && value != "off") return cfg::Choice::parse(value);
        set(on ? LightPress : LightOff);
        return true;
    }
};
inline LightChoice light_melee;
inline cfg::Bool spells{"parry.counterspell", "Counterspell", false,
                        "Times a parry for tracked abilities and items, like Knockdown and Decay."};
inline cfg::Bool puddle_punch{"parry.puddle_punch", "Puddle Punch", true,
                              "Parry when Viscous's punch will reach you through the portal."};

} // namespace gk::parry
