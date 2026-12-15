#include "ui/hud.h"
#include "platform/notice.h"
#include "ui/internal.h"
#include "ui/menu.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gk::ui {
using namespace detail;

namespace {

constexpr float kMargin = 8;    // nearest a HUD item gets to the screen's edge
constexpr float kGap = 8;       // gap when snapping beside another item
constexpr float kSnap = 8;      // snap distance

// ---- the HUD items drawn this frame and last, for snapping and placing ----
// `placed`: the person put it there (a saved spot), so others make room for it.
struct Box { uint64_t id; Rect r; bool placed; };
constexpr int kMaxBoxes = 48;
Box g_prev[kMaxBoxes], g_cur[kMaxBoxes];
int g_nprev = 0, g_ncur = 0;
uint64_t g_frame = ~0ull;

void roll_frame() {
    if (g_frame == g.frame) return;
    memcpy(g_prev, g_cur, sizeof g_cur);
    g_nprev = g_ncur;
    g_ncur = 0;
    g_frame = g.frame;
}

void note_box(uint64_t id, Rect r, bool placed) {
    roll_frame();
    if (g_ncur < kMaxBoxes) g_cur[g_ncur++] = {id, r, placed};
}

bool apart(Rect a, Rect b) {
    return a.r() + kGap <= b.x || b.r() + kGap <= a.x || a.b() + kGap <= b.y || b.b() + kGap <= a.y;
}

// Where an item the person hasn't placed goes: `def` when that's free, else
// the first free spot further down, then in the next column to the right.
// Free means clear of every placed item and of the unplaced ones drawn
// before it this frame: drawing order settles it, so nothing chases anything
// from frame to frame.
Point free_spot(uint64_t id, float w, float h, Point def) {
    roll_frame();
    const float sw = R().width(), sh = R().height();
    auto blocker = [&](Rect me) -> const Rect* {
        for (int i = 0; i < g_ncur; ++i)
            if (g_cur[i].id != id && !apart(me, g_cur[i].r)) return &g_cur[i].r;
        for (int i = 0; i < g_nprev; ++i) {
            if (!g_prev[i].placed || g_prev[i].id == id) continue;
            bool drawn = false;   // this frame's copy, already checked
            for (int j = 0; j < g_ncur && !drawn; ++j) drawn = g_cur[j].id == g_prev[i].id;
            if (!drawn && !apart(me, g_prev[i].r)) return &g_prev[i].r;
        }
        return nullptr;
    };
    float x = def.x, y = def.y, right = def.x + w;
    for (int guard = 0; guard < 4 * kMaxBoxes; ++guard) {
        if (y + h > sh - kMargin) {   // this column is full: the next one
            x = right + kGap;
            y = def.y;
            right = x + w;
            if (x + w > sw - kMargin) return def;
        }
        const Rect* hit = blocker({x, y, w, h});
        if (!hit) return {x, y};
        right = std::max(right, hit->r());
        y = hit->b() + kGap;
    }
    return def;
}

// Guide lines to draw this frame: what the dragged item snapped to.
struct Guide { Point a, b; };
Guide g_guides[4];
int g_nguides = 0;

// One axis of snapping: the candidate nearest `v` within kSnap, or v.
struct Snap { float v; int which = -1; };
Snap snap_axis(float v, const float* cands, int n) {
    Snap best{v};
    float d = kSnap + 1;
    for (int i = 0; i < n; ++i) {
        const float e = std::fabs(cands[i] - v);
        if (e < d) { d = e; best = {cands[i], i}; }
    }
    return best;
}

Point g_grab{};   // where in the item being dragged the pointer took it

// Places a HUD item: its saved spot (or `def`), kept on screen, and while
// the menu is open dragged with snapping. Returns how hovered it is (0..1).
float place(uint64_t id, Rect& r, cfg::Int& px, cfg::Int& py, Point def) {
    const float sw = R().width(), sh = R().height();
    auto clamp_to_screen = [&](Point p) {
        return Point{std::clamp(p.x, kMargin, std::max(kMargin, sw - r.w - kMargin)),
                     std::clamp(p.y, kMargin, std::max(kMargin, sh - r.h - kMargin))};
    };
    const bool placed = px.get() >= 0 && py.get() >= 0;
    if (!placed) def = free_spot(id, r.w, r.h, def);
    Point at = clamp_to_screen({px.get() >= 0 ? (float)px.get() : def.x, py.get() >= 0 ? (float)py.get() : def.y});
    r.x = at.x; r.y = at.y;

    float hv = 0;
    if (menu_visible()) {
        const bool dragging = g.active == id;
        Press p;
        if (dragging || !menu_covers(In().mouse)) p = behave(id, r);
        if (p.pressed) g_grab = In().mouse - at;
        if (p.held) {
            Point want = clamp_to_screen(In().mouse - g_grab);
            if (!In().alt) {
                // Candidates: the screen's margins and centre, then every other
                // item's edges (lined up with them, or beside them).
                float xs[3 + kMaxBoxes * 4], ys[3 + kMaxBoxes * 4];
                int owner_x[3 + kMaxBoxes * 4]{}, owner_y[3 + kMaxBoxes * 4]{};
                int nx = 0, ny = 0;
                xs[nx++] = kMargin; xs[nx++] = sw - r.w - kMargin; xs[nx++] = std::round((sw - r.w) * .5f);
                ys[ny++] = kMargin; ys[ny++] = sh - r.h - kMargin; ys[ny++] = std::round((sh - r.h) * .5f);
                const int base = 3;
                for (int i = 0; i < g_nprev; ++i) {
                    const Rect& o = g_prev[i].r;
                    if (g_prev[i].id == id) continue;
                    for (float v : {o.x, o.r() - r.w, o.r() + kGap, o.x - kGap - r.w}) { owner_x[nx] = i; xs[nx++] = v; }
                    for (float v : {o.y, o.b() - r.h, o.b() + kGap, o.y - kGap - r.h}) { owner_y[ny] = i; ys[ny++] = v; }
                }
                const Snap sx = snap_axis(want.x, xs, nx), sy = snap_axis(want.y, ys, ny);
                want = clamp_to_screen({sx.v, sy.v});
                const Rect me{want.x, want.y, r.w, r.h};
                // Centre lines and other items get a guide; screen edges show themselves.
                g_nguides = 0;
                if (sx.which == 2) g_guides[g_nguides++] = {{sw * .5f, 0}, {sw * .5f, sh}};
                if (sy.which == 2) g_guides[g_nguides++] = {{0, sh * .5f}, {sw, sh * .5f}};
                if (sx.which >= base) {
                    const Rect& o = g_prev[owner_x[sx.which]].r;
                    const int k = (sx.which - base) % 4;
                    const float x = k == 0 ? o.x : k == 1 ? o.r() : k == 2 ? o.r() + kGap * .5f : o.x - kGap * .5f;
                    g_guides[g_nguides++] = {{x, std::min(o.y, me.y) - 6}, {x, std::max(o.b(), me.b()) + 6}};
                }
                if (sy.which >= base) {
                    const Rect& o = g_prev[owner_y[sy.which]].r;
                    const int k = (sy.which - base) % 4;
                    const float y = k == 0 ? o.y : k == 1 ? o.b() : k == 2 ? o.b() + kGap * .5f : o.y - kGap * .5f;
                    g_guides[g_nguides++] = {{std::min(o.x, me.x) - 6, y}, {std::max(o.r(), me.r()) + 6, y}};
                }
            }
            at = want;
            px.set((int)std::lround(at.x));
            py.set((int)std::lround(at.y));
            r.x = at.x; r.y = at.y;
        }
        if (p.hovered || p.held) g.cursor = 7;
        hv = ease_bool(id ^ 0x48, p.hovered || p.held, motion().hover);
    }
    note_box(id, r, px.get() >= 0 && py.get() >= 0);
    return hv;
}

void draw_guides() {
    const Color c = alpha(colors().accent, .7f);
    for (int i = 0; i < g_nguides; ++i) R().line(g_guides[i].a, g_guides[i].b, c, 1);
    g_nguides = 0;
}

// The card every HUD item sits on.
void card_back(Rect r, float hover, float opacity = 1) {
    const Palette& c = colors();
    const float rad = 7;
    R().shadow(r, rad, 18, alpha(c.shadow, .55f * opacity), {0, 6});
    R().rect(r, alpha(c.window, std::max(.9f, window_opacity()) * opacity), rad);
    R().rect(r, alpha(rgb(0xffffff), .06f * opacity), rad, 1);
    if (hover > .01f) R().rect(r, alpha(c.accent, .55f * hover * opacity), rad, 1);
}

} // namespace

