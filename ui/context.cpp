// The engine: frames, ids, hit testing, motion, popovers, tooltips, helpers.
#include "ui/internal.h"
#include "ui/art.h"
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gk::ui::detail {

Ctx g;

// ---- ids -------------------------------------------------------------------------------
uint64_t hash(const void* data, size_t n, uint64_t seed) {
    uint64_t h = seed ^ 1469598103934665603ull;
    const auto* p = (const uint8_t*)data;
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h ? h : 1;
}
static uint64_t seed() { return g.nid ? g.ids[g.nid - 1] : 0x67726f6e6bull; }
uint64_t id_of(const char* s) { return hash(s, strlen(s), seed()); }
uint64_t id_of(int i) { return hash(&i, sizeof i, seed()); }
const char* shown_end(const char* s) { const char* e = strstr(s, "##"); return e ? e : s + strlen(s); }
bool icontains(const char* hay, const char* needle) {
    if (!hay || !needle || !*needle) return false;
    for (const char* h = hay; *h; ++h) {
        const char *a = h, *b = needle;
        while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { ++a; ++b; }
        if (!*b) return true;
    }
    return false;
}

// ---- interaction ---------------------------------------------------------------------------
bool blocked() {
    if (g.disabled > 0 || (g.pointer_blocked && !g.depth)) return true;
    // A popover owns the pixels it covered last frame against everything drawn
    // beneath it: the page under the first, the first under the second.
    for (int i = g.depth; i < g.npop; ++i) if (g.pops[i].prev.contains(g.in->mouse)) return true;
    return false;
}
bool mouse_in(Rect r) { return r.contains(g.in->mouse) && g.lay.clip.contains(g.in->mouse) && !blocked(); }

Press behave(uint64_t id, Rect r, bool allow_disabled) {
    Press p;
    const int saved = g.disabled;
    if (allow_disabled) g.disabled = 0;
    p.hovered = mouse_in(r);
    g.disabled = saved;
    if (p.hovered && g.in->pressed) {
        g.active = id; p.pressed = true;
        p.double_click = g.in->double_click;
    }
    p.held = g.active == id && g.in->down;
    if (g.active == id && g.in->released) { p.clicked = p.hovered; g.active = 0; }
    p.right = p.hovered && g.in->right_pressed;
    g.last_id = id; g.last_rect = r; g.last_hovered = p.hovered;
    return p;
}

// ---- motion -------------------------------------------------------------------------------
float ease(uint64_t key, float target, float tau) {
    auto it = g.anims.find(key);
    if (it == g.anims.end()) { g.anims[key] = {target, 0, g.frame}; return target; }
    Ctx::Anim& a = it->second; a.seen = g.frame;
    const float k = tau > 1e-4f ? 1.f - std::exp(-g.dt / tau) : 1.f;
    a.v += (target - a.v) * k;
    if (std::fabs(target - a.v) < 1e-3f) a.v = target;
    return a.v;
}
float ease_bool(uint64_t key, bool on, float tau) { return ease(key, on ? 1.f : 0.f, tau > 0 ? tau : motion().state); }

float spring(uint64_t key, float target, float response) {
    auto it = g.anims.find(key);
    if (it == g.anims.end()) { g.anims[key] = {target, 0, g.frame}; return target; }
    Ctx::Anim& a = it->second; a.seen = g.frame;
    // Critically damped: x'' = w^2 (target - x) - 2 w x'. `response` is the
    // time to cover ~90 % of the way. Sub-stepped so a long frame stays stable.
    const float w = 3.9f / std::max(response, .01f);
    float t = g.dt;
    while (t > 0) {
        const float h = std::min(t, 1.f / 240);
        const float acc = w * w * (target - a.v) - 2 * w * a.vel;
        a.vel += acc * h; a.v += a.vel * h;
        t -= h;
    }
    if (std::fabs(target - a.v) < .02f && std::fabs(a.vel) < .5f) { a.v = target; a.vel = 0; }
    return a.v;
}
float spring_from(uint64_t key, float origin, float target, float response) {
    return origin + spring(key, target - origin, response);
}
void snap(uint64_t key, float value) { g.anims[key] = {value, 0, g.frame}; }
float held(uint64_t key, float first) {
    auto it = g.anims.find(key);
    if (it == g.anims.end()) { g.anims[key] = {first, 0, g.frame}; return first; }
    it->second.seen = g.frame;
    return it->second.v;
}

// ---- text helpers -----------------------------------------------------------------------------
void vfmt(char* out, size_t n, const char* fmt, va_list va) { vsnprintf(out, n, fmt, va); out[n - 1] = 0; }
float tw(const char* s, int f, const char* end) {
    return g.r->text_width(std::string_view(s, (end ? end : shown_end(s)) - s), f);
}
void text(Point p, const char* s, Color c, int f, const char* end) {
    g.r->text(p, std::string_view(s, (end ? end : shown_end(s)) - s), A(c), f);
}
bool text_fade(Point p, const char* s, Color c, int f, float maxw, Color bg) {
    const char* e = shown_end(s);
    const std::string_view v(s, e - s);
    if (g.r->text_width(v, f) <= maxw + .5f) { g.r->text(p, v, A(c), f); return false; }
    // Clipped, then the last stretch is covered by a gradient to the row's
    // background: the end of a long label dissolves instead of ending in "...".
    g.r->push_clip({p.x, p.y - 4, maxw, font_h(f) + 8});
    g.r->text(p, v, A(c), f);
    g.r->pop_clip();
    const float fade = std::min(22.f, maxw * .4f);
    g.r->hgradient({p.x + maxw - fade, p.y - 2, fade + 1, font_h(f) + 4}, alpha(bg, 0), bg);
    return true;
}
void icon(Point center, Icon i, Color c, int f) {
    if (i == Icon::None || draw_art(center, i, c, f)) return;   // art: ui/art.h
    g.r->icon(center, (uint32_t)i, A(c), f);
}
void focus_ring(Rect r, float radius, float a) {
    if (a <= .01f) return;
    g.r->rect(expand(r, 1.5f), A(alpha(C().accent, .55f * a)), radius + 1.5f, 1.5f);
}
int wrap(const char* s, int f, float maxw, const char** starts, const char** ends, int cap) {
    int lines = 0;
    const char* line = s;
    while (*line) {
        const char* end = line; const char* fit = nullptr;
        for (;;) {
            const char* word = end; while (*word == ' ') ++word;
            const char* we = word; while (*we && *we != ' ' && *we != '\n') ++we;
            if (g.r->text_width(std::string_view(line, we - line), f) > maxw && fit) break;
            end = we; fit = we;
            if (!*we || *we == '\n') break;
        }
        if (lines < cap) { starts[lines] = line; ends[lines] = end; }
        ++lines;
        line = end; while (*line == ' ') ++line;
        if (*line == '\n') ++line;
    }
    return lines;
}

void record(uint64_t id, Rect r, char kind, const char* label, bool cut) {
    Item it{}; it.id = id; it.rect = r; it.clip = g.lay.clip; it.kind = kind; it.cut = cut;
    if (label) { const char* e = shown_end(label); const size_t n = std::min<size_t>(e - label, sizeof it.label - 1); memcpy(it.label, label, n); }
    g.items.push_back(it);
}

// ---- popovers ----------------------------------------------------------------------------------
bool any_popover() { return g.npop > 0; }
bool over_popover(Point p) {
    for (int i = 0; i < g.npop; ++i) if (g.pops[i].prev.contains(p)) return true;
    return false;
}
bool popover_open(uint64_t id) { return g.depth < g.npop && g.pops[g.depth].id == id; }
void open_popover(uint64_t id, Point origin) {
    g.npop = std::min(g.depth, kMaxPopovers - 1);
    Popover& p = g.pops[g.npop++];
    p = {};
    p.id = id; p.opened = g.frame; p.t0 = g.time; p.origin = origin;
}
// Inside a popover: closes it (and anything above). Outside: closes the
// popover this level owns (a select box clicked again).
void close_popover() { g.npop = std::max(0, g.depth > 0 ? g.depth - 1 : 0); }
void close_all_popovers() { g.npop = 0; }

Rect place(Rect a, float w, float h, bool beside) {
    const float sw = g.r->width(), sh = g.r->height(), gap = 6, margin = 8;
    Rect r{};
    if (beside) {
        r = {a.r() + gap, a.y - 6, w, h};
        if (r.r() > sw - margin) r.x = a.x - gap - w;
    } else {
        r = {a.x, a.b() + gap, w, h};
        if (r.b() > sh - margin && a.y - gap - h > margin) r.y = a.y - gap - h;
        if (r.r() > sw - margin) r.x = a.r() - w;
    }
    r.x = std::clamp(r.x, margin, std::max(margin, sw - margin - w));
    r.y = std::clamp(r.y, margin, std::max(margin, sh - margin - h));
    return r;
}

bool begin_popover(uint64_t id, Rect anchor, float width, bool beside) {
    if (!popover_open(id)) return false;
    Popover& p = g.pops[g.depth];
    p.seen = true;
    p.width = width;
    p.saved = g.lay;
    p.saved_layer = g.r->layer();
    // Height is last frame's; the first frame measures off-screen-safe.
    const float h = p.prev.h > 0 ? p.prev.h : 40;
    const Rect box = place(anchor, width, h, beside);
    p.box = box;
    g.r->set_layer(kLayerPopover + std::min(g.depth, kMaxPopovers - 1));
    g.r->set_channel(gfx::Channel::Front);
    p.mark = g.r->mark();
    ++g.depth;
    const float pad = M().popover_pad;
    g.lay.x = box.x + pad; g.lay.w = box.w - 2 * pad; g.lay.y = box.y + pad;
    g.lay.clip = {0, 0, g.r->width(), g.r->height()};
    return true;
}

void end_popover() {
    --g.depth;
    Popover& p = g.pops[g.depth];
    const float pad = M().popover_pad;
    const Rect box{p.box.x, p.box.y, p.box.w, std::max(16.f, g.lay.y + pad - p.box.y)};
    p.rect = box;
    // The frame goes under the content (Back channel) now that its height is known.
    auto& r = *g.r;
    r.set_channel(gfx::Channel::Back);
    r.shadow(box, M().radius_lg, 26, alpha(C().shadow, .55f), {0, 10});
    r.shadow(box, M().radius_lg, 4, alpha(C().shadow, .35f), {0, 1});
    r.rect(box, C().overlay, M().radius_lg);
    r.rect(box, C().overlay_border, M().radius_lg, 1);
    r.set_channel(gfx::Channel::Front);
    // Opening: fade in while growing from 96 % toward the anchor.
    const float t = out_cubic((float)((g.time - p.t0) / motion().popover));
    if (t < 1) {
        const Point o{std::clamp(p.origin.x, box.x, box.r()), std::clamp(p.origin.y, box.y, box.b())};
        r.scale_since(p.mark, o, .96f + .04f * t);
        r.fade_since(p.mark, t);
    }
    g.lay = p.saved;
    r.set_layer(p.saved_layer);
}

// ---- tooltip ---------------------------------------------------------------------------------
void draw_tooltip() {
    g.tip_rect = {};
    const bool want = g.tip_set && g.tip[0];
    if (want && g.tip_owner != g.tip_shown) { g.tip_shown = g.tip_owner; g.tip_since = g.time; }
    if (!want) { g.tip_shown = 0; }
    const bool show = want && g.time - g.tip_since >= motion().tooltip_delay && !g.active;
    g.tip_alpha = show ? std::min(1.f, g.tip_alpha + g.dt / .09f) : 0;
    if (g.tip_alpha <= 0) return;
    auto& r = *g.r;
    const float maxw = 260, padx = 9, pady = 7;
    const char* starts[12]; const char* ends[12];
    const int lines = std::min(12, wrap(g.tip, F_Small, maxw, starts, ends, 12));
    float w = 0;
    for (int i = 0; i < lines; ++i) w = std::max(w, r.text_width(std::string_view(starts[i], ends[i] - starts[i]), F_Small));
    const float lh = font_h(F_Small) + 3;
    const float bw = std::ceil(w + 2 * padx), bh = std::ceil(lines * lh - 3 + 2 * pady);
    // Below the row it explains and below the pointer, which reaches
    // `pointer` under its tip, aligned to it; above the row when there's no
    // room. An anchor with no width is the edge beside what it explains (the
    // sidebar's icons): the box starts there, centred on it, clear of the
    // pointer on the icon.
    const Rect a = g.tip_anchor;
    const Point m = g.in->mouse;
    const float reach = std::clamp(g.in->pointer, 0.f, 64.f);
    Rect box{m.x - 12, std::max(a.b() + 6, m.y + reach + 4), bw, bh};
    if (a.w <= 0) box = {a.x, a.y + (a.h - bh) * .5f, bw, bh};
    else if (box.b() > r.height() - 8) box.y = std::min(a.y, m.y) - 6 - bh;
    box.x = std::clamp(box.x, 8.f, std::max(8.f, r.width() - 8 - bw));
    box.y = std::clamp(box.y, 8.f, std::max(8.f, r.height() - 8 - bh));
    g.tip_rect = box;
    r.set_layer(kLayerTooltip);
    r.set_channel(gfx::Channel::Front);
    const float k = g.tip_alpha;
    r.shadow(box, M().radius, 14, alpha(C().shadow, .45f * k), {0, 5});
    r.rect(box, alpha(C().overlay, k), M().radius);
    r.rect(box, alpha(C().overlay_border, k), M().radius, 1);
    for (int i = 0; i < lines; ++i)
        r.text({box.x + padx, box.y + pady + i * lh}, std::string_view(starts[i], ends[i] - starts[i]), alpha(C().label, k), F_Small);
    r.set_layer(kLayerMenu);
}

} // namespace gk::ui::detail

