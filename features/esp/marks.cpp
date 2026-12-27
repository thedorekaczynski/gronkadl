#include "features/esp/marks.h"
#include "game/frame.h"
#include "game/kit.h"
#include "ui/art.h"
#include "ui/theme.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace gk::esp::mark {

namespace {
const Color kRim = rgb(0x000000, .55f);

void rimmed_line(gfx::Renderer& r, Point a, Point b, Color c, float t) {
    r.line(a, b, alpha(kRim, c.a), t + 2);
    r.line(a, b, c, t);
}
} // namespace

void box(gfx::Renderer& r, Rect b, Color c, int style) {
    b = {std::round(b.x), std::round(b.y), std::round(b.w), std::round(b.h)};
    switch (style) {
    case Full:
        r.rect(expand(b, 1), alpha(kRim, c.a), 0, 3);
        r.rect(b, c, 0, 1);
        break;
    case Rounded: {
        const float rad = std::min(6.f, std::min(b.w, b.h) * .2f);
        r.rect(expand(b, 1), alpha(kRim, c.a), rad + 1, 3);
        r.rect(b, c, rad, 1);
        break;
    }
    default: {   // corners: a quarter of each side, at least 4 px
        const float lx = std::max(4.f, b.w * .25f), ly = std::max(4.f, b.h * .2f);
        const Point k[4] = {{b.x, b.y}, {b.r(), b.y}, {b.r(), b.b()}, {b.x, b.b()}};
        const float sx[4] = {1, -1, -1, 1}, sy[4] = {1, 1, -1, -1};
        for (int i = 0; i < 4; ++i) {
            rimmed_line(r, k[i], {k[i].x + sx[i] * lx, k[i].y}, c, 1.5f);
            rimmed_line(r, k[i], {k[i].x, k[i].y + sy[i] * ly}, c, 1.5f);
        }
        break;
    }
    }
}

Color health_color(float f) {
    f = clamp01(f);
    const Color red = rgb(0xef4444), amber = rgb(0xf5b83d), green = rgb(0x4ade80);
    return f > .5f ? mix(amber, green, (f - .5f) * 2) : mix(red, amber, f * 2);
}

Rect health(gfx::Renderer& r, Rect b, float f, float width) {
    const float w = std::max(1.f, std::round(width));
    const Rect bar{std::round(b.x) - w - 4, std::round(b.y), w, std::round(b.h)};
    health_bar(r, bar, f, true);
    return bar;
}

void health_bar(gfx::Renderer& r, Rect bar, float f, bool vertical) {
    f = clamp01(f);
    r.rect(expand(bar, 1), kRim);
    if (vertical) {
        const float filled = std::round(bar.h * f);
        r.rect({bar.x, bar.b() - filled, bar.w, filled}, health_color(f));
    } else {
        r.rect({bar.x, bar.y, std::round(bar.w * f), bar.h}, health_color(f));
    }
}

float label(gfx::Renderer& r, float x, float y, std::string_view s, Color c, int font) {
    const float w = r.text_width(s, font);
    const Point p{std::round(x - w * .5f), std::round(y)};
    r.text(p + Point{1, 1}, s, alpha(kRim, c.a), font);
    r.text(p, s, c, font);
    return r.font_height(font);
}

void orb(gfx::Renderer& r, Rect b, Color c, int style) {
    const Point m = b.center();
    const float s = std::clamp(std::min(b.w, b.h), 4.f, 40.f);
    switch (style) {
    case OrbBox: box(r, {m.x - s * .5f, m.y - s * .5f, s, s}, c, Full); break;
    case OrbCorners: box(r, {m.x - s * .5f, m.y - s * .5f, s, s}, c, Corners); break;
    case OrbCross: {
        const float a = std::max(3.f, s * .35f);
        rimmed_line(r, {m.x - a, m.y}, {m.x + a, m.y}, c, 1.5f);
        rimmed_line(r, {m.x, m.y - a}, {m.x, m.y + a}, c, 1.5f);
        break;
    }
    default:
        r.circle(m, 3.5f, alpha(kRim, c.a));
        r.circle(m, 2.5f, c);
        break;
    }
}

void ring(gfx::Renderer& r, Point center, float radius, Color c) {
    radius = std::max(radius, 2.f);
    r.circle(center, radius, alpha(kRim, c.a), 3.f);
    r.circle(center, radius, c, 1.5f);
}

bool sphere(const game::Frame& f, V3 center, float radius, Point& at, float& pixels) {
    Rect b;
    const V3 half{radius, radius, radius};
    if (!game::box_to_screen(f, center - half, center + half, b)) return false;
    at = b.center();
    // The cube around the sphere projects a little wider than the sphere:
    // its narrower side is the closer fit.
    pixels = std::min(b.w, b.h) * .5f;
    return true;
}

bool figure(gfx::Renderer& r, const game::Frame& f, const game::Hero& h, Color c, float t) {
    bool all = true;
    for (int i = 0; i < h.segments; ++i) {
        Point a, b;
        if (!game::to_screen(f, h.segment[i].a, a) || !game::to_screen(f, h.segment[i].b, b)) { all = false; continue; }
        r.line(a, b, alpha(kRim, c.a * .6f), t + 1.5f);
        r.line(a, b, c, t);
    }
    return all;
}

