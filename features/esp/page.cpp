// The Visuals / Players and Visuals / World pages.
#include "features/esp/preview.h"
#include "features/esp/settings.h"
#include "ui/ui.h"

namespace gk::esp {
namespace {

void players() {
    ui::card("Player ESP");
    ui::toggle(enabled, ui::Icon::eye);
    ui::begin_disabled(!enabled);
    ui::toggle(enemies_only, ui::Icon::skull);
    ui::toggle(visible_only, ui::Icon::eye_off);
    ui::toggle_color(last_known, last_known_color, ui::Icon::clock);
    ui::toggle(edit_on_screen, ui::Icon::move);
    ui::end_disabled();
    if (enabled) ui::stat("On screen", "%d of %d hero%s", live.drawn, live.heroes, live.heroes == 1 ? "" : "es");

    layout_card();

    ui::card("Elements");
    ui::begin_disabled(!enabled);
    ui::toggle(box, ui::Icon::square);
    if (ui::gear("Box")) {
        ui::choice(box_style);
        ui::choice(box_fit);
        ui::end_gear();
    }
    ui::toggle(health, ui::Icon::heart);
    if (ui::gear("Health bar")) {
        ui::toggle(health_text);
        ui::slider(health_width);
        ui::end_gear();
    }
    ui::toggle(hero_name, ui::Icon::font);
    ui::toggle_color(player_name, name_color, ui::Icon::user);
    ui::toggle_color(skeleton, skeleton_color, ui::Icon::person);
    ui::toggle(portrait, ui::Icon::user_secret);
    ui::toggle(abilities, ui::Icon::sparkles);
    ui::end_disabled();

    ui::card("Colours");
    ui::begin_disabled(!enabled);
    ui::color(box_visible, ui::Icon::eye);
    ui::color(box_hidden, ui::Icon::eye_off);
    ui::begin_disabled(enemies_only);
    ui::color(box_team, ui::Icon::users);
    ui::end_disabled();
    ui::slider(hide_text_below, ui::Icon::font);
    ui::end_disabled();
}

void world() {
    ui::card("Troopers");
    ui::toggle_color(troopers, trooper_color, ui::Icon::users);
    if (troopers) ui::stat("On screen", "%d enemy trooper%s", live.troopers, live.troopers == 1 ? "" : "s");

    ui::card("Soul orbs");
    ui::toggle_color(orbs, orb_color, ui::Icon::circle_dot);
    ui::begin_disabled(!orbs);
    ui::choice(orb_style, ui::Icon::crosshair_dot);
    ui::slider(orb_range, ui::Icon::ruler);
    ui::end_disabled();
    if (orbs) ui::stat("On screen", "%d in range", live.orbs);
}

ui::Page p_players{"Visuals", "Players", "ESP", players, ui::Icon::users, 0, 10};
ui::Page p_world{"Visuals", "World", "Units", world, ui::Icon::map, 0, 20};

} // namespace
} // namespace gk::esp
