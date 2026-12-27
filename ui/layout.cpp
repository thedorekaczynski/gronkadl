// Layout: columns, cards, rows, gears and the read-only rows.
#include "ui/internal.h"
#include "ui/menu.h"
#include "ui/profile.h"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gk::ui::detail {

void begin_columns(float x, float w, float y, int ncols, float gap) {
    g.ncols = std::clamp(ncols, 1, 2);
    g.colw = std::floor((w - gap * (g.ncols - 1)) / g.ncols);
    for (int i = 0; i < 2; ++i) { g.colx[i] = x + i * (g.colw + gap); g.coly[i] = y; }
    g.card = {};
    g.force_col = -1;
}
float columns_bottom() { return g.ncols == 2 ? std::max(g.coly[0], g.coly[1]) : g.coly[0]; }
bool card_visible() { return true; }

static void card_title() {
    Card& c = g.card;
    if (!c.open || c.titled) return;
    c.titled = c.shown = true;
    const Metrics& m = M();
    Point at{c.x + m.card_pad_x, c.top + std::round((m.card_title_h - font_h(F_Label)) * .5f) + 1};
    if (c.prefix[0]) {
        text(at, c.prefix, C().faint, F_Label);
        at.x += tw(c.prefix, F_Label) + 6;
        icon({at.x + 4, at.y + font_h(F_Label) * .5f}, Icon::chevron_right, C().faint, F_IconSmall);
        at.x += 14;
    }
    text(at, c.title, C().muted, F_Label);
    if (c.tag[0]) {
        const float w = tw(c.tag, F_Caption);
        const float y = c.top + std::round((m.card_title_h - font_h(F_Caption)) * .5f) + 1;
        text({c.x + c.w - m.card_pad_x - w, y}, c.tag, C().faint, F_Caption);
    }
}

void end_card() {
    flush_label();
    Card& c = g.card;
    if (!c.open) return;
    profile::end_card();
    c.open = false;
    if (!c.shown) return;
    const Metrics& m = M();
    const float bottom = g.lay.y + m.card_pad_bottom;
    const Rect box{c.x, c.top, c.w, bottom - c.top};
    // The card's surface goes under its rows now that its height is known.
    auto& r = R();
    r.set_channel(gfx::Channel::Back);
    r.shadow(box, m.radius_lg, 14, alpha(C().shadow, .28f), {0, 4});
    r.rect(box, C().surface, m.radius_lg);
    r.rect(box, alpha(C().border, .9f), m.radius_lg, 1);
    r.set_channel(gfx::Channel::Front);
    g.coly[c.col] = bottom + m.card_gap;
}

Rect key_hint_rect(const PendingLabel& l) {
    const float x = std::round(l.at.x + tw(l.text, F_Label) + 8);
    return {x, l.row.y + std::round((l.row.h - 16) * .5f), 22, 16};
}

void flush_label() {
    PendingLabel& l = g.label;
    if (!l.set) return;
    l.set = false;
    const Palette& c = C();
    const float saved = g.alpha;
    g.alpha = l.alpha;
    if (l.icon != Icon::None) icon(l.icon_at, l.icon, mix(c.muted, c.accent, .35f + .65f * l.lit), F_Icon);
    const Color ink = mix(c.muted, c.label, .5f + .5f * l.lit);
    const bool cut = text_fade(l.at, l.text, mix(ink, c.text, l.hover * .6f), F_Label, l.maxw, l.bg);
    // Marked on the row's record, for the harness's design check.
    if (cut)
        for (auto it = g.items.rbegin(); it != g.items.rend(); ++it)
            if (it->id == l.id) { it->cut = true; break; }
    if (l.hint) {
        // An unbound switch's key, where the label's room still holds it.
        const Rect h = key_hint_rect(l);
        const bool fits = !cut && h.r() <= l.at.x + l.maxw;
        snap(l.hint_id ^ 2, fits ? 1.f : 0.f);
        if (fits) {
            const Press hp = behave(l.hint_id, h);
            const float hv = ease_bool(l.hint_id ^ 1, hp.hovered, motion().hover);
            R().rect(h, A(alpha(c.chip, .5f + .5f * hv)), M().radius_sm);
            icon(h.center(), Icon::keyboard, mix(c.faint, c.label, hv), F_IconSmall);
            if (hp.hovered) {
                g.cursor = 2;
                snprintf(g.tip, sizeof g.tip, "Give it a key");
                g.tip_owner = l.hint_id; g.tip_anchor = h; g.tip_set = true;
            }
            if (hp.clicked) context_menu_for(l.hint, l.row);
        }
    }
    g.alpha = saved;
    if (cut && l.row.contains(In().mouse) && !blocked() && !g.tip_set) {
        // The full label, then the help, when the label had to be cut.
        snprintf(g.tip, sizeof g.tip, "%s%s%s", l.text, l.help && *l.help ? "\n" : "", l.help ? l.help : "");
        g.tip_owner = l.id; g.tip_anchor = l.row; g.tip_set = true;
    }
}