void portrait(gfx::Renderer& r, Rect at, const game::Hero& h, Color frame) {
    at = {std::round(at.x), std::round(at.y), std::round(at.w), std::round(at.h)};
    const float rad = std::round(at.w * .18f);
    r.rect(expand(at, 1), alpha(kRim, .8f), rad + 1);
    const game::kit::Hero* k = h.name[0] ? game::kit::hero_named(h.name) : nullptr;
    const ui::Icon pic =
        k ? ui::art::icon(k->icon.x, k->icon.y, k->icon.w, k->icon.h, ui::art::Look::Picture) : ui::Icon::None;
    if (!k || !ui::art::draw(r, at, pic, {1, 1, 1, 1}, rad)) {
        r.rect(at, rgb(0x23262d), rad);
        const char initial[2] = {h.name[0] ? h.name[0] : '?', 0};
        r.text_centered(at, initial, rgb(0xc9ccd3), ui::F_Small);
    }
    // The team/visibility colour on the frame, never a tint over the face: a
    // tinted portrait stops being recognisable.
    r.rect(at, frame, rad, 1);
}

namespace {
// Under each tile: its 2 px bar 2 px down, then, with pips, 2 px pips 2 px
// under that.
float under(bool pips) { return pips ? 8.f : 4.f; }
} // namespace

Point abilities_size(float size, bool vertical, bool pips) {
    size = std::round(size);
    const float gap = std::max(2.f, std::round(size * .12f)), u = under(pips);
    return vertical ? Point{size, 4 * (size + u) + 3 * gap} : Point{4 * size + 3 * gap, size + u};
}

float abilities(gfx::Renderer& r, Point at, float size, const game::Hero& h, float clock, bool vertical, bool pips) {
    size = std::round(size);
    const float gap = std::max(2.f, std::round(size * .12f)), u = under(pips);
    for (int i = 0; i < 4; ++i) {
        const game::abilities::Slot& s = h.slot[i];
        const Rect tile = vertical ? Rect{std::round(at.x), std::round(at.y + i * (size + u + gap)), size, size}
                                   : Rect{std::round(at.x + i * (size + gap)), std::round(at.y), size, size};
        // Its three upgrades: a mark each, lit once bought; none when the
        // tiers weren't read.
        if (pips && s.tiers >= 0) {
            const float pw = std::floor((size - 4) / 3);
            for (int t = 0; t < 3; ++t)
                r.rect({tile.x + t * (pw + 2), tile.b() + 6, pw, 2}, t < s.tiers ? rgb(0xc9b6ff) : rgb(0x343740));
        }
        const float rad = std::round(size * .2f);
        r.rect(expand(tile, 1), alpha(kRim, .8f), rad + 1);
        r.rect(tile, rgb(0x16181d, .85f), rad);
        const float left = s.known && !s.locked ? s.remaining(clock) : 0;
        const bool cooling = left > 0;
        const Rect glyph{tile.x + size * .14f, tile.y + size * .14f, size * .72f, size * .72f};
        // Bright when known ready, dim while it cools or isn't trained, in
        // between when the server doesn't say (another player's abilities).
        // Under a countdown it's only a hint, so the number reads.
        const float bright = cooling ? .14f : s.locked ? .3f : s.known ? .95f : .6f;
        bool drawn = false;
        if (s.kit) {
            const ui::Icon g =
                ui::art::icon(s.kit->icon.x, s.kit->icon.y, s.kit->icon.w, s.kit->icon.h, ui::art::Look::Glyph);
            drawn = ui::art::draw(r, glyph, g, rgb(0xffffff, bright));
        }
        if (!drawn) {
            char n[4];
            snprintf(n, sizeof n, "%d", i + 1);
            r.text_centered(tile, n, rgb(0x8a8f99), ui::F_Caption);
        }
        if (cooling) {
            char t[16];
            if (left < 10) snprintf(t, sizeof t, "%.1f", left);
            else snprintf(t, sizeof t, "%.0f", std::ceil(left));
            const gfx::FontId font = size >= 24 ? ui::F_Small : ui::F_Caption;
            r.text_centered({tile.x + 1, tile.y + 1, tile.w, tile.h}, t, rgb(0x000000, .9f), font);
            r.text_centered(tile, t, rgb(0xffffff), font);
        }
        // How far along: a thin bar under the tile, full and green when ready;
        // none when the cooldown isn't known or the ultimate isn't trained.
        if (s.known && !s.locked) {
            const float p = s.progress(clock);
            const Rect track{tile.x, tile.b() + 2, size, 2};
            r.rect(track, rgb(0x343740));
            r.rect({track.x, track.y, std::round(size * p), 2}, cooling ? rgb(0xf5b83d) : rgb(0x4ade80));
        }
    }
    return vertical ? abilities_size(size, true, pips).y : 4 * size + 3 * gap;
}

} // namespace gk::esp::mark
