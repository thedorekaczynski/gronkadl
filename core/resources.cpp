#include "core/resources.h"
#include <windows.h>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace gk {
std::span<const uint8_t> resource(int id) {
    const HMODULE self = (HMODULE)&__ImageBase;
    HRSRC info = FindResourceW(self, MAKEINTRESOURCEW(id), (LPCWSTR)RT_RCDATA);
    if (!info) return {};
    HGLOBAL handle = LoadResource(self, info);
    const void* data = handle ? LockResource(handle) : nullptr;
    return data ? std::span<const uint8_t>((const uint8_t*)data, SizeofResource(self, info)) : std::span<const uint8_t>{};
}
} // namespace gk
