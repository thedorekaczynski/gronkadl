// The Combat / Aim page: settings only, one tab. What aim is doing right now (state,
// target, writes, headshot rate) is on Developer / Combat.
//
// Each row changes what happens when you fire; nothing is a knob for a mode
// that isn't on.
#include "features/aim/settings.h"
#include "ui/ui.h"

namespace gk::aim {
namespace {

// Left: the switch and how it aims, then how it moves. Right: who it aims at
// and what it draws. Both columns fit the menu's default size.
void general() {
    ui::column(0);
    ui::card("Aim");
    ui::toggle(enabled, ui::Icon::aim);
    ui::begin_disabled(!enabled);
    ui::choice(mode, ui::Icon::sliders);
    ui::end_disabled();
    ui::select(point, ui::Icon::crosshair_dot);
    ui::select(selection, ui::Icon::list);
    ui::begin_disabled(!visible_only);   // out of sight only counts with Visible only
    ui::toggle(backtrack, ui::Icon::clock);
    ui::end_disabled();
    ui::slider(fov, ui::Icon::circle);
    ui::toggle(limit_heads, ui::Icon::gauge);
    if (ui::gear("Limit headshots")) {
        ui::slider(head_ceiling, ui::Icon::chart);
        ui::end_gear();
    }

    ui::card("pSilent");
    ui::begin_disabled(mode == Observe);
    ui::choice(profile, ui::Icon::sliders);
    if (profile == Legit && ui::gear("Legit options")) {
        ui::toggle(humanize, ui::Icon::hand);
        ui::end_gear();
    }
    ui::slider(hit_chance(profile.get()), ui::Icon::gauge);
    ui::end_disabled();
    ui::toggle(retain, ui::Icon::lock);

    ui::column(1);
    ui::card("Targets");
    ui::toggle(heroes, ui::Icon::user);
    ui::toggle(troopers, ui::Icon::trooper);
    ui::toggle(orbs, ui::Icon::circle_dot);
    ui::toggle(enemies_only, ui::Icon::skull);
    ui::toggle(visible_only, ui::Icon::eye);
    ui::toggle(skip_invisible, ui::Icon::eye_off);
    ui::toggle(skip_invulnerable, ui::Icon::shield);

    ui::card("Overlay");
    ui::toggle_color(show_fov, fov_color, ui::Icon::circle);
    ui::toggle(show_target, ui::Icon::crosshair_dot);
    ui::toggle(show_line, ui::Icon::arrow_up_right);
    ui::toggle_color(show_correction, correction_color, ui::Icon::wave);
    ui::column(-1);
}

ui::Page p_general{"Combat", "Aim", "General", general, ui::Icon::aim, 0, 10};

} // namespace
} // namespace gk::aim
