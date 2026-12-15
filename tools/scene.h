// tools/scene.h - a made-up match for drawing features without the game:
// heroes with stick figures, troopers and soul orbs in front of a camera.
// The harness hands it to game::fake_frame, so world features draw exactly
// as they would over a real match.
#pragma once
#include "game/players.h"
#include "game/projection.h"
#include "game/world.h"
#include <string>

namespace gk::scene {

struct Camera { V3 eye; float pitch, yaw, fov; };

// The stock scene: three enemy heroes (one dormant, so last-known shows), a
// friendly hero, a trooper wave and a few orbs (one out of range), laid out
// for camera().
void build(game::World& out);
Camera camera();

// A standing figure `tall` units high at `feet`, facing the camera: what a
// rig's lines look like, 15 segments from pelvis to hands and feet.
void figure(game::Hero& h, V3 feet, float tall);

// The match's players: two teams of six (you on the first, one bot, one
// dead, one disconnected), three spectators and the relay. Their Steam ids
// are outside the range of real accounts. `watchers`: how many have their
// camera on you (0..2): the dead teammate, then the relay.
void players(game::players::Snapshot& out, int watchers = 2);
// Made-up avatars for them (put in platform/steam), all but one: that
// one shows what a player whose avatar hasn't come yet looks like.
void avatars(const game::players::Snapshot& s);

// Adds crates (one broken, one in a hideout) and Sinner's Sacrifices (one
// out of view) to a built scene: what scripts see through game.world.
void props(game::World& w);

// CoinGecko as tools see it: answers for /coins/markets and
// /coins/{id}/market_chart with made-up, stable prices (script::net::fake).
bool coingecko(const std::string& host, const std::string& path, int& status, std::string& body);

} // namespace gk::scene
