#pragma once
#include "features/combat/threats.h"
#include <functional>

namespace gk::combat::timed {

// Times are absolute on the ability clock. A ground explosion supplies
// only its deadline. Every attached effect also identifies its carrier.
struct Event {
    uint32_t caster = 0, carrier = 0, source = 0;
    float start = 0, end = 0;
    V3 center{}, velocity{};
    float radius = 0;
};

bool predict(const game::threats::Threat& t, const Event& e, const threats::Victim& v,
             float now, float tick, float age, threats::Danger& out);

void scan(const game::World& w, const threats::Victim& me, int command_tick,
          const std::function<void(const threats::Danger&)>& add);

} // namespace gk::combat::timed
