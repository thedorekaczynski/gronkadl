// game/game.h - the game layer as one step the app's worker runs each tick,
// before ev::tick, so every tick subscriber sees this tick's game:
//
//   schema    resolve every field by name (until it has a verdict)
//   entities  re-read the entity system; a new one is a new world
//   local     our controller and pawn; a new pawn starts a new session
//   view      find and watch the view matrix
//   roster    which entities exist (10 Hz)
//   world     read them, and publish the snapshot
//
// A new world or a new pawn raises ev::session_reset with the reason, after
// the layer has forgotten what it knew of the old one.
#pragma once

namespace gk::game {

void tick();
// A stable local pawn exists.
bool in_match();
// The app's unload: nothing of ours is left in the game's memory.
void shutdown();
// One line for the Developer page: what the layer is doing or waiting for.
const char* status();

} // namespace gk::game
