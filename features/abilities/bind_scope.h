#pragma once
#include "game/kit.h"
#include "game/world.h"
#include <string_view>

namespace gk::abilities {

constexpr bool dedicated(std::string_view id) {
    return id == "ability_sleep_dagger" || id == "citadel_ability_hornet_snipe" ||
           id == "citadel_ability_shiv_killing_blow" || id == "citadel_ability_tengu_stone_form" ||
           id == "ability_nurse_healing_needles";
}

// Shared by the bind evaluator and its HUD. The selected menu page may
// belong to a different hero from the one the player controls.
inline bool bind_applies(std::string_view path, std::string_view playing) {
    if (path.starts_with("abilities.")) {
        path.remove_prefix(sizeof("abilities.") - 1);
        const auto id = path.substr(0, path.find('.'));
        if (!dedicated(id)) return false;
        for (const auto& h : game::kit::heroes()) {
            if (playing != h.name) continue;
            for (const auto& a : game::kit::kit_of(h))
                if (id == a.id) return true;
            break;
        }
        return false;
    }
    constexpr struct Scope { std::string_view prefix, hero; } scopes[] = {
        {"ivy.", "Ivy"}, {"mirage.", "Mirage"}, {"calico.", "Calico"}, {"yamato.", "Yamato"},
        {"pocket.", "Pocket"}, {"dynamo.", "Dynamo"}, {"mina.", "Mina"}, {"talon.", "Grey Talon"},
        {"vindicta.", "Vindicta"}, {"shiv.", "Shiv"},
    };
    for (auto scope : scopes)
        if (path.starts_with(scope.prefix)) return playing == scope.hero;
    return true;
}

inline bool bind_applies(const char* path, const game::World& world) {
    return bind_applies(path, world.in_match && world.local.valid ? world.local.hero : "");
}

} // namespace gk::abilities
