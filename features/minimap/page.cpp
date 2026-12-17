// The minimap's card on Visuals / World, after the units: settings only.
// What it is doing right now is on the Developer page (probes, Minimap).
#include "features/minimap/settings.h"
#include "ui/ui.h"

namespace gk::minimap {
namespace {
void card() {
    ui::card("Minimap");
    ui::toggle(enabled, ui::Icon::map_pin);
}
ui::Page p{"Visuals", "World", "Units", card, ui::Icon::map, 0, 30};
} // namespace
} // namespace gk::minimap