void panel(const char* title, Icon ic, std::span<const PanelRow> rows, cfg::Int& px, cfg::Int& py,
           const PanelLook& look) {
    const char* empty = look.empty;
    if (rows.empty() && !(menu_visible() && empty)) return;
    const Palette& c = colors();
    const float pad = 10, title_h = 28, row_h = 20, gap = 16;

    // Sized to fit: the widest label, detail and value, side by side.
    float wl = 0, wd = 0, wv = 0;
    for (const PanelRow& r : rows) {
        wl = std::max(wl, tw(r.label, F_Small));
        if (r.detail) wd = std::max(wd, tw(r.detail, F_Caption));
        if (r.value) wv = std::max(wv, tw(r.value, F_Small));
    }
    if (rows.empty()) wl = tw(empty, F_Small);
    const float w = std::ceil(std::max({150.f, pad + 18 + tw(title, F_Title) + pad, pad + wl + gap + (wd > 0 ? wd + 8 : 0) + wv + pad}));
    const float h = title_h + std::max<size_t>(rows.size(), 1) * row_h + 6;

    const uint64_t id = id_of(title) ^ 0x70616e656cull;
    R().set_layer(kLayerHud);
    R().set_channel(gfx::Channel::Front);
    Rect r{0, 0, w, h};
    const float hv = place(id, r, px, py, {16, std::round(R().height() * look.home_y)});

    const float pulse = std::clamp(look.pulse, 0.f, 1.f);
    if (pulse > .01f) R().shadow(r, 7, 16, alpha(c.accent, .4f * pulse), {0, 0});   // a glow behind
    card_back(r, hv);
    if (pulse > .01f) R().rect(r, alpha(c.accent, .9f * pulse), 7, 1.5f);
    icon({r.x + pad + 6, r.y + title_h * .5f}, ic, c.accent, F_IconSmall);
    text({r.x + pad + 18, r.y + std::round((title_h - font_h(F_Title)) * .5f)}, title, c.text, F_Title);
    R().rect({r.x + pad, r.y + title_h - 1, r.w - 2 * pad, 1}, alpha(rgb(0xffffff), .06f));

    float y = r.y + title_h + 3;
    const float ty = std::round((row_h - font_h(F_Small)) * .5f);
    if (rows.empty()) text({r.x + pad, y + ty}, empty, c.faint, F_Small);
    for (const PanelRow& row : rows) {
        const float on = ease_bool(id ^ id_of(row.label), row.on, motion().state);
        text({r.x + pad, y + ty}, row.label, mix(c.muted, c.text, on), F_Small);
        float vx = r.r() - pad;
        if (row.value) {
            vx -= tw(row.value, F_Small);
            text({vx, y + ty}, row.value, mix(c.faint, c.label, on), F_Small);
        }
        if (row.detail) {
            const float dw = tw(row.detail, F_Caption);
            text({vx - 8 - dw, y + std::round((row_h - font_h(F_Caption)) * .5f)}, row.detail, c.faint, F_Caption);
        }
        y += row_h;
    }
    draw_guides();
}

