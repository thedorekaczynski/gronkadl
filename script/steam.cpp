#include "script/steam.h"
#include "core/clock.h"
#include "core/mem.h"
#include <windows.h>
#include <cstring>
#include <cwctype>

namespace gk::script::steam {
namespace {

// Borrow the game's Steam connection for this call only. The client Friends
// interface has a separate name setter from the retired game SDK method.
Fake stand_in = nullptr;
double next_change = 0;
using Object = uintptr_t;
uintptr_t slot(Object obj, int index) {
    return mem::rv<uintptr_t>(mem::rv<uintptr_t>(obj) + index * sizeof(uintptr_t));
}

bool named(mem::Module image, uintptr_t fn, const char* name) {
    if (!mem::is_code(image, fn)) return false;
    unsigned char bytes[480];
    if (!mem::read(fn, bytes, sizeof bytes)) return false;
    const size_t len = std::strlen(name) + 1;
    for (size_t i = 0; i + 7 <= sizeof bytes; ++i) {
        if ((bytes[i] & 0xf8) != 0x48 || bytes[i + 1] != 0x8d || (bytes[i + 2] & 0xc7) != 5) continue;
        const auto text = mem::rip(fn + i, 3, 7);
        char label[32];
        if (text >= image.base && text <= image.base + image.size - len && len <= sizeof label &&
            mem::read(text, label, len) && !std::memcmp(label, name, len)) return true;
    }
    return false;
}

bool access(char* out, const char* desired) {
    if (stand_in) return stand_in(out, desired);
    const auto api = GetModuleHandleW(L"steam_api64.dll");
    const auto image = mem::module("steamclient64.dll");
    if (!api || !image) return false;
    using Handle = int (*)();
    using Factory = Object (*)(const char*, int*);
    using Friends = Object (*)(Object, int, int, const char*);
    const auto user = (Handle)GetProcAddress(api, "SteamAPI_GetHSteamUser");
    const auto pipe = (Handle)GetProcAddress(api, "SteamAPI_GetHSteamPipe");
    const auto create = (Factory)GetProcAddress((HMODULE)image.base, "CreateInterface");
    if (!user || !pipe || !create) return false;
    __try {
        const int u = user(), p = pipe();
        if (!u || !p) return false;
        const Object engine = create("CLIENTENGINE_INTERFACE_VERSION005", nullptr);
        if (!engine || !mem::is_code(image, slot(engine, 13))) return false;
        const Object friends = ((Friends)slot(engine, 13))(engine, u, p, "IClientFriends");
        if (!friends || !named(image, slot(friends, 0), "GetPersonaName") ||
            !named(image, slot(friends, 1), "SetPersonaName") ||
            !named(image, slot(friends, 2), "SetPersonaNameSDK")) return false;
        const char* current = ((const char* (*)(Object))slot(friends, 0))(friends);
        if (!current || !*current || strnlen(current, 256) == 256) return false;
        if (out) strcpy_s(out, 256, current);
        if (desired && std::strcmp(current, desired))
            ((void (*)(Object, const char*))slot(friends, 1))(friends, desired);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
} // namespace

bool valid_name(std::string_view name) {
    if (name.empty() || name.size() > 127) return false;
    wchar_t text[64];
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.data(), (int)name.size(), text, 64);
    int count = 0;
    bool visible = false;
    for (int i = 0; i < n; ++i) {
        if (text[i] < 32 || (text[i] >= 127 && text[i] <= 159)) return false;
        if (text[i] < 0xdc00 || text[i] > 0xdfff) ++count;
        WORD kind = 0;
        if (!iswspace(text[i]) && !(GetStringTypeW(CT_CTYPE1, text + i, 1, &kind) && (kind & C1_SPACE))) visible = true;
    }
    return visible && count <= 32;
}

bool read_name(char (&out)[256]) { return access(out, nullptr); }

const char* set_name(std::string_view name) {
    if (!valid_name(name)) return "Use 1 to 32 characters without control codes.";
    if (next_change > 0 && now() < next_change) return "Wait a minute between name changes.";
    char value[128]{};
    std::memcpy(value, name.data(), name.size());
    if (!access(nullptr, value)) return "Steam Friends is unavailable.";
    next_change = now() + 60;
    return nullptr;
}

void fake(Fake profile) {
    stand_in = profile;
    next_change = 0;
}

} // namespace gk::script::steam
