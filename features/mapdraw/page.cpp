// Map drawing's card on Visuals / World, beside the minimap: settings only.
// What it sent is on the Developer page (probes, Map drawing).
#include "features/mapdraw/settings.h"
#include "ui/ui.h"

namespace gk::mapdraw {
namespace {
void card() {
    ui::card("Map drawing");
    ui::toggle(enabled, ui::Icon::pen);
    ui::begin_disabled(!enabled);
    ui::toggle(skip_shown, ui::Icon::eye_off);
    ui::slider(every, ui::Icon::clock);
    ui::slider(size, ui::Icon::ruler);
    ui::end_disabled();
}
ui::Page p{"Visuals", "World", "Units", card, ui::Icon::map, 0, 31};
} // namespace
} // namespace gk::mapdraw
