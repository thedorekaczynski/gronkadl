// The screen effects card on Visuals / World, after the minimap: settings
// only. What each part is doing right now is on the Developer page (probes,
// Screen effects).
#include "features/screen/settings.h"
#include "ui/ui.h"

namespace gk::screen {
namespace {
void card() {
    ui::card("Screen effects");
    ui::toggle(darkness, ui::Icon::circle_half);
    ui::toggle(whiteout, ui::Icon::cloud);
}
ui::Page p{"Visuals", "World", "Units", card, ui::Icon::map, 0, 40};
} // namespace
} // namespace gk::screen
