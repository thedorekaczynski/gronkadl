// Chams' card on Visuals / Players, after the ESP's: settings only. What it
// is doing right now is on the Developer page (probes, Chams).
#include "features/chams/settings.h"
#include "ui/ui.h"
#include "features/esp/preview.h"

namespace gk::chams {
namespace {
void card() {
    ui::card("Chams");
    ui::toggle(enabled, ui::Icon::user_secret);
    ui::choice(style, ui::Icon::sliders);
    ui::color(enemy_color, ui::Icon::eye);
    if (style.get() == 0) {
        ui::toggle_color(behind, hidden_color, ui::Icon::eye_off);
    } else {
        ui::slider(opacity, ui::Icon::circle_half);
        ui::toggle(to_health, ui::Icon::heart);
    }
    ui::toggle_color(teammates, team_color, ui::Icon::users);
    if (style.get() == 0) {
        Color back = hidden_color.get();
        back.a = behind ? 1.f : 0.f;
        esp::model_preview(enemy_color.get(), back);
    }
}
ui::Page p{"Visuals", "Players", "Chams", card, ui::Icon::users, 0, 20};
} // namespace
} // namespace gk::chams
