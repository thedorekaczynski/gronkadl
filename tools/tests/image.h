// tools/tests/image.h - the installed client.dll mapped as an image (as data:
// no code runs, no relocations), and a writable copy to tamper with. The
// cases that run our resolvers over the real game share it.
#pragma once
#include "core/mem.h"
#include "tools/tests/test.h"
#include <windows.h>
#include <cstdint>
#include <vector>

namespace gk::test {

struct Image {
    HMODULE h = nullptr;
    mem::Module m{};
    std::vector<uint8_t> copy;
    mem::Module c{};
    bool load() { return load_file(deadlock_client()); }
    // The engine's engine2.dll, beside the client: game\bin\win64.
    bool load_engine() {
        std::string dll = deadlock_client();
        const size_t at = dll.rfind("\\citadel\\bin\\win64\\client.dll");
        if (at == std::string::npos) return false;
        dll = dll.substr(0, at) + "\\bin\\win64\\engine2.dll";
        return load_file(dll);
    }
    // The engine's networksystem.dll, beside engine2.dll.
    bool load_networksystem() {
        std::string dll = deadlock_client();
        const size_t at = dll.rfind("\\citadel\\bin\\win64\\client.dll");
        if (at == std::string::npos) return false;
        return load_file(dll.substr(0, at) + "\\bin\\win64\\networksystem.dll");
    }
    // The engine's materialsystem2.dll, from the same folder as networksystem.
    bool load_materialsystem() {
        std::string dll = deadlock_client();
        const size_t at = dll.rfind("\\citadel\\bin\\win64\\client.dll");
        if (at == std::string::npos) return false;
        return load_file(dll.substr(0, at) + "\\bin\\win64\\materialsystem2.dll");
    }
    // The game's server.dll, beside the client.
    bool load_server() {
        std::string dll = deadlock_client();
        const size_t at = dll.rfind("\\client.dll");
        if (at == std::string::npos) return false;
        return load_file(dll.substr(0, at) + "\\server.dll");
    }
    bool load_file(const std::string& dll) {
        if (dll.empty()) return false;
        h = LoadLibraryExA(dll.c_str(), nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
        if (!h) return false;
        const uintptr_t base = (uintptr_t)h & ~(uintptr_t)3;
        const auto* nt = (const IMAGE_NT_HEADERS64*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
        m = {base, nt->OptionalHeader.SizeOfImage};
        return true;
    }
    void duplicate() {
        copy.assign(m.size, 0);
        for (uintptr_t off = 0; off < m.size; off += 0x1000)
            mem::read(m.base + off, copy.data() + off, m.size - off < 0x1000 ? m.size - off : 0x1000);
        c = {(uintptr_t)copy.data(), copy.size()};
    }
    uintptr_t in_copy(uintptr_t a) const { return a - m.base + c.base; }
    ~Image() { if (h) FreeLibrary(h); }
};

} // namespace gk::test
