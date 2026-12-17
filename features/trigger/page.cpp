// The Combat / Trigger page: settings only. What it is doing right now is on
// Developer / Combat.
#include "features/combat/settings.h"
#include "features/trigger/settings.h"
#include "ui/ui.h"

namespace gk::trigger {
namespace {
void page() {
    ui::card("Trigger");
    ui::toggle(enabled, ui::Icon::bolt);
    ui::begin_disabled(!enabled);
    ui::toggle(require_key, ui::Icon::keyboard);
    if (ui::gear()) { ui::keybind(key); ui::end_gear(); }
    ui::slider(combat::reaction_ms, ui::Icon::stopwatch);
    ui::slider(interval, ui::Icon::clock);
    ui::slider(region, ui::Icon::crosshair_dot);
    ui::end_disabled();

    ui::card("Targets");
    ui::begin_disabled(!enabled);
    ui::toggle(heroes, ui::Icon::user);
    ui::toggle(troopers, ui::Icon::trooper);
    ui::toggle(orbs, ui::Icon::circle_dot);
    ui::toggle(visible_only, ui::Icon::eye);
    ui::toggle(skip_invisible, ui::Icon::eye_off);
    ui::toggle(skip_invulnerable, ui::Icon::shield);
    ui::toggle(lead, ui::Icon::running);
    ui::end_disabled();
}
ui::Page p{"Combat", "Trigger", "General", page, ui::Icon::bolt, 0, 20};
} // namespace
} // namespace gk::trigger
