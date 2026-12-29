// features/parry/settings.h - auto parry's settings ("parry.*") and its
// health. What it saw and did is the Developer page's (probes, Parry).
#pragma once
#include "platform/feature.h"
#include "platform/settings.h"

namespace gk::parry {

inline Feature feature{"parry", "Auto parry", "Parries melee that will connect."};

inline cfg::Bool enabled{"parry.enabled", "Auto parry", false,
                         "Parries incoming melee hits. Your own parry key takes priority."};
enum LightMode { LightOff, LightSwing };
class LightChoice final : public cfg::Choice {
public:
    LightChoice()
        : Choice("parry.light", "Light melee", LightSwing, {"Off", "On its swing"},
                 "When the parry goes up for a light melee.") {
        helps[LightSwing] = "Parries as the light swings. A heavy waits for its own contact.";
    }
    bool parse(std::string_view value) override {
        // A switch's saved value, or the press option this choice no longer
        // has: both parry on the swing when on.
        const bool on = value == "true" || value == "on" || value == "From its press" || value == "2";
        if (!on && value != "false" && value != "off") return cfg::Choice::parse(value);
        set(on ? LightSwing : LightOff);
        return true;
    }
};
inline LightChoice light_melee;
// Counterspell presses the parry too, but answers abilities and items: it
// is set on Combat / Dodge (features/dodge/settings.h).
inline cfg::Bool puddle_punch{"parry.puddle_punch", "Puddle Punch", true,
                              "Parry when Viscous's punch will reach you through the portal."};

} // namespace gk::parry
