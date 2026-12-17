// loader/screens.h - the loader's window, drawn: the header and tabs, the
// four pages, toasts, and the drop overlay.
#pragma once
#include "loader/app.h"
#include "loader/ui.h"

namespace gk::loader {

// The window's card, in DIPs.
inline constexpr float kCardW = 380, kCardH = 560;
// Room around the card for its shadow.
inline constexpr float kMargin = 22;

void draw(App& app, Ui& ui, HWND owner);
// Forget what the screens remember between frames (the shots start each state fresh).
void reset_screens();
// Whether a point in the card drags the window (the header, away from its buttons).
bool is_caption(float x, float y);

} // namespace gk::loader
