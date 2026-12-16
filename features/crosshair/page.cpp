// The Visuals / Crosshair page: settings only. What the crosshair reads from
// the weapon right now is on the Developer page (probes, Crosshair).
#include "features/crosshair/settings.h"
#include "ui/ui.h"

namespace gk::crosshair {
namespace {
void page() {
    ui::card("Crosshair");
    ui::toggle_color(enabled, color, ui::Icon::crosshair_dot);
    ui::begin_disabled(!enabled);
    ui::choice(style, ui::Icon::palette);
    ui::slider(size, ui::Icon::expand);
    ui::slider(gap, ui::Icon::compress);
    ui::slider(thickness, ui::Icon::bars);
    ui::toggle(dot, ui::Icon::circle);
    ui::toggle(outline, ui::Icon::square);
    ui::end_disabled();

    ui::card("Spread");
    ui::begin_disabled(!enabled);
    ui::toggle_color(ring, ring_color, ui::Icon::circle_half);
    if (ui::gear("Spread ring")) {
        ui::toggle(ring_ticks);
        ui::end_gear();
    }
    ui::toggle(shotgun, ui::Icon::burst);
    ui::end_disabled();
}
ui::Page p{"Visuals", "Crosshair", "General", page, ui::Icon::crosshair_dot, 0, 30};
} // namespace
} // namespace gk::crosshair
