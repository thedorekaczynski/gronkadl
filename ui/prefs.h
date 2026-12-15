// ui/prefs.h - the menu's own settings ("menu.*"), for the Settings pages.
#pragma once
#include "platform/settings.h"

namespace gk::ui::prefs {
extern cfg::Choice accent;
extern cfg::Choice density;
extern cfg::Int opacity;
extern cfg::Float scale;
extern cfg::Bool developer;
extern cfg::Key key;          // opens and closes the menu
extern cfg::Bool take_input;  // the game gets no input while the menu is open
} // namespace gk::ui::prefs
