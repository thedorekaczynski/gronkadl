// The Combat / Aim page: settings only, one tab. What aim is doing right now (state,
// target, writes, headshot rate) is on Developer / Combat.
//
// Each row changes what happens when you fire; nothing is a knob for a mode
// that isn't on.
#include "features/aim/limits.h"
#include "features/aim/settings.h"
#include "platform/events.h"
#include "ui/ui.h"
#include <cstdio>

namespace gk::aim {
namespace {

// The kinds besides heroes that aim takes, in rank order, on one line: "Ghouls,
// Troopers", "Deadheads, Ghouls +2", or "Nothing else". The gear lists them all.
void also_text(char* out, size_t n) {
    const struct { const cfg::Bool* on; const char* name; } kinds[] = {
        {&deadheads, "Deadheads"}, {&ghouls, "Ghouls"}, {&troopers, "Troopers"}, {&orbs, "Soul orbs"}};
    constexpr int kNamed = 2;
    const char* on[4];
    int count = 0;
    for (const auto& k : kinds)
        if (k.on->get()) on[count++] = k.name;
    if (!count) snprintf(out, n, "Nothing else");
    else if (count == 1) snprintf(out, n, "%s", on[0]);
    else if (count == kNamed) snprintf(out, n, "%s, %s", on[0], on[1]);
    else snprintf(out, n, "%s, %s +%d", on[0], on[1], count - kNamed);
}

// Left: the switch and how it aims, then how it moves. Right: who it aims
// at, Unsafe mode, what it draws and how far a shot may be turned. Both
// columns fit the menu's default size. Without Unsafe mode its locks show
// on the rows they hold (settings.h, limits.h): Head greyed out in Aim
// point's list, Limit headshots on and locked, the sliders ending at their
// caps.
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
    ui::begin_disabled(!unsafe_mode);
    ui::toggle(limit_heads, ui::Icon::gauge);
    ui::end_disabled();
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
    if (ui::gear("Which heroes are left out")) {
        ui::toggle(skip_invisible, ui::Icon::eye_off);
        ui::toggle(skip_invulnerable, ui::Icon::shield);
        ui::end_gear();
    }
    // Everything but heroes, behind one row that says what is on.
    char also[64];
    also_text(also, sizeof also);
    ui::stat_icon(ui::Icon::target, "Others", "What aim takes besides heroes. Choose them in the gear.", "%s", also);
    if (ui::gear("Troopers, soul orbs and Graves' summons")) {
        ui::toggle(troopers, ui::Icon::trooper);
        ui::toggle(orbs, ui::Icon::circle_dot);
        ui::toggle(deadheads, ui::Icon::ghost);
        ui::toggle(ghouls, ui::Icon::person);
        ui::end_gear();
    }
    ui::toggle(enemies_only, ui::Icon::skull);
    ui::toggle(visible_only, ui::Icon::eye);

    ui::card("Unsafe mode");
    ui::toggle(unsafe_mode, ui::Icon::warning);

    ui::card("Overlay");
    ui::toggle_color(show_fov, fov_color, ui::Icon::circle);
    ui::toggle_color(show_correction, correction_color, ui::Icon::wave);

    ui::card("Limit correction");
    ui::toggle(bounds_enabled, ui::Icon::shield);
    ui::begin_disabled(!bounds_enabled);
    if (ui::gear("Correction limits")) {
        ui::slider(bounds_x, ui::Icon::ruler);
        ui::slider(bounds_y, ui::Icon::ruler);
        ui::slider(bounds_z, ui::Icon::ruler);
        ui::slider(bounds_total, ui::Icon::ruler);
        ui::end_gear();
    }
    ui::end_disabled();
    ui::column(-1);
}

ui::Page p_general{"Combat", "Aim", "General", general, ui::Icon::aim, 0, 10};

// Without Unsafe mode nothing past its limits is kept (limits.h), on the
// menu's thread, before anything draws.
void hold(const ev::Frame&) { hold_limits(); }
GK_SUBSCRIBE(ev::frame, hold, ev::order::first);

} // namespace
} // namespace gk::aim
