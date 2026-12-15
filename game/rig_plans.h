// game/rig_plans.h - per-model exceptions to rig.h's generic selection, as
// data. Each one names the model and says what the generic rule gets wrong
// for it; gk_tests checks every entry against that model's real rig.
//
// Add an entry only with the rig in hand (tools/rig_fixture.py): an entry
// that guesses is worse than the generic rule.
#pragma once

namespace gk::game::rig {

struct Plan {
    const char* model;      // the model path, as the game reports it
    const char* also;       // one more namespace that is the hero, or null
    const char* why;
};

// The plan for a model path (case and slashes ignored), or null.
const Plan* plan_for(const char* model);

// All of them, for the Developer page and tests.
const Plan* plans(int* count);

} // namespace gk::game::rig
