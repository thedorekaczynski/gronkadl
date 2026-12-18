#pragma once
#include "features/chams/logic.h"
#include <atomic>

namespace gk::chams::model {
inline std::atomic<bool> requested{}, bound{};
inline std::atomic<unsigned> visible_calls{}, hidden_calls{}, failures{};
// Render threads: batches holding a published hero, and of those how many
// had no compiled Forward shader for the visible or the covered colour.
inline std::atomic<unsigned> matched{}, unready{};
bool prepare(Batch& batch, const game::scene::Mesh* meshes, int count);
void update(double time, bool on);
} // namespace gk::chams::model