Rect panel_body(uint64_t key, const char* title, Icon ic, Point body, cfg::Int& px, cfg::Int& py,
                const PanelLook& look, const PanelSize* size) {
    if (size && size->w && size->h)
        body = {std::clamp((float)size->w->get(), size->min.x, size->max.x),
                std::clamp((float)size->h->get(), size->min.y, size->max.y)};
    const bool has_body = body.x > 0 && body.y > 0;
    if (!has_body && !(menu_visible() && look.empty)) return {};
    const Palette& c = colors();
    const float pad = 10, title_h = 28;
    const float bw = has_body ? body.x : tw(look.empty, F_Small);
    const float bh = has_body ? body.y : 20;
    const float w = std::ceil(std::max({150.f, pad + 18 + tw(title, F_Title) + pad, pad + bw + pad}));
    const float h = std::ceil(title_h + 4 + bh + pad);

    const uint64_t id = (id_of(title) * 31 + key) ^ 0x626f6479ull;
    R().set_layer(kLayerHud);
    R().set_channel(gfx::Channel::Front);
    Rect r{0, 0, w, h};
    const float hv = place(id, r, px, py, {16, std::round(R().height() * look.home_y)});

    const float pulse = std::clamp(look.pulse, 0.f, 1.f);
    if (pulse > .01f) R().shadow(r, 7, 16, alpha(c.accent, .4f * pulse), {0, 0});
    card_back(r, hv);
    if (pulse > .01f) R().rect(r, alpha(c.accent, .9f * pulse), 7, 1.5f);
    icon({r.x + pad + 6, r.y + title_h * .5f}, ic, c.accent, F_IconSmall);
    text({r.x + pad + 18, r.y + std::round((title_h - font_h(F_Title)) * .5f)}, title, c.text, F_Title);
    R().rect({r.x + pad, r.y + title_h - 1, r.w - 2 * pad, 1}, alpha(rgb(0xffffff), .06f));
    draw_guides();
    const Rect inner{r.x + pad, r.y + title_h + 4, r.w - 2 * pad, bh};
    if (!has_body) {
        text({inner.x, inner.y + std::round((20 - font_h(F_Small)) * .5f)}, look.empty, c.faint, F_Small);
        return {};
    }

    // The resize grip: after the card's own drag, so a press on it wins.
    if (size && size->w && size->h && menu_visible()) {
        const Rect grip{r.r() - 16, r.b() - 16, 16, 16};
        const uint64_t gid = id ^ 0x67726970ull;
        static Point s_from_mouse{}, s_from_size{};
        Press p;
        if (g.active == gid || !menu_covers(In().mouse)) p = behave(gid, grip);
        if (p.pressed) {
            s_from_mouse = In().mouse;
            s_from_size = body;
        }
        if (p.held) {
            const Point d = In().mouse - s_from_mouse;
            size->w->set((int)std::lround(std::clamp(s_from_size.x + d.x, size->min.x, size->max.x)));
            size->h->set((int)std::lround(std::clamp(s_from_size.y + d.y, size->min.y, size->max.y)));
        }
        const float on = ease_bool(gid, p.hovered || p.held, motion().hover);
        if (p.hovered || p.held) g.cursor = 5;   // nwse
        // Three short diagonal strokes in the corner.
        const Color gc = mix(alpha(c.muted, .45f + .2f * hv), c.accent, on);
        for (int i = 0; i < 3; ++i) {
            const float o = 4.f + 3.5f * (float)i;
            R().line({r.r() - 4, r.b() - o}, {r.r() - o, r.b() - 4}, gc, 1.2f);
        }
    }
    return inner;
}

