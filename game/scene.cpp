#include "game/scene.h"
#include <algorithm>
#include <cstring>

namespace gk::game::scene {

uintptr_t locate(mem::Module image) {
    const uintptr_t vt = mem::rtti_vtable(image, ".?AVCAnimatableSceneObjectDesc@@");
    if (!vt) return 0;
    const uintptr_t fn = mem::image_address(image, mem::rv<uintptr_t>(vt + sizeof(uintptr_t)));
    uint8_t code[0x600];
    if (!fn || !mem::read(fn, code, sizeof code)) return 0;
    // V1 argument setup, mesh loop and adjacent owner check. Relative call
    // addresses may move without changing any of the data used by the draw.
    constexpr uint8_t prefix[] = {0x48,0x8b,0xc4,0x48,0x89,0x50,0x10,0x53,0x56,
        0x41,0x55,0x41,0x56,0x48,0x81,0xec,0xb8,0,0,0,0x49,0x63,0xf1,
        0x49,0x8b,0xd8,0x4c,0x8b,0xf2,0x4c,0x8b,0xe9};
    constexpr uint8_t material[] = {0x48,0x8b,0x4b,offsetof(Mesh, material)};
    constexpr uint8_t stride[] = {0x48,0x83,0xc3,sizeof(Mesh)};
    constexpr uint8_t owner[] = {0x8b,0x87,kOwner,0,0,0,0x25,0xff,0x7f,0,0};
    auto contains = [&](int start, int end, const auto& pattern) {
        return std::search(code + start, code + end, pattern, pattern + sizeof pattern) != code + end;
    };
    if (memcmp(code, prefix, sizeof prefix) || !contains(0, 0x510, material) ||
        !contains(0, 0x510, stride) || !contains(0x510, sizeof code, owner)) return 0;
    return fn;
}

bool ready(uintptr_t material) {
    using Shader = void*(__fastcall*)(uintptr_t, const uint32_t*);
    const auto vt = mem::rv<uintptr_t>(material);
    const auto shader = (Shader)mem::rv<uintptr_t>(vt + 5 * sizeof(uintptr_t));
    if (!shader) return false;
    __try { return shader(material, &kForward) != nullptr; }
    __except (1) { return false; }
}

} // namespace gk::game::scene
