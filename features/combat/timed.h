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

// The longest timer predict() takes as `t`'s, seconds. A proc's timer and
// the others keep the data's length to a tick. A channel's (Still Life) runs
// the caster's channel time, which duration items only lengthen: its length
// is the server's own, read from the timer, and this bound only keeps a bad
// read out.
constexpr float kChannelStretch = 2;
float longest(const game::threats::Threat& t, float tick);

void scan(const game::World& w, const threats::Victim& me, int command_tick,
          const std::function<void(const threats::Danger&)>& add);

} // namespace gk::combat::timed
