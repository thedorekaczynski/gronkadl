// app/outside.h - requests from outside the game, as files in the home folder.
//
// A file, not a named event: the game runs in the desktop's session and a
// tool may run in another (a service or remote shell runs in session 0),
// where a Local\ event of the game's can't be opened. The worker looks once a second;
// a request is answered, then its file deleted.
//
//   <home>\probes.request   writes every probe to <home>\logs\probes.txt
//   <home>\unload.request   unloads, as Settings > Menu > Unload does
//   <home>\set.request      "path=value" lines: each setting set as the menu
//                           sets it, on the render thread (tools/live.ps1 set)
#pragma once

namespace gk::app::outside {

// Worker: answers what's asked. Cheap: one look a second.
void tick(double now);

} // namespace gk::app::outside
