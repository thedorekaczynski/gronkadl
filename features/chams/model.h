#pragma once
#include "features/chams/logic.h"
#include <atomic>

namespace gk::chams::model {
inline std::atomic<bool> requested{}, bound{};
inline std::atomic<unsigned> visible_calls{}, hidden_calls{}, failures{};
bool prepare(Batch& batch, const game::scene::Mesh* meshes, int count);
void update(double time, bool on);
} // namespace gk::chams::model
