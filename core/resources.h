// core/resources.h - bytes embedded in our own module (assets/assets.rc; the
// ids are in core/resource_ids.h).
#pragma once
#include <cstdint>
#include <span>

namespace gk {
// The RCDATA resource `id` of the module this code is linked into (the DLL in
// game, the harness offline). Empty when absent.
std::span<const uint8_t> resource(int id);
} // namespace gk
