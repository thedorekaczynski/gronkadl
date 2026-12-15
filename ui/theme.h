// ui/theme.h - the design tokens. Every colour, size, font and duration the UI
// uses comes from here; no component carries a literal of its own.
//
// Palette: a cool blue-black with one accent. Sizes: a 2-unit grid, in logical units (1 = one pixel at 1080p with
// the menu at 100 %). Density scales the sizes; the accent and the opacity are
// settings (menu.*), so the whole UI follows them.
#pragma once
#include "core/base.h"
#include "gfx/renderer.h"
#include "ui/icon_codes.generated.h"
#include <span>

namespace gk::ui {

struct Palette {
    // surfaces, back to front
    Color window;          // the content area
    Color sidebar;         // rail and page column
    Color surface;         // cards
    Color raised;          // selection plates, the active tab, hovered rows' plates
    Color hover;           // hover plates on the sidebar
    Color field;           // inputs, combos, sliders' value boxes
    Color field_hover;
    Color chip;            // key chips, badges
    Color overlay;         // popovers, tooltips, the context menu
    Color overlay_border;
    Color border;          // hairlines
    Color divider;
    // text, strongest first
    Color text;            // values, active labels
    Color label;           // row labels
    Color muted;           // card titles, breadcrumbs, secondary text
    Color faint;           // hints, placeholders
    Color disabled;
    // accent
    Color accent;
    Color accent_hover;
    Color on_accent;       // text on an accent fill
    Color accent_soft;     // an accent tint on dark (switch track when on, selection)
    // controls
    Color track;           // slider track, switch track when off
    Color knob;            // slider grab, switch knob when on is the accent
    Color knob_off;
    // status
    Color good, warn, bad, info;
    Color shadow;
    Color scrim;
};

struct Metrics {
    float row_h, ctrl_h, ctrl_w, label_min;
    float switch_w, switch_h;
    float card_pad_x, card_title_h, card_pad_bottom, card_gap, col_gap, content_pad;
    float rail_w, column_w, header_h, tabs_h;
    float radius_sm, radius, radius_lg, radius_window;
    float item_h, popover_pad;
    float icon;
    float window_w, window_h, min_w, min_h;
};

struct Motion {
    float hover = .055f;      // time constants (s): ~3x settles
    float state = .075f;
    float move = .11f;
    float page = .16f;        // page/tab change fade + rise
    float popover = .12f;     // open animation
    float tooltip_delay = .42f;
};

enum Font : int {
    F_Caption,      // 10.5 regular: hints, units, badges
    F_Small,        // 11.5 regular: secondary text, tooltips
    F_Body,         // 12 regular: values, field text
    F_Label,        // 12 regular: row labels, nav items, buttons
    F_Title,        // 12 medium: card titles, the column header
    F_Heading,      // 14 semibold
    F_Display,      // 18 semibold
    F_Value,        // 11.5 regular tabular: numbers that change
    F_Mono,         // 11.5 mono: readouts
    F_Icon,         // 13 icons
    F_IconSmall,    // 10.5 icons
    F_IconLarge,    // 15 icons: the rail
    F_Count
};

struct Accent { const char* name; unsigned color; };
inline constexpr Accent kAccents[] = {
    {"Crimson", 0xef3b3b}, {"Rose", 0xf43f5e}, {"Amber", 0xf59e0b}, {"Emerald", 0x10b981},
    {"Azure", 0x3b82f6}, {"Violet", 0x8b5cf6}, {"Slate", 0x94a3b8},
};

const Palette& colors();
const Metrics& metrics();
const Motion& motion();
// The fonts the UI bakes, indexed by Font.
std::span<const gfx::FontSpec> font_specs();
// Changes whenever font_specs() would return something new: rebake then.
int font_generation();
// The window's background opacity (menu.opacity).
float window_opacity();
// The menu's size multiplier (menu.scale), applied on top of screen scaling.
float user_scale();
// Recomputes palette and metrics from the settings; cheap, called per frame.
void refresh_theme();

} // namespace gk::ui
