// features/scripts - Lua scripts in the menu and on screen: the Scripts
// category (the Library to approve and manage them, a page per script that
// declares settings), their HUD panels, and starting the host (script/).
#pragma once
#include "script/host.h"
#include <memory>
#include <string>
#include <vector>

namespace gk::scripts {

// Render thread: the scripts as of this frame (refreshed at ev::frame).
const std::vector<std::shared_ptr<const script::View>>& shown_views();

// Render thread: where a script's canvas panel (by its hud.panel order)
// drew its body last; empty if it wasn't drawn. The harness hovers by it.
Rect panel_body_of(const std::string& file, int panel);

} // namespace gk::scripts
