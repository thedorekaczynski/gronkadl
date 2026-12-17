// tools/scene.h - a made-up match for drawing features without the game:
// heroes with stick figures, troopers and soul orbs in front of a camera.
// The harness hands it to game::fake_frame, so world features draw exactly
// as they would over a real match.
#pragma once
#include "game/players.h"
#include "game/projection.h"
#include "game/properties.h"
#include "game/world.h"
#include <string>
#include <vector>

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
// Gives the allied Dynamo of a built scene his ultimate as an entity, and
// `out` its numbers: what scripts see through game.abilities. Singularity's
// VacuumRadius is 9 m now (7 m base), the client's figure.
void abilities(game::World& w, game::properties::Snapshot& out);
// Makes you Haze in a built scene, in the hero list as the game has you,
// with Sleep Dagger ready at 505 damage (live), and gives every hero stats
// (`out`, after abilities()): what game.stats scripts see. The enemy Haze
// (430 HP, 10 % spirit resist) dies to one dagger; Abrams (1390 HP, 25 %,
// a 50 barrier) doesn't.
void as_haze(game::World& w, game::properties::Snapshot& out);

// A map's real crates and Sinner's Sacrifices, as tools/map_props.py writes
// them (the harness takes the file from GK_MAP_PROPS).
struct MapProps {
    std::string map;
    std::vector<game::Unit> units;
};
bool load_map_props(const std::string& path, MapProps& out);
// Them in a world with you standing at `me` facing `yaw`, no heroes, kept
// to the snapshot's size the way the game's world keeps them.
void place(const MapProps& m, game::World& w, V3 me, float yaw);
// Where to stand: the crate with the most others within `range`, and the one
// at the median.
V3 densest(const MapProps& m, float range);
V3 median(const MapProps& m, float range);
// CoinGecko as tools see it: answers for /coins/markets and
// /coins/{id}/market_chart with made-up, stable prices (script::net::fake).
bool coingecko(const std::string& host, const std::string& path, int& status, std::string& body);

} // namespace gk::scene