bool row(const RowSpec& s, RowOut& out) {
    flush_label();
    // Until this row is laid out, nothing may attach to "the row just drawn":
    // a filtered-out row must not lend its gear or swatch to the one before.
    g.row_id = 0; g.row_var = nullptr;
    const bool in_pop = g.depth > 0;
    if (g.filter && !in_pop) {
        const char* end = shown_end(s.label);
        char shown[128]; const size_t n = std::min<size_t>(end - s.label, sizeof shown - 1);
        memcpy(shown, s.label, n); shown[n] = 0;
        const bool match = g.card.title_match || icontains(shown, g.filter) || (s.help && icontains(s.help, g.filter)) ||
                           (s.var && icontains(s.var->path(), g.filter));
        if (!match) return false;
    }
    if (!in_pop) card_title();
    const Metrics& m = M();
    const float h = s.height > 0 ? s.height : s.stacked ? m.row_h + 12 : m.row_h;
    const Rect rr{g.lay.x, g.lay.y, g.lay.w, h};
    g.lay.y += h;
    const uint64_t id = id_of(s.label);
    out.id = id; out.row = rr;
    const float cw = s.ctrl_w > 0 ? s.ctrl_w : m.ctrl_w, ch = s.ctrl_h > 0 ? s.ctrl_h : m.ctrl_h;
    Rect ctrl = s.stacked ? Rect{rr.x, rr.y + h - ch - 4, rr.w, ch} : Rect{rr.r() - cw, rr.y + std::round((h - ch) * .5f), cw, ch};
    out.ctrl = ctrl;
    out.hovered = mouse_in(rr);
    out.press = {};
    const float hv = ease_bool(id ^ 0x40, out.hovered, motion().hover);
    // A quiet hover plate, reaching into the card's padding.
    const Color plate = mix(g.lay.bg, C().raised, .7f * hv);
    if (hv > .01f) R().rect({rr.x - 6, rr.y + 1, rr.w + 12, rr.h - 2}, A(plate), m.radius);
    const float lx = rr.x + (s.icon != Icon::None ? 23.f : 0.f);
    const float ly = s.stacked ? rr.y + 8 : rr.y + std::round((h - font_h(F_Label)) * .5f);
    PendingLabel& l = g.label;
    l = {};
    l.set = true;
    const char* end = shown_end(s.label);
    const size_t n = std::min<size_t>(end - s.label, sizeof l.text - 1);
    memcpy(l.text, s.label, n); l.text[n] = 0;
    l.at = {lx, ly};
    l.maxw = (s.stacked ? rr.r() - 64 : ctrl.x - 10) - lx;
    l.lit = s.lit; l.bg = plate; l.icon = s.icon;
    l.icon_at = {rr.x + 8, ly + font_h(F_Label) * .5f};
    l.hover = hv; l.row = rr; l.help = s.help; l.id = id; l.alpha = g.alpha;
    if (out.hovered && s.help && *s.help && !g.active) {
        snprintf(g.tip, sizeof g.tip, "%s", s.help);
        g.tip_owner = id; g.tip_anchor = rr; g.tip_set = true;
    }
    if (s.var && out.hovered && In().right_pressed) context_menu_for(s.var, rr);
    g.row_id = id; g.row_rect = rr; g.row_ctrl = ctrl; g.row_var = s.var;
    g.last_id = id; g.last_rect = rr; g.last_hovered = out.hovered;
    record(id, rr, s.kind, s.label, false);
    g.items.back().var = s.var;
    return true;
}

} // namespace gk::ui::detail

