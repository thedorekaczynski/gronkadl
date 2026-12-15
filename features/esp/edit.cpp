// features/esp/edit.cpp - see edit.h.
#include "features/esp/edit.h"
#include "features/esp/settings.h"
#include "platform/events.h"
#include "ui/menu.h"
#include "ui/prefs.h"
#include "ui/theme.h"
#include "ui/ui.h"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gk::esp::edit {

namespace L = layout;

namespace {

// What the world pass drew this frame, in pixels.
struct Seen {
    uint32_t handle = 0;
    Rect box{};
    Items items{};
    L::Placed placed{};   // the saved layout's rects, for hit tests and drop slots
};
constexpr int kMaxSeen = 32;
Seen g_seen[kMaxSeen];
int g_nseen = 0;

struct Drag {
    uint32_t handle = 0;
    int element = -1;
    int side = 0, order = 0;
    Point press{};
    bool moved = false;
};
Drag g_drag;

const Seen* find(uint32_t handle) {
    for (int i = 0; i < g_nseen; ++i)
        if (g_seen[i].handle == handle) return &g_seen[i];
    return nullptr;
}

void forget(const ev::Frame&) { g_nseen = 0; }
GK_SUBSCRIBE(ev::frame, forget, ev::order::first);

Rect to_ui(Rect px, float k) { return {px.x / k, px.y / k, px.w / k, px.h / k}; }

// A faint band along the side of the box the element would go to.
void side_band(gfx::Renderer& r, Rect b, int side, Color c) {
    const float t = 3;
    Rect band;
    switch (side) {
    case L::Left: band = {b.x - t - 1, b.y, t, b.h}; break;
    case L::Right: band = {b.r() + 1, b.y, t, b.h}; break;
    case L::Top: band = {b.x, b.y - t - 1, b.w, t}; break;
    default: band = {b.x, b.b() + 1, b.w, t}; break;
    }
    r.rect(band, c, 1.5f);
}

// A small tag by the element: what it is, and what to do.
void tag(gfx::Renderer& r, Rect by, const char* text) {
    const ui::Palette& pal = ui::colors();
    const float w = r.text_width(text, ui::F_Small) + 12, h = 20;
    Rect t{std::round(by.center().x - w * .5f), std::round(by.y - h - 6), w, h};
    if (t.y < 4) t.y = std::round(by.b() + 6);
    r.rect(t, alpha(pal.overlay, .94f), 5);
    r.text({t.x + 6, t.y + 3}, text, pal.text, ui::F_Small);
}

// The HUD pass: the pointer against what the world pass drew.
void hud(gfx::Renderer& r) {
    if (!live()) { g_drag = {}; return; }
    const float k = ui::scale() > 0 ? ui::scale() : 1;
    const ui::Palette& pal = ui::colors();

    // What is under the pointer: the front-most hero's element (drawn last).
    const Point mouse_ui = ui::screen_pointer("esp-edit-peek", false).mouse;
    const Point m{mouse_ui.x * k, mouse_ui.y * k};
    int hit_seen = -1, hit_element = -1;
    if (g_drag.element < 0)
        for (int i = g_nseen - 1; i >= 0 && hit_seen < 0; --i)
            for (int e = L::kElements - 1; e >= 0; --e)
                if (g_seen[i].placed.shown[e] && expand(g_seen[i].placed.rect[e], 3).contains(m)) {
                    hit_seen = i;
                    hit_element = e;
                    break;
                }

    const ui::Pointer p = ui::screen_pointer("esp-edit-on-hero", hit_seen >= 0);
    if (p.pressed && hit_seen >= 0) {
        const Seen& s = g_seen[hit_seen];
        g_drag = {s.handle, hit_element, s.items[hit_element].side, s.items[hit_element].order, m, false};
    }

    if (g_drag.element < 0) {
        if (hit_seen >= 0) {
            const Rect at = to_ui(g_seen[hit_seen].placed.rect[hit_element], k);
            r.rect(expand(at, 3), alpha(pal.text, .7f), 4, 1);
            char t[64];
            snprintf(t, sizeof t, "%s: drag to move", L::name(hit_element));
            tag(r, expand(at, 3), t);
        }
        return;
    }

    // A drag: where it would go, on the hero it started on.
    const Seen* s = find(g_drag.handle);
    if (s) {
        const int e = g_drag.element;
        if (std::fabs(m.x - g_drag.press.x) + std::fabs(m.y - g_drag.press.y) > 3) g_drag.moved = true;
        g_drag.side = L::side_at(s->box, m, g_drag.side);
        g_drag.order = L::order_at(s->placed, s->items, e, g_drag.side, m);
        Items moved;
        memcpy(&moved, &s->items, sizeof moved);
        L::move(moved, e, g_drag.side, g_drag.order);
        const L::Placed now = L::place(s->box, moved, kElementGap);
        side_band(r, to_ui(s->box, k), g_drag.side, alpha(pal.accent, .7f));
        r.rect(expand(to_ui(now.rect[e], k), 3), alpha(pal.accent, .9f), 4, 1.5f);
        if (p.released) {
            if (g_drag.moved) save_spots(moved);
            g_drag = {};
            return;
        }
    }
    // Let go (or the hero went away mid-drag and the button is up).
    if (p.released || !p.held) g_drag = {};
}
GK_SUBSCRIBE(ev::draw_hud, hud, ev::order::late);

} // namespace

bool live() {
    return ui::menu_visible() && edit_on_screen.get() && ui::prefs::take_input.get();
}

void seen(uint32_t handle, Rect b, const Items& items) {
    if (g_nseen >= kMaxSeen) return;
    Seen& s = g_seen[g_nseen++];
    s.handle = handle;
    s.box = b;
    memcpy(&s.items, &items, sizeof s.items);
    s.placed = L::place(b, items, kElementGap);
}

void adjust(Items& items) {
    if (g_drag.element < 0 || !g_drag.moved) return;
    L::move(items, g_drag.element, g_drag.side, g_drag.order);
}

Rect noted_box(int i) { return i >= 0 && i < g_nseen ? g_seen[i].box : Rect{}; }
Rect noted_element(int i, int element) {
    if (i < 0 || i >= g_nseen || element < 0 || element >= L::kElements || !g_seen[i].placed.shown[element]) return {};
    return g_seen[i].placed.rect[element];
}

} // namespace gk::esp::edit
