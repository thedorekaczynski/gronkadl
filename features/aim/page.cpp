// The Combat / Aim page: settings only, one tab, nothing behind a gear. What
// aim is doing right now (state, target, writes, headshot rate) is on
// Developer / Combat.
//
// Each row changes what happens when you fire; nothing is a knob for a mode
// that isn't on.
#include "features/aim/settings.h"
#include "ui/ui.h"

namespace gk::aim {
namespace {

void general() {
    ui::card("Aim");
    ui::toggle(enabled, ui::Icon::aim);
    ui::begin_disabled(!enabled);
    ui::choice(mode, ui::Icon::sliders);
    ui::end_disabled();

    ui::card("Targets");
    ui::toggle(heroes, ui::Icon::user);
    ui::toggle(troopers, ui::Icon::trooper);
    ui::toggle(orbs, ui::Icon::circle_dot);
    ui::toggle(enemies_only, ui::Icon::skull);
    ui::toggle(visible_only, ui::Icon::eye);
    ui::select(point, ui::Icon::crosshair_dot);
    ui::toggle(lead, ui::Icon::running);
    ui::select(selection, ui::Icon::list);
    ui::toggle(limit_heads, ui::Icon::gauge);
    ui::begin_disabled(!limit_heads);
    ui::slider(head_ceiling, ui::Icon::chart);
    ui::end_disabled();
    ui::slider(fov, ui::Icon::circle);

    // Smoothing and the hand shape what pSilent sends; Observe sends nothing.
    ui::card("Feel");
    ui::begin_disabled(mode == Observe);
    ui::slider(smoothing, ui::Icon::feather);
    ui::begin_disabled(smoothing.get() <= 0);
    ui::toggle(humanize, ui::Icon::hand);
    ui::end_disabled();
    ui::end_disabled();
    ui::toggle(retain, ui::Icon::lock);

    ui::card("Overlay");
    ui::toggle_color(show_fov, fov_color, ui::Icon::circle);
    ui::toggle(show_target, ui::Icon::crosshair_dot);
    ui::toggle(show_line, ui::Icon::arrow_up_right);
    ui::toggle_color(show_correction, correction_color, ui::Icon::wave);
}

ui::Page p_general{"Combat", "Aim", "General", general, ui::Icon::aim, 0, 10};

} // namespace
} // namespace gk::aim
