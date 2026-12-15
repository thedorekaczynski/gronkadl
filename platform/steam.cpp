#include "platform/steam.h"
#include "core/clock.h"
#include "core/log.h"
#include "platform/events.h"
#include <windows.h>
#include <shellapi.h>
#include <cstdio>
#include <cstring>

namespace gk::steam {
namespace {

// The flat API (steam_api_flat.h): each method takes the interface first.
using Accessor = void* (*)();
using GetAvatarFn = int (*)(void* friends, Id id);                    // 0 none, -1 loading, else an image
using RequestInfoFn = bool (*)(void* friends, Id id, bool name_only);  // true: Steam is fetching it
using OverlayToUserFn = void (*)(void* friends, const char* dialog, Id id);
using ImageSizeFn = bool (*)(void* utils, int image, uint32_t* w, uint32_t* h);
using ImageRgbaFn = bool (*)(void* utils, int image, uint8_t* out, int size);
using OverlayEnabledFn = bool (*)(void* utils);

struct Api {
    bool tried = false, ok = false;
    void *friends = nullptr, *utils = nullptr;
    GetAvatarFn avatar = nullptr;
    RequestInfoFn request = nullptr;
    OverlayToUserFn overlay_to_user = nullptr;
    ImageSizeFn image_size = nullptr;
    ImageRgbaFn image_rgba = nullptr;
    OverlayEnabledFn overlay_enabled = nullptr;
};
Api g_api;   // written once by the worker (bind), under g_api_lock; the UI thread copies it under the lock
SRWLOCK g_api_lock = SRWLOCK_INIT;

// The export whose name starts with `prefix` ("SteamAPI_SteamFriends_v"):
// the interface version the DLL was built with.
FARPROC export_with_prefix(HMODULE m, const char* prefix) {
    const auto base = (const uint8_t*)m;
    const auto* dos = (const IMAGE_DOS_HEADER*)base;
    const auto* nt = (const IMAGE_NT_HEADERS64*)(base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dir.VirtualAddress) return nullptr;
    const auto* exp = (const IMAGE_EXPORT_DIRECTORY*)(base + dir.VirtualAddress);
    const auto* names = (const DWORD*)(base + exp->AddressOfNames);
    const size_t len = strlen(prefix);
    const char* best = nullptr;
    for (DWORD i = 0; i < exp->NumberOfNames; ++i) {
        const char* name = (const char*)(base + names[i]);
        if (strncmp(name, prefix, len)) continue;
        if (!best || strcmp(name, best) > 0) best = name;   // the newest, if there are several
    }
    return best ? GetProcAddress(m, best) : nullptr;
}

bool bind() {
    if (g_api.tried) return g_api.ok;
    HMODULE m = GetModuleHandleW(L"steam_api64.dll");
    if (!m) return false;   // not loaded yet: try again later
    Api a;
    a.tried = true;
    const auto friends = (Accessor)export_with_prefix(m, "SteamAPI_SteamFriends_v");
    const auto utils = (Accessor)export_with_prefix(m, "SteamAPI_SteamUtils_v");
    a.avatar = (GetAvatarFn)GetProcAddress(m, "SteamAPI_ISteamFriends_GetMediumFriendAvatar");
    a.request = (RequestInfoFn)GetProcAddress(m, "SteamAPI_ISteamFriends_RequestUserInformation");
    a.overlay_to_user = (OverlayToUserFn)GetProcAddress(m, "SteamAPI_ISteamFriends_ActivateGameOverlayToUser");
    a.image_size = (ImageSizeFn)GetProcAddress(m, "SteamAPI_ISteamUtils_GetImageSize");
    a.image_rgba = (ImageRgbaFn)GetProcAddress(m, "SteamAPI_ISteamUtils_GetImageRGBA");
    a.overlay_enabled = (OverlayEnabledFn)GetProcAddress(m, "SteamAPI_ISteamUtils_IsOverlayEnabled");
    a.friends = friends ? friends() : nullptr;
    a.utils = utils ? utils() : nullptr;
    a.ok = a.friends && a.utils && a.avatar && a.request && a.overlay_to_user && a.image_size && a.image_rgba &&
           a.overlay_enabled;
    AcquireSRWLockExclusive(&g_api_lock);
    g_api = a;
    ReleaseSRWLockExclusive(&g_api_lock);
    if (a.ok) GK_INFO("[steam] avatars and profiles through the game's Steam API");
    else GK_ERROR("[steam] the game's steam_api64.dll lacks what avatars need; profiles open in the browser");
    return a.ok;
}

// The avatars asked for. The worker fills them in; any thread reads.
struct Entry {
    Id id = 0;
    Avatar state = Avatar::Loading;
    bool requested = false;
    double asked_at = 0, next_try = 0;
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
};
constexpr int kMaxEntries = 128;
Entry g_entries[kMaxEntries];
int g_count = 0;
SRWLOCK g_lock = SRWLOCK_INIT;
constexpr double kGiveUpAfter = 8;   // seconds of "no avatar" before it counts as none

// Worker: one step for each avatar still loading.
void fetch(const ev::Tick&) {
    const double t = now();
    AcquireSRWLockShared(&g_lock);
    Id pending[kMaxEntries];
    int n = 0;
    for (int i = 0; i < g_count; ++i)
        if (g_entries[i].state == Avatar::Loading && g_entries[i].next_try <= t) pending[n++] = g_entries[i].id;
    ReleaseSRWLockShared(&g_lock);
    if (!n || !bind()) return;
    for (int k = 0; k < n; ++k) {
        const Id id = pending[k];
        Entry got;
        got.id = id;
        // Someone not on your friends list has no avatar to hand until
        // Steam has fetched their information.
        bool requested = false;
        AcquireSRWLockShared(&g_lock);
        for (int i = 0; i < g_count; ++i)
            if (g_entries[i].id == id) { requested = g_entries[i].requested; got.asked_at = g_entries[i].asked_at; }
        ReleaseSRWLockShared(&g_lock);
        if (!requested) {
            g_api.request(g_api.friends, id, false);
            got.asked_at = t;
        }
        got.requested = true;
        const int image = g_api.avatar(g_api.friends, id);
        uint32_t w = 0, h = 0;
        if (image > 0 && g_api.image_size(g_api.utils, image, &w, &h) && w && h && w <= 512 && h <= 512) {
            got.rgba.resize((size_t)w * h * 4);
            if (g_api.image_rgba(g_api.utils, image, got.rgba.data(), (int)got.rgba.size())) {
                got.state = Avatar::Ready;
                got.w = (int)w;
                got.h = (int)h;
            } else {
                got.rgba.clear();
            }
        }
        if (got.state != Avatar::Ready) {
            // -1: still loading. 0: none, or not known yet; it settles once
            // Steam has their information, so it isn't final at once.
            got.state = image == 0 && t - got.asked_at > kGiveUpAfter ? Avatar::None : Avatar::Loading;
            got.next_try = t + .5;
        }
        AcquireSRWLockExclusive(&g_lock);
        for (int i = 0; i < g_count; ++i)
            if (g_entries[i].id == id) { g_entries[i] = std::move(got); break; }
        ReleaseSRWLockExclusive(&g_lock);
    }
}
GK_SUBSCRIBE(ev::tick, fetch, ev::order::last);

} // namespace

Avatar avatar(Id id, std::vector<uint8_t>& rgba, int& w, int& h) {
    if (!id) return Avatar::None;
    AcquireSRWLockShared(&g_lock);
    for (int i = 0; i < g_count; ++i) {
        const Entry& e = g_entries[i];
        if (e.id != id) continue;
        const Avatar s = e.state;
        if (s == Avatar::Ready) { rgba = e.rgba; w = e.w; h = e.h; }
        ReleaseSRWLockShared(&g_lock);
        return s;
    }
    ReleaseSRWLockShared(&g_lock);
    AcquireSRWLockExclusive(&g_lock);
    bool have = false;
    for (int i = 0; i < g_count; ++i) have |= g_entries[i].id == id;
    if (!have && g_count < kMaxEntries) {
        g_entries[g_count] = {};
        g_entries[g_count].id = id;
        ++g_count;
    }
    ReleaseSRWLockExclusive(&g_lock);
    return Avatar::Loading;
}

void put_avatar(Id id, const uint8_t* rgba, int w, int h) {
    if (!id || w <= 0 || h <= 0) return;
    AcquireSRWLockExclusive(&g_lock);
    int at = 0;
    while (at < g_count && g_entries[at].id != id) ++at;
    if (at == g_count && g_count < kMaxEntries) ++g_count;
    if (at < g_count) {
        Entry& e = g_entries[at];
        e = {};
        e.id = id;
        e.state = Avatar::Ready;
        e.requested = true;
        e.w = w;
        e.h = h;
        e.rgba.assign(rgba, rgba + (size_t)w * h * 4);
    }
    ReleaseSRWLockExclusive(&g_lock);
}

void profile_url(Id id, char* out, int n) { snprintf(out, n, "https://steamcommunity.com/profiles/%llu", (unsigned long long)id); }

void open_profile(Id id) {
    if (!id) return;
    AcquireSRWLockShared(&g_api_lock);
    const Api a = g_api;
    ReleaseSRWLockShared(&g_api_lock);
    if (a.ok && a.overlay_enabled(a.utils)) {
        a.overlay_to_user(a.friends, "steamid", id);
        return;
    }
    char url[96];
    profile_url(id, url, sizeof url);
    ShellExecuteA(nullptr, "open", url, nullptr, nullptr, SW_SHOWNORMAL);
}

} // namespace gk::steam
