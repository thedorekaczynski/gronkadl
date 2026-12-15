// platform/steam.h - the Steam client the game already runs, through its
// steam_api64.dll: players' avatars, and opening a player's profile.
//
// Nothing here starts Steam or initialises its API: it uses the game's. With
// no steam_api64.dll in the process, avatars are None and a profile opens in
// the browser. The interface accessors are found by prefix in the DLL's
// exports (SteamAPI_SteamFriends_v018 today), so a newer interface version
// is picked up; the methods are the flat API's, by name.
#pragma once
#include <cstdint>
#include <vector>

namespace gk::steam {

// 0 is nobody (a bot has no Steam account).
using Id = uint64_t;

enum class Avatar : uint8_t { Loading, None, Ready };

// Any thread. A player's medium avatar: Ready copies it into `rgba` (w*h*4,
// straight alpha); Loading until Steam has it (asking starts here, the
// worker does the fetching); None when they have none or Steam can't say.
Avatar avatar(Id id, std::vector<uint8_t>& rgba, int& w, int& h);

// UI thread. Their Steam profile: in the game's Steam overlay when it's on,
// else in the browser.
void open_profile(Id id);

// A profile's web address, for showing or copying.
void profile_url(Id id, char* out, int n);

// A stand-in's avatar (the harness): avatar(id) answers Ready with it.
void put_avatar(Id id, const uint8_t* rgba, int w, int h);

} // namespace gk::steam
