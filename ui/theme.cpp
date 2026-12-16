#include "ui/theme.h"
#include "ui/prefs.h"

namespace gk::ui {
namespace prefs {
cfg::Choice accent{"menu.accent", "Accent colour", 0,
                   {kAccents[0].name, kAccents[1].name, kAccents[2].name, kAccents[3].name, kAccents[4].name, kAccents[5].name, kAccents[6].name},
                   "The one colour the menu uses for what is on, selected or active."};
cfg::Choice density{"menu.density", "Density", 0, {"Compact", "Comfortable"},
                    "Compact fits more on screen; Comfortable gives every row more room."};
cfg::Int opacity{"menu.opacity", "Background opacity", 97, {.lo = 70, .hi = 100, .fmt = "%d%%"},
                 "How much of the game shows through the menu."};
cfg::Float scale{"menu.scale", "Menu size", 1, {.lo = .75f, .hi = 1.5f, .fmt = "%.2fx", .step = .05f},
                 "On top of the automatic size, which follows your screen height. Takes effect when you let go of "
                 "the slider."};
} // namespace prefs

namespace {
cfg::Choice& s_accent = prefs::accent;
cfg::Choice& s_density = prefs::density;
cfg::Int& s_opacity = prefs::opacity;
cfg::Float& s_scale = prefs::scale;

Palette g_palette{};
Metrics g_metrics{};
Motion g_motion{};
int g_built_accent = -1, g_built_density = -1;

Color on(Color base, Color tint, float t) { return mix(base, tint, t); }

void build() {
    const Color accent = rgb(kAccents[s_accent.get()].color);
    Palette& c = g_palette;
    c.window = rgb(0x0e1215);
    c.sidebar = rgb(0x121619);
    c.surface = rgb(0x121619);
    c.raised = rgb(0x181d21);
    c.hover = rgb(0x161a1e);
    c.field = rgb(0x171b1f);
    c.field_hover = rgb(0x1c2125);
    c.chip = rgb(0x252a2e);
    c.overlay = rgb(0x161a1e);
    c.overlay_border = rgb(0x262b30);
    c.border = rgb(0x1b2024);
    c.divider = rgb(0x1d2226);
    c.text = rgb(0xeceef0);
    c.label = rgb(0xd5d8dc);
    c.muted = rgb(0x80868c);
    c.faint = rgb(0x575d63);
    c.disabled = rgb(0x41464b);
    c.accent = accent;
    c.accent_hover = on(accent, rgb(0xffffff), .12f);
    // Readable text on the accent: dark on light accents, white on the rest.
    const float luma = .2126f * accent.r + .7152f * accent.g + .0722f * accent.b;
    c.on_accent = luma > .62f ? rgb(0x0e1215) : rgb(0xffffff);
    c.accent_soft = on(c.surface, accent, .24f);
    c.track = rgb(0x23282d);
    c.knob = rgb(0xf6f7f8);
    c.knob_off = rgb(0x5f656b);
    c.good = rgb(0x4ccb61);
    c.warn = rgb(0xf0a92e);
    c.bad = rgb(0xe5484d);
    c.info = rgb(0x4d9bf0);
    c.shadow = rgb(0x000000, .55f);
    c.scrim = rgb(0x000000, .35f);

    const float k = s_density.get() == 1 ? 1.14f : 1.f;
    Metrics& m = g_metrics;
    m.row_h = std::round(28 * k);
    m.ctrl_h = std::round(22 * k);
    m.ctrl_w = std::round(120 * k);
    m.label_min = 76;
    m.switch_w = std::round(28 * k);
    m.switch_h = std::round(16 * k);
    m.card_pad_x = std::round(10 * k);
    m.card_title_h = std::round(26 * k);
    m.card_pad_bottom = std::round(5 * k);
    m.card_gap = std::round(8 * k);
    m.col_gap = std::round(8 * k);
    m.content_pad = std::round(12 * k);
    m.rail_w = std::round(46 * k);
    m.column_w = std::round(138 * k);
    m.header_h = std::round(40 * k);
    m.tabs_h = std::round(24 * k);
    m.radius_sm = 4; m.radius = 5; m.radius_lg = 7; m.radius_window = 9;
    m.item_h = std::round(24 * k);
    m.popover_pad = 4;
    m.icon = 13;
    m.window_w = std::round(690 * k); m.window_h = std::round(450 * k);
    m.min_w = 520; m.min_h = 340;
    g_built_accent = s_accent.get(); g_built_density = s_density.get();
}

gfx::FontSpec g_fonts[F_Count];
int g_fonts_built = -1, g_font_generation = 0;
} // namespace

int font_generation() { font_specs(); return g_font_generation; }

void refresh_theme() {
    if (g_built_accent != s_accent.get() || g_built_density != s_density.get()) build();
}
const Palette& colors() { if (g_built_accent < 0) build(); return g_palette; }
const Metrics& metrics() { if (g_built_accent < 0) build(); return g_metrics; }
const Motion& motion() { return g_motion; }
float window_opacity() { return s_opacity.get() / 100.f; }
float user_scale() { return s_scale.get(); }

std::span<const gfx::FontSpec> font_specs() {
    const int key = s_density.get();
    if (g_fonts_built != key) {
        const float d = s_density.get() == 1 ? 1.f : 0.f;
        const char* f = "Figtree";
        using gfx::Weight;
        // Labels are Regular: a heavier cut at this size reads soft and blobby.
        g_fonts[F_Caption] = {f, Weight::Regular, 10.5f + d * .5f};
        g_fonts[F_Small] = {f, Weight::Regular, 11.5f + d * .5f};
        g_fonts[F_Body] = {f, Weight::Regular, 12 + d};
        g_fonts[F_Label] = {f, Weight::Regular, 12 + d};
        g_fonts[F_Title] = {f, Weight::Medium, 12 + d};
        g_fonts[F_Heading] = {f, Weight::SemiBold, 14 + d};
        g_fonts[F_Display] = {f, Weight::SemiBold, 18 + d};
        g_fonts[F_Value] = {f, Weight::Regular, 11.5f + d * .5f, true};
        g_fonts[F_Mono] = {"Cascadia Mono", Weight::Regular, 11.5f + d * .5f};
        g_fonts[F_Icon] = {"Icons", Weight::Bold, 13 + d, false, kIconCodes};
        g_fonts[F_IconSmall] = {"Icons", Weight::Bold, 10.5f + d * .5f, false, kIconCodes};
        g_fonts[F_IconLarge] = {"Icons", Weight::Bold, 15 + d, false, kIconCodes};
        g_fonts_built = key;
        ++g_font_generation;
    }
    return g_fonts;
}

} // namespace gk::ui
