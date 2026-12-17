// Chams' card on Visuals / Players, after the ESP's: settings only. What it
// is doing right now is on the Developer page (probes, Chams).
#include "features/chams/settings.h"
#include "ui/ui.h"

namespace gk::chams {
namespace {
void card() {
    ui::card("Chams");
    ui::toggle_color(enabled, enemy_color, ui::Icon::user_secret);
    ui::begin_disabled(!enabled);
    ui::slider(opacity, ui::Icon::circle_half);
    ui::toggle_color(teammates, team_color, ui::Icon::users);
    ui::toggle(to_health, ui::Icon::heart);
    ui::end_disabled();
}
ui::Page p{"Visuals", "Players", "ESP", card, ui::Icon::users, 0, 20};
} // namespace
} // namespace gk::chams
