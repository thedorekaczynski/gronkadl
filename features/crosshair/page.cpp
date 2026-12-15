// The Visuals / Crosshair page and its settings ("crosshair.*").
#include "platform/settings.h"
#include "ui/ui.h"

namespace gk::crosshair {

cfg::Bool enabled{"crosshair.enabled", "Crosshair", true, "Our own, drawn over the game at the centre of the screen."};
cfg::Choice style{"crosshair.style", "Style", 4, {"Dot", "Cross", "Circle", "T", "Classic"}};
cfg::Color color{"crosshair.color", "Colour", rgb(0x4ccb61)};
cfg::Float size{"crosshair.size", "Size", 7, {.lo = 1, .hi = 30, .fmt = "%.0f px"}, "Arm length, or the radius for dot and circle."};
cfg::Float gap{"crosshair.gap", "Gap", 4, {.lo = 0, .hi = 20, .fmt = "%.0f px"}};
cfg::Float thickness{"crosshair.thickness", "Thickness", 1.6f, {.lo = 1, .hi = 6, .fmt = "%.1f px", .step = .1f}};
cfg::Bool dot{"crosshair.dot", "Centre dot", false};
cfg::Bool outline{"crosshair.outline", "Outline", true, "A dark edge that keeps it readable on bright scenes."};
cfg::Bool ring{"crosshair.ring", "Spread ring", true, "The real cone of your next shot, read from the weapon."};
cfg::Color ring_color{"crosshair.ring_color", "Ring colour", rgb(0xffffff, .45f)};
cfg::Bool ring_ticks{"crosshair.ring_ticks", "Edge ticks", true, "Four marks where the cone's edge is."};
cfg::Float ring_scale{"crosshair.ring_scale", "Ring calibration", 1, {.lo = .1f, .hi = 4, .fmt = "x%.2f"}};
cfg::Bool shotgun_auto{"crosshair.shotgun_auto", "Shotgun mode", true, "Wide-cone weapons switch to a circle sized by the ring."};
cfg::Float shotgun_threshold{"crosshair.shotgun_threshold", "Shotgun above", 1.5f, {.lo = .2f, .hi = 5, .fmt = "%.1f\xC2\xB0"},
                             "A resting cone wider than this counts as a shotgun."};

struct Live { bool weapon = false, shotgun = false, zoomed = false; float cone = 0, rest = 0; };
Live live;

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
        ui::slider(ring_scale);
        ui::end_gear();
    }
    ui::toggle(shotgun_auto, ui::Icon::burst);
    if (ui::gear()) { ui::slider(shotgun_threshold); ui::end_gear(); }
    if (live.weapon) ui::stat("Cone", "%.2f\xC2\xB0 (rest %.2f\xC2\xB0)%s%s", live.cone, live.rest, live.zoomed ? ", aiming" : "",
                              live.shotgun ? ", shotgun" : "");
    else ui::stat("Cone", "no weapon yet");
    ui::end_disabled();
}
ui::Page p{"Visuals", "Crosshair", "General", page, ui::Icon::crosshair_dot, 0, 30};
} // namespace
} // namespace gk::crosshair
