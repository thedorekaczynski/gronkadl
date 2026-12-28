// The Visuals / Players and Visuals / World pages.
#include "features/esp/preview.h"
#include "features/esp/settings.h"
#include "game/kit.h"
#include "ui/art.h"
#include "ui/ui.h"

namespace gk::esp {
namespace {

void players() {
    ui::column(0);
    ui::card("Preview");
    ui::toggle(enabled, ui::Icon::eye);
    if (ui::gear("Player filters, colours and labels")) {
        ui::toggle(enemies_only, ui::Icon::skull);
        ui::toggle(visible_only, ui::Icon::eye_off);
        ui::color(box_visible, ui::Icon::eye);
        ui::color(box_hidden, ui::Icon::eye_off);
        ui::begin_disabled(enemies_only);
        ui::color(box_team, ui::Icon::users);
        ui::end_disabled();
        ui::slider(hide_text_below, ui::Icon::font);
        ui::end_gear();
    }

    layout_card();

    ui::column(1);
    ui::card("Appearance");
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
    ui::toggle_color(skeleton, skeleton_color, ui::Icon::person);
    ui::toggle(portrait, ui::Icon::user_secret);
    ui::toggle(distance, ui::Icon::ruler);
    ui::end_disabled();

    ui::card("Labels and cooldowns");
    ui::begin_disabled(!enabled);
    ui::toggle(hero_name, ui::Icon::font);
    ui::toggle_color(player_name, name_color, ui::Icon::user);
    ui::toggle_color(unsecured, unsecured_color, ui::Icon::soul_bag);
    ui::toggle(abilities, ui::Icon::sparkles);
    if (ui::gear("Ability cooldowns")) {
        ui::toggle(upgrades);
        ui::end_gear();
    }
    ui::toggle(status, ui::Icon::shield);
    ui::end_disabled();
    ui::column(-1);
}

void world() {
    ui::card("Troopers");
    ui::toggle_color(troopers, trooper_color, ui::Icon::trooper);

    ui::card("Soul orbs");
    ui::toggle_color(orbs, orb_color, ui::Icon::circle_dot);
    ui::begin_disabled(!orbs);
    ui::color(orb_deny_color, ui::Icon::ban);
    ui::end_disabled();
    ui::toggle_color(ground_orbs, ground_orb_color, ui::Icon::circle);
    ui::begin_disabled(!ground_orbs);
    ui::toggle(own_ground, ui::Icon::users);
    ui::end_disabled();
    ui::toggle_color(soul_drops, drop_color, ui::Icon::soul_bag);
    ui::begin_disabled(!orbs && !ground_orbs && !soul_drops);
    ui::choice(orb_style, ui::Icon::crosshair_dot);
    ui::slider(orb_range, ui::Icon::ruler);
    ui::end_disabled();

    ui::card("Abilities");
    // The Guided Owl's own icon from the game.
    const game::kit::Ability* k = game::kit::ability("ability_guided_arrow");
    ui::toggle_color(owl, owl_color,
                     k ? ui::art::icon(k->icon.x, k->icon.y, k->icon.w, k->icon.h, ui::art::Look::Glyph)
                       : ui::Icon::crow);
}

ui::Page p_players{"Visuals", "Players", "ESP", players, ui::Icon::users, 0, 10};
ui::Page p_world{"Visuals", "World", "Units", world, ui::Icon::map, 0, 20};

} // namespace
} // namespace gk::esp