namespace gk::ui {
using namespace detail;

bool card(const char* title) { return card(title, nullptr); }

bool card(const char* title, const char* tag) {
    flush_label();
    if (g.card.open) end_card();
    const Metrics& m = M();
    Card& c = g.card;
    c = {};
    c.open = true;
    c.col = g.ncols < 2 ? 0 : g.force_col >= 0 ? g.force_col : g.coly[1] < g.coly[0] - .5f ? 1 : 0;
    c.x = g.colx[c.col]; c.w = g.colw; c.top = g.coly[c.col];
    snprintf(c.title, sizeof c.title, "%s", title);
    if (tag) snprintf(c.tag, sizeof c.tag, "%s", tag);
    if (g.title_prefix) snprintf(c.prefix, sizeof c.prefix, "%s", g.title_prefix);
    c.title_match = g.filter && icontains(title, g.filter);
    g.lay.x = c.x + m.card_pad_x; g.lay.w = c.w - 2 * m.card_pad_x;
    g.lay.y = c.top + m.card_title_h;
    g.lay.bg = C().surface;
    g.row_id = 0;
    profile::begin_card(title);
    if (!g.filter) card_title();
    return true;
}

void column(int c) { g.force_col = c < 0 ? -1 : std::min(c, 1); }

namespace {
// An open reveal: where its rows start, how far open it is, and what it
// changed to restore. Each one's full height is last frame's, for the clip.
struct Reveal {
    uint64_t id = 0;
    float top = 0, k = 1;
    bool clipped = false, disabled = false;
    Rect hit{};
};
Reveal g_reveals[4];
int g_nreveals = 0;
struct Height { uint64_t id; float h; };
Height g_heights[64];
int g_nheights = 0;
float* height_of(uint64_t id) {
    for (int i = 0; i < g_nheights; ++i) if (g_heights[i].id == id) return &g_heights[i].h;
    if (g_nheights == 64) g_nheights = 0;   // full: start over (a frame of wrong clip at worst)
    g_heights[g_nheights] = {id, -1};
    return &g_heights[g_nheights++].h;
}
} // namespace

bool begin_reveal(const char* name, bool shown) {
    flush_label();
    const uint64_t id = id_of(name) ^ 0x72657665ull;
    const float k = ease_bool(id, shown, motion().move);
    // Searching shows every row that matches, whatever the mode.
    if (g.filter) { shown = true; }
    if ((g.filter ? 1.f : k) < .002f) return false;
    if (g_nreveals == 4) return true;   // nested too deep: drawn as is (end_reveal pops nothing)
    Reveal& r = g_reveals[g_nreveals++];
    r = {};
    r.id = id; r.top = g.lay.y; r.k = g.filter ? 1.f : k;
    r.hit = g.lay.clip;
    if (r.k < .998f) {
        // Last frame's full height: the rows show as far as the reveal is open.
        const float* h = height_of(id);
        const float open = std::round((*h > 0 ? *h : 0) * r.k);
        const Rect vis{g.lay.x - 8, r.top, g.lay.w + 16, open};
        R().push_clip(intersect(vis, g.lay.clip));
        g.lay.clip = intersect(vis, g.lay.clip);
        r.clipped = true;
    }
    // Folding away, its rows take no input.
    r.disabled = !shown;
    if (r.disabled) begin_disabled(true);
    return true;
}

void end_reveal() {
    flush_label();
    if (!g_nreveals) return;
    const Reveal r = g_reveals[--g_nreveals];
    const float full = g.lay.y - r.top;
    *height_of(r.id) = full;
    if (r.disabled) end_disabled();
    if (r.clipped) {
        R().pop_clip();
        g.lay.clip = r.hit;
    }
    g.lay.y = r.top + std::round(full * r.k);
}

void heading(const char* s) {
    flush_label();
    if (g.filter && g.depth == 0) return;
    if (g.depth == 0) {
        g.card.shown = true;
        if (!g.card.titled) { g.card.titled = true; }
    }
    g.lay.y += 6;
    text({g.lay.x, g.lay.y + 4}, s, C().faint, F_Caption);
    g.lay.y += 20;
}

// Wrapped small text in the card. No box, no icon: a warning only reads warmer.
static void paragraph(Color ink, const char* buf) {
    if (g.filter && g.depth == 0 && !g.card.title_match && !icontains(buf, g.filter)) return;
    if (g.depth == 0) { g.card.shown = true; if (!g.card.titled) { g.card.titled = true; } }
    const char* s[16]; const char* e[16];
    const int n = std::min(16, wrap(buf, F_Small, g.lay.w, s, e, 16));
    const float lh = font_h(F_Small) + 3;
    g.lay.y += 4;
    for (int i = 0; i < n; ++i) R().text({g.lay.x, g.lay.y + i * lh}, std::string_view(s[i], e[i] - s[i]), A(ink), F_Small);
    g.lay.y += n * lh + 6;
}

void note(const char* fmt, ...) {
    flush_label();
    char buf[512];
    va_list va; va_start(va, fmt); vfmt(buf, sizeof buf, fmt, va); va_end(va);
    paragraph(C().muted, buf);
}

void callout(Tone tone, const char* fmt, ...) {
    flush_label();
    char buf[512];
    va_list va; va_start(va, fmt); vfmt(buf, sizeof buf, fmt, va); va_end(va);
    const Palette& p = C();
    const Color col = tone == Tone::Warn ? p.warn : tone == Tone::Bad ? p.bad : p.label;
    paragraph(mix(p.muted, col, .45f), buf);
}

// A value wider than the room beside the label goes on its own line under
// it, at the card's full width, so it is never cut short in a narrow card.
static void stat_impl(const char* label, Color ink, const char* value, Icon icon = Icon::None,
                      const char* help = nullptr) {
    const float vw = tw(value, F_Value) + 2;
    RowSpec s{label};
    s.kind = 's';
    s.icon = icon;
    s.help = help;
    if (vw > g.lay.w * .6f) {
        const float line = font_h(F_Value);
        s.stacked = true;
        // Split long unbroken values at a glyph boundary, keeping both lines readable.
        std::string_view tail(value);
        std::string_view first;
        if (vw - 2 > g.lay.w) {
            const size_t split = R().text_fit_count(tail, F_Value, std::min(vw * .5f, g.lay.w - 8));
            first = tail.substr(0, split);
            tail.remove_prefix(split);
        }
        const float extra = first.empty() ? 0.f : line + 2;
        s.height = M().row_h + line + 4 + extra;
        RowOut o;
        if (!row(s, o)) return;
        const float y = o.row.b() - line - 6;
        if (!first.empty()) R().text({o.row.x, y - extra}, first, A(ink), F_Value);
        const bool cut = R().text_fit({o.row.x, y}, tail, A(ink), F_Value, o.row.w);
        if (cut && o.hovered && !g.tip_set) {
            snprintf(g.tip, sizeof g.tip, "%s", value);
            g.tip_owner = o.id; g.tip_anchor = o.row; g.tip_set = true;
        }
        return;
    }
    s.ctrl_w = std::min(g.lay.w * .6f, vw);
    RowOut o;
    if (!row(s, o)) return;
    const float y = o.row.y + (o.row.h - font_h(F_Value)) * .5f;
    const float x = o.row.r() - vw + 2;
    R().text_fit({x, y}, value, A(ink), F_Value, o.row.r() - x);
}
void stat(const char* label, const char* fmt, ...) {
    char buf[160]; va_list va; va_start(va, fmt); vfmt(buf, sizeof buf, fmt, va); va_end(va);
    stat_impl(label, C().text, buf);
}
void stat_icon(Icon icon, const char* label, const char* help, const char* fmt, ...) {
    char buf[160]; va_list va; va_start(va, fmt); vfmt(buf, sizeof buf, fmt, va); va_end(va);
    stat_impl(label, C().text, buf, icon, help);
}
// A value in a tone: only the text changes colour (no dots, no pills).
void stat_tone(const char* label, Tone tone, const char* fmt, ...) {
    char buf[160]; va_list va; va_start(va, fmt); vfmt(buf, sizeof buf, fmt, va); va_end(va);
    const Palette& p = C();
    const Color col = tone == Tone::Warn ? p.warn : tone == Tone::Bad ? p.bad : tone == Tone::Accent ? p.accent
                    : tone == Tone::Neutral ? p.muted : p.text;
    stat_impl(label, col, buf);
}

Rect canvas(float height) {
    flush_label();
    if (g.filter && g.depth == 0 && !g.card.title_match) return {};
    if (g.depth == 0) { g.card.shown = true; if (!g.card.titled) { g.card.titled = true; } }
    const Rect r{g.lay.x, g.lay.y + 2, g.lay.w, height};
    g.lay.y += height + 6;
    return r;
}

Area area(const char* id, float height) {
    Area a;
    a.rect = canvas(height);
    if (a.rect.w <= 0 || a.rect.h <= 0) return a;
    const uint64_t key = id_of(id);
    const bool was_active = g.active == key;
    const Press p = behave(key, a.rect);
    record(key, a.rect, 'v', id, false);
    a.r = &R();
    a.mouse = In().mouse;
    a.press_at = In().press_at;
    a.hovered = p.hovered;
    a.pressed = p.pressed;
    a.held = p.held;
    a.released = was_active && In().released;
    a.right = p.right;
    a.double_click = p.double_click;
    R().push_clip(intersect(a.rect, g.lay.clip));
    return a;
}

void end_area() { R().pop_clip(); }

Pointer screen_pointer(const char* id, bool wants) {
    Pointer p;
    const uint64_t key = id_of(id);
    p.mouse = In().mouse;
    if (g.active == key) {
        // end_frame lets go of it on the release.
        p.held = In().down;
        p.released = In().released;
        g.cursor = 7;
        return p;
    }
    if (g.active || menu_covers(In().mouse) || !wants) return p;
    g.cursor = 7;
    if (In().pressed) {
        g.active = key;
        p.pressed = p.held = true;
    }
    return p;
}

bool gear(const char* help) {
    if (!g.row_id) return false;
    if (g.filter && g.depth == 0) { ++g.gear_inline; flush_label(); return true; }
    const Rect cog{g.row_ctrl.x - 28, g.row_rect.y + std::round((g.row_rect.h - 22) * .5f), 22, 22};
    if (g.label.set) g.label.maxw = std::min(g.label.maxw, cog.x - 6 - g.label.at.x);
    flush_label();
    const uint64_t id = g.row_id ^ 0x6ea7ull;
    const Press p = behave(id, cog);
    record(id, cog, 'g', g.label.text, false);
    const bool open = popover_open(id);
    const float hv = ease_bool(id, p.hovered || open, motion().hover);
    if (hv > .01f) R().rect(cog, A(alpha(C().raised, hv)), M().radius);
    icon(cog.center(), Icon::gear, mix(C().muted, C().text, hv), F_Icon);
    if (p.hovered) tooltip("%s", help ? help : "More options");
    if (p.clicked) { if (open) g.npop = g.depth; else open_popover(id, cog.center()); }
    const char* label = g.label.text;
    char title[128]; snprintf(title, sizeof title, "%s", label);
    if (!begin_popover(id, cog, 288, true)) return false;
    g.lay.bg = C().overlay;
    if (title[0]) {
        text({g.lay.x + 6, g.lay.y + 5}, title, C().muted, F_Caption);
        g.lay.y += 24;
    }
    g.lay.x += 6; g.lay.w -= 12;
    return true;
}

void end_gear() {
    if (g.gear_inline) { --g.gear_inline; return; }
    flush_label();
    g.lay.y += 2;
    end_popover();
}

} // namespace gk::ui
