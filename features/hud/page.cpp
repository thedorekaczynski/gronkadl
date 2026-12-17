// Interface / HUD: the panels drawn on the game screen.
#include "ui/ui.h"

namespace gk::hud {
extern cfg::Bool keybinds, notices, spectators;
extern cfg::Bool keybinds_active_only, keybinds_mode;
extern cfg::Bool spectators_always, spectators_what, spectators_teammates, spectators_pulse, spectators_notify;
extern cfg::Float notice_time;
extern cfg::Int keybinds_x, keybinds_y, notices_x, notices_y, spectators_x, spectators_y;

namespace {
void page() {
    ui::card("Panels");
    ui::toggle(keybinds, ui::Icon::keyboard);
    if (ui::gear()) {
        ui::toggle(keybinds_active_only, ui::Icon::power);
        ui::toggle(keybinds_mode, ui::Icon::hand);
        ui::end_gear();
    }
    ui::toggle(spectators, ui::Icon::eye);
    if (ui::gear()) {
        ui::toggle(spectators_always, ui::Icon::eye_off);
        ui::toggle(spectators_what, ui::Icon::user);
        ui::toggle(spectators_teammates, ui::Icon::users);
        ui::toggle(spectators_pulse, ui::Icon::sparkles);
        ui::toggle(spectators_notify, ui::Icon::bell);
        ui::end_gear();
    }
    ui::toggle(notices, ui::Icon::bell);
    if (ui::gear()) {
        ui::slider(notice_time, ui::Icon::clock);
        ui::end_gear();
    }

    ui::card("Placing");
    ui::note("With the menu open, drag anything on the HUD where you want it. It snaps to the screen's edges, its "
             "centre and the other panels; hold Alt to place it freely.");
    if (ui::button("Reset positions", ui::Style::Secondary, "Puts everything back in its default spot.", ui::Icon::refresh)) {
        for (cfg::Int* v : {&keybinds_x, &keybinds_y, &notices_x, &notices_y, &spectators_x, &spectators_y}) v->set(-1);
    }
}
ui::Page p{"Interface", "HUD", "General", page, ui::Icon::display, 0, 0};
} // namespace

} // namespace gk::hud