bool hud_pointer(Rect r, Point& at) {
    if (!menu_visible() || menu_covers(In().mouse) || blocked()) return false;
    if (!r.contains(In().mouse)) return false;
    at = In().mouse;
    return true;
}

void readout(Point at, const char* title, std::span<const ReadoutRow> rows) {
    const Palette& c = colors();
    const float pad = 9, row_h = 18, gap = 18;
    float wl = 0, wv = 0;
    for (const ReadoutRow& row : rows) {
        wl = std::max(wl, tw(row.label, F_Small));
        wv = std::max(wv, tw(row.value, F_Value));
    }
    const float title_w = title && *title ? tw(title, F_Title) : 0;
    const float title_h = title && *title ? 22.f : 4.f;
    const float w = std::ceil(std::max(title_w + 2 * pad, pad + wl + gap + wv + pad));
    const float h = std::ceil(title_h + rows.size() * row_h + 6);
    // Beside the pointer, flipped to stay on screen.
    Rect r{at.x + 14, at.y + 14, w, h};
    if (r.r() > R().width() - 4) r.x = at.x - 14 - w;
    if (r.b() > R().height() - 4) r.y = at.y - 14 - h;
    r.x = std::max(4.f, r.x);
    r.y = std::max(4.f, r.y);

    R().set_layer(kLayerTooltip);
    R().set_channel(gfx::Channel::Front);
    R().shadow(r, 6, 14, alpha(c.shadow, .6f), {0, 4});
    R().rect(r, c.overlay, 6);
    R().rect(r, c.overlay_border, 6, 1);
    float y = r.y + 4;
    if (title && *title) {
        text({r.x + pad, r.y + std::round((22 - font_h(F_Title)) * .5f) + 1}, title, c.text, F_Title);
        y = r.y + title_h;
    }
    for (const ReadoutRow& row : rows) {
        const float ty = std::round((row_h - font_h(F_Small)) * .5f);
        text({r.x + pad, y + ty}, row.label, c.muted, F_Small);
        const float vw = tw(row.value, F_Value);
        text({r.r() - pad - vw, y + std::round((row_h - font_h(F_Value)) * .5f)}, row.value,
             row.tinted ? row.tint : c.text, F_Value);
        y += row_h;
    }
    R().set_layer(kLayerHud);
}

