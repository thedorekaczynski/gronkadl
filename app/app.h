// app/app.h - the DLL's own parts, shared between its files. Nothing outside
// app/ includes this: the layers below reach the app only through events
// (platform/events.h) and platform/lifecycle.h.
//
//   main.cpp    DllMain, the init thread, the worker loop, unload
//   render.cpp  Present and ResizeBuffers: the frame, on the game's render thread
//   input.cpp   the window procedure: menu key, input for the UI, key events
//   command.cpp CreateMove: the command the game just built, on its thread
//   hooks.cpp   MinHook, and counting the threads inside our detours
//   minimap.cpp the game's minimap update
//   screen_fx.cpp the whiteout panel's and the post-process controller's updates
#pragma once
#include "gfx/input.h"
#include <windows.h>

namespace gk::app {

// ---- render.cpp ----
// Hooks Present and ResizeBuffers through a throwaway swap chain. Retried by
// the worker until it works; false while D3D11 is not in the process yet.
bool render_install();
bool render_installed();
// After the hooks are off and drained: the GPU objects and the binding.
void render_release();
// The game window, once the first frame bound it.
HWND render_window();

// ---- command.cpp ----
// Hooks CCitadelInput::CreateMove once client.dll is in. Resolves once: a
// seam that doesn't resolve stays off (the probe and the log say why).
bool command_install();
bool command_installed();

// ---- minimap.cpp ----
// Hooks the game's minimap update once client.dll and the schema are in.
// Resolves once, like the command seam.
bool minimap_install();
bool minimap_installed();

// ---- screen_fx.cpp ----
// Hooks the whiteout panel's update and the post-process controller's
// update once client.dll and the schema are in. Looks once.
bool screen_fx_install();
bool screen_fx_tried();

// ---- netmsg.cpp ----
// Hooks CNetChan::ProcessMessages once game/netmsg has found it, to read
// the messages the client receives. Tries once.
bool netmsg_install();
bool netmsg_installed();
// Each player pawn's outline decision (app/outline.cpp), found once client.dll is up.
void scene_install();
bool outline_install();
bool outline_installed();

// ---- los.cpp ----
// Resolves the engine trace once client.dll is in and attaches line of
// sight (game/los.h); the tick refreshes its probes and runs the watchdog.
bool los_install();
void los_tick(double now);
void los_shutdown();

// ---- input.cpp ----
// Subclasses the window procedure (render thread, at bind).
void input_attach(HWND hwnd);
// Puts the game's window procedure and raw mouse back. False if something
// subclassed the window after us: ours can't come out of the chain then.
bool input_detach();
gfx::Input& ui_input();
// The menu key (window thread) and unload (worker) ask; the render thread
// applies it at the frame's start, where the UI's state belongs.
enum class MenuRequest : int { None, Toggle, Close };
void input_request(MenuRequest r);
MenuRequest input_take_request();
// Whether the game's raw mouse is currently taken from it (menu open).
bool input_grabbing();

} // namespace gk::app