namespace gk::ui {
using namespace detail;

void push_id(const char* s) { if (g.nid < 32) { const uint64_t id = id_of(s); g.ids[g.nid++] = id; } }
void push_id(int i) { if (g.nid < 32) { const uint64_t id = id_of(i); g.ids[g.nid++] = id; } }
void pop_id() { if (g.nid) --g.nid; }
bool typing() { return g.focus != 0 || g.capture != 0; }
double time() { return g.time; }

void begin_disabled(bool d) {
    if (g.ndstack < 16) g.dstack[g.ndstack++] = d ? 1 : 0;
    if (d) { ++g.disabled; g.alpha = .4f; }
}
void end_disabled() {
    if (!g.ndstack) return;
    if (g.dstack[--g.ndstack]) --g.disabled;
    g.alpha = g.disabled > 0 ? .4f : 1.f;
}
void tooltip(const char* fmt, ...) {
    if (!g.last_hovered || g.active) return;
    va_list va; va_start(va, fmt); vfmt(g.tip, sizeof g.tip, fmt, va); va_end(va);
    g.tip_owner = g.last_id; g.tip_anchor = g.last_rect; g.tip_set = true;
}

void area_tooltip(Rect part, const char* fmt, ...) {
    if (g.active) return;
    va_list va; va_start(va, fmt); vfmt(g.tip, sizeof g.tip, fmt, va); va_end(va);
    const float at[2] = {part.x, part.y};   // each part waits on its own
    g.tip_owner = hash(at, sizeof at, g.last_id);
    g.tip_anchor = part;
    g.tip_set = true;
}

void begin_frame(gfx::Renderer& r, gfx::Input& in, double time) {
    g.r = &r; g.in = &in; ++g.frame;
    g.dt = g.last_time > 0 ? (float)std::clamp(time - g.last_time, 0.0, .1) : 1.f / 60;
    g.last_time = time; g.time = time;
    refresh_theme();
    if (g.pending_focus) { g.focus = g.pending_focus; g.pending_focus = 0; g.edit.id = 0; }
    g.focus_seen = g.capture_seen = false;
    for (int i = 0; i < g.npop; ++i) { g.pops[i].prev = g.pops[i].rect; g.pops[i].rect = {}; g.pops[i].seen = false; }
    if (g.npop) {
        int hit = -1;   // the deepest popover under the cursor
        for (int i = g.npop - 1; i >= 0 && hit < 0; --i) if (g.pops[i].prev.contains(in.mouse)) hit = i;
        // A press outside the innermost popover closes every level above the
        // one it landed in, and goes no further: it must not also click what is
        // under it. A right press closes the same way but carries on, so a
        // right-click on another row moves the menu there in one click.
        const bool settled = g.frame > g.pops[g.npop - 1].opened + 1;
        if (settled && hit < g.npop - 1) {
            if (in.pressed) { g.npop = hit + 1; in.pressed = false; }
            else if (in.right_pressed) g.npop = hit + 1;
        }
        // Esc closes the innermost one, unless a field or key chip inside it is
        // using Esc to cancel itself.
        if (g.npop && in.key_pressed(VK_ESCAPE) && !g.capture && !g.focus) { --g.npop; in.consume_key(VK_ESCAPE); }
        if (in.wheel != 0 && hit < 0) g.npop = 0;
    }
    g.depth = 0;
    g.lay = {};
    g.lay.clip = {0, 0, r.width(), r.height()};
    g.alpha = 1; g.disabled = 0; g.ndstack = 0; g.nid = 0;
    g.items.clear();
    g.tip_set = false;
    g.card = {}; g.filter = nullptr; g.gear_inline = 0;
    g.row_id = 0; g.row_var = nullptr;
    g.cursor = 0;
}

void end_frame() {
    draw_context_menu();
    // Popovers that were not drawn this frame (their owner scrolled away or its
    // page changed) close, with everything above them.
    for (int i = 0; i < g.npop; ++i) if (!g.pops[i].seen && g.frame > g.pops[i].opened) { g.npop = i; break; }
    if (!g.focus_seen) g.focus = 0;
    if (!g.capture_seen) g.capture = 0;
    if (g.in->released) g.active = 0;
    draw_tooltip();
    // Forget animation state not touched for a while.
    if (g.frame % 300 == 0)
        for (auto it = g.anims.begin(); it != g.anims.end();) it = g.frame - it->second.seen > 600 ? g.anims.erase(it) : ++it;
}

} // namespace gk::ui
