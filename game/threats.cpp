#include "game/threats.h"
#include "game/threats.generated.h"
#include <cstdio>
#include <cstring>

namespace gk::game::threats {
namespace {
constexpr int kCount = (int)(sizeof data::kThreats / sizeof data::kThreats[0]);
}

const Threat* all(int& count) {
    count = kCount;
    return data::kThreats;
}

float most_dash_cut() { return data::kMostDashCut; }
const Fencer& fencer() { return data::kFencer; }

float dash_cut(uint32_t ability, bool self) {
    for (const auto& source : data::kDashSources)
        if (source.token == ability && source.self == self) return source.cut;
    return 0;
}

const Threat* by_id(const char* id) {
    if (!id) return nullptr;
    for (const Threat& t : data::kThreats)
        if (!std::strcmp(t.id, id)) return &t;
    return nullptr;
}

const Threat* by_token(uint32_t token) {
    if (!token) return nullptr;
    for (const Threat& t : data::kThreats)
        if (t.token == token) return &t;
    return nullptr;
}

const char* delivery_name(Delivery d) {
    switch (d) {
    case Delivery::None: return "none";
    case Delivery::LockOn: return "lock-on";
    case Delivery::Homing: return "homing projectile";
    case Delivery::Projectile: return "projectile";
    case Delivery::Bullet: return "bullet";
    case Delivery::Unit: return "targeted";
    case Delivery::Ground: return "ground area";
    case Delivery::Around: return "around the caster";
    case Delivery::Aimed: return "aimed area";
    }
    return "?";
}

void effect_names(uint16_t effects, char* out, int size) {
    static constexpr const char* kNames[] = {"stun", "sleep", "silence", "disarm", "immobilize", "restrict",
                                             "hex", "slow", "no movement abilities", "no dash", "lift", "pull", "tether"};
    if (!out || size <= 0) return;
    out[0] = 0;
    int at = 0;
    for (int i = 0; i < (int)(sizeof kNames / sizeof kNames[0]); ++i) {
        if (!(effects & (1u << i))) continue;
        const int n = std::snprintf(out + at, (size_t)(size - at), "%s%s", at ? ", " : "", kNames[i]);
        if (n < 0 || at + n >= size) break;
        at += n;
    }
}

} // namespace gk::game::threats
