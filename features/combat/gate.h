// features/combat/gate.h - whether anything automatic may act right now:
// the game has focus and the menu is closed. Aim (on the game's thread) and
// trigger (on the worker) both ask before they write or click, so a click
// never lands in another window or on the menu.
#pragma once

namespace gk::combat {

// True when acting is allowed; otherwise `why` (optional) says what stops it.
bool can_act(const char** why = nullptr);

} // namespace gk::combat
