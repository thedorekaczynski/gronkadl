#pragma once
#include "core/mem.h"
#include <cstdint>

namespace gk::game::scene {
constexpr int kLimit = 512;
constexpr uint32_t kForward = 0x1afdd6d2; // engine token for Forward
constexpr int kLayerMode = 0x30;
constexpr int kOwner = 0xd8;

struct Mesh {
    uint8_t before[0x18];
    uintptr_t object;
    uintptr_t material;
    uint8_t after[0x48];
};
static_assert(sizeof(Mesh) == 0x70 && offsetof(Mesh, material) == 0x20);

// Validate the animatable scene descriptor on the installed image before use.
uintptr_t locate(mem::Module image);
bool ready(uintptr_t material);
} // namespace gk::game::scene