// ---- notifications ---------------------------------------------------------

namespace {
struct Live {
    uint32_t id, rev;
    double seen;      // UI time it (or its latest repeat) appeared
    float y;          // eased offset from the anchor
    bool placed;      // y has been set once
};
Live g_live[8];
int g_nlive = 0;
uint32_t g_max_id = 0;   // the newest notice already taken in
constexpr uint64_t kNoticesId = 0x6e6f74696365ull;
} // namespace

void notices(cfg::Int& px, cfg::Int& py, float seconds) {
    const Palette& c = colors();
    const double t = g.time;
    constexpr float kW = 300, kPad = 10, kIn = .18f, kOut = .3f;

    // Take in what's new; restart one that was repeated.
    notice::Item items[8];
    const int n = notice::recent(items, 8);
    for (int i = 0; i < n; ++i) {
        const notice::Item& it = items[i];
        Live* l = nullptr;
        for (int k = 0; k < g_nlive; ++k) if (g_live[k].id == it.id) l = &g_live[k];
        if (!l && it.id > g_max_id) {
            if (g_nlive == 8) { memmove(g_live, g_live + 1, 7 * sizeof(Live)); --g_nlive; }
            g_live[g_nlive++] = {it.id, it.rev, t, 0, false};
            g_max_id = it.id;
        } else if (l && l->rev != it.rev) {
            l->rev = it.rev;
            l->seen = t;
        }
    }
    auto item_of = [&](uint32_t id) -> const notice::Item* {
        for (int i = 0; i < n; ++i) if (items[i].id == id) return &items[i];
        return nullptr;
    };
    auto life_of = [&](const notice::Item& it) { return it.kind == notice::Kind::Bad ? seconds * 2 : seconds; };
    // Drop the finished ones (and any the ring has already let go of).
    int keep = 0;
    for (int k = 0; k < g_nlive; ++k) {
        const notice::Item* it = item_of(g_live[k].id);
        if (it && t - g_live[k].seen < life_of(*it) + kOut) g_live[keep++] = g_live[k];
    }
    g_nlive = keep;

    const bool editing = menu_visible();
    if (g_nlive == 0 && !editing) return;

    R().set_layer(kLayerHud);
    R().set_channel(gfx::Channel::Front);
    const float sw = R().width(), sh = R().height();
    const float lh = font_h(F_Small) + 3;

    // The anchor: where the newest card sits; it is also the drag handle.
    Rect anchor{0, 0, kW, 34};
    const float hv = place(kNoticesId, anchor, px, py, {sw - kW - 16, std::round(sh * .2f)});
    const bool right = anchor.x + kW * .5f > sw * .5f;
    const bool up = anchor.y + anchor.h * .5f > sh * .5f;

    if (g_nlive == 0) {
        card_back(anchor, hv, .9f);
        icon({anchor.x + kPad + 7, anchor.y + anchor.h * .5f}, Icon::bell, c.faint, F_IconSmall);
        text({anchor.x + kPad + 22, anchor.y + std::round((anchor.h - font_h(F_Small)) * .5f)},
             "Notifications show up here", c.faint, F_Small);
        draw_guides();
        return;
    }

    // Newest at the anchor, older ones pushed away from it.
    float off = 0;
    for (int k = g_nlive - 1; k >= 0; --k) {
        Live& l = g_live[k];
        const notice::Item& it = *item_of(l.id);
        const float age = (float)(t - l.seen), life = life_of(it);

        char count[16] = "";
        if (it.count > 1) snprintf(count, sizeof count, "x%d", it.count);
        const float cw = count[0] ? tw(count, F_Caption) + 8 : 0;
        const float text_w = kW - kPad - 22 - kPad - cw;
        const char *starts[3], *ends[3];
        const int lines = std::max(1, wrap(it.text, F_Small, text_w, starts, ends, 3));
        const float h = std::max(34.f, std::round(lines * lh + 2 * 9));

        // Eases toward its slot: cards glide when a newer one arrives or an older one leaves.
        const float target = up ? -(off + h - anchor.h) : off;
        if (!l.placed) { l.y = target; l.placed = true; }
        l.y += (target - l.y) * (1 - std::exp(-g.dt / motion().move));
        off += h + 6;

        const float in = std::clamp(age / kIn, 0.f, 1.f), out = std::clamp((life + kOut - age) / kOut, 0.f, 1.f);
        const float ein = 1 - (1 - in) * (1 - in) * (1 - in);
        const float a = std::min(ein, out);
        if (a <= 0) continue;
        const float slide = (1 - ein) * 18 * (right ? 1 : -1);
        Rect r{anchor.x + slide, anchor.y + l.y, kW, h};

        card_back(r, k == g_nlive - 1 ? hv : 0, a);
        // Only problems get colour; everything else stays quiet.
        const Color tone = it.kind == notice::Kind::Bad ? c.bad : it.kind == notice::Kind::Warn ? c.warn : c.muted;
        const Icon ic = it.kind == notice::Kind::Bad ? Icon::error : it.kind == notice::Kind::Warn ? Icon::warning
                        : it.kind == notice::Kind::Good ? Icon::check : Icon::info;
        icon({r.x + kPad + 7, r.y + 9 + lh * .5f - 1}, ic, alpha(tone, a), F_IconSmall);
        for (int i = 0; i < lines; ++i)
            text({r.x + kPad + 22, r.y + 9 + i * lh}, starts[i], alpha(c.text, a), F_Small, ends[i]);
        if (count[0]) text({r.r() - kPad - cw + 8, r.y + 9 + std::round((lh - font_h(F_Caption)) * .5f)}, count,
                           alpha(c.faint, a), F_Caption);
    }
    draw_guides();
}

} // namespace gk::ui
