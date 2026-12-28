// features/parry/settings.h - auto parry's settings ("parry.*") and its
// health. What it saw and did is the Developer page's (probes, Parry).
#pragma once
#include "platform/feature.h"
#include "platform/settings.h"

namespace gk::parry {

inline Feature feature{"parry", "Auto parry", "Parries melee that will connect."};

inline cfg::Bool enabled{"parry.enabled", "Auto parry", false,
                         "Parries incoming melee hits. Your own parry key takes priority."};
class LightSetting final : public cfg::Bool {
public:
    using cfg::Bool::Bool;
    bool parse(std::string_view value) override {
        // Both saved choices that enabled lights now wait for a swing.
        if (value == "From its press" || value == "On its swing" || value == "2") {
            set(true);
            return true;
        }
        return cfg::Bool::parse(value);
    }
};
inline LightSetting light_melee{"parry.light", "Light melee", true,
                                "Wait for a light swing before parrying. A quick hit can leave too little time."};
inline cfg::Bool spells{"parry.counterspell", "Counterspell", false,
                        "Times a parry for tracked abilities and items, like Knockdown and Decay."};
inline cfg::Bool puddle_punch{"parry.puddle_punch", "Puddle Punch", true,
                              "Parry when Viscous's punch will reach you through the portal."};

} // namespace gk::parry
