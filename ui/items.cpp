// Rows for things switched on and off, what one asks for before it is, a
// row of buttons, facts and output. Drawn like the rows around them: the
// same icon and label places, hover plate and switch.
#include "ui/internal.h"
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace gk::ui::detail {
namespace {

void show_card() {
    if (g.depth == 0) {
        g.card.shown = true;
        if (!g.card.titled) g.card.titled = true;
    }
}

// When each ask() was first and last drawn, by its id: one drawn again after
// a gap is new again.
struct Seen { uint64_t first = 0, last = 0; };
std::unordered_map<uint64_t, Seen> g_seen;
// Where the last item() row ended: an ask() right under it is set in under
// its text.
float g_item_end = -1;

Color tone_color(Tone t) {
    const Palette& c = C();
    switch (t) {
    case Tone::Good: return c.good;
    case Tone::Warn: return c.warn;
    case Tone::Bad: return c.bad;
    case Tone::Info: return c.info;
    case Tone::Accent: return c.accent;
    case Tone::Neutral: break;
    }
    return c.muted;
}

} // namespace
} // namespace gk::ui::detail

namespace gk::ui {
using namespace detail;

// ---- buttons in a row ------------------------------------------------------------------------------

int actions(std::initializer_list<Action> list) {
    flush_label();
    if (g.filter && g.depth == 0 && !g.card.title_match) return -1;
    show_card();
    const float h = M().ctrl_h + 4, gap = 6;
    float x = g.lay.x, y = g.lay.y + 6;
    int hit = -1, i = 0;
    for (const Action& a : list) {
        const float w = std::ceil(tw(a.label, F_Label)) + (a.icon != Icon::None ? 20.f : 0.f) + 24;
        if (x > g.lay.x && x + w > g.lay.x + g.lay.w) {
            x = g.lay.x;
            y += h + gap;
        }
        const Rect r{x, y, w, h};
        if (button_at(id_of(a.label) ^ 0xac71, r, a.label, a.style, a.icon)) hit = i;
        if (a.help && g.last_hovered) tooltip("%s", a.help);
        x += w + gap;
        ++i;
    }
    g.lay.y = y + h + 8;
    return hit;
}

// ---- a row with a switch ---------------------------------------------------------------------------

ItemResult item(const ui::Item& it) {
    ItemResult out;
    flush_label();
    if (g.filter && g.depth == 0 && !g.card.title_match && !icontains(it.title, g.filter) &&
        !(it.line && icontains(it.line, g.filter)))
        return out;
    show_card();
    const Metrics& m = M();
    const Palette& c = C();
    const char* line = it.trouble ? it.trouble : it.line;
    const float h = line ? m.row_h + 16 : m.row_h;
    const Rect rr{g.lay.x, g.lay.y, g.lay.w, h};
    g.lay.y += h;
    const uint64_t id = id_of(it.id);

    const Rect sw{rr.r() - m.switch_w, rr.y + std::round((h - m.switch_h) * .5f), m.switch_w, m.switch_h};
    begin_disabled(it.locked);
    const Press ps = behave(id ^ 0x5717, {sw.x - 6, rr.y, sw.w + 6, h});
    end_disabled();
    record(id ^ 0x5717, sw, 't', it.title, false);
    // Left of the switch: the gear's place (gear() puts its cog there), then
    // the arrows.
    const float controls_l = it.gear ? sw.x - 28 : sw.x - 6;
    // Up above down, in one narrow column.
    constexpr float kArrow = 20;
    const float arrow_h = std::min(18.f, std::floor((h - 6) * .5f));
    const float arrows_l = it.movable ? controls_l - 4 - kArrow : controls_l;
    const Rect body{rr.x - 6, rr.y, arrows_l - (rr.x - 6), h};
    const Press pb = behave(id, body);
    record(id, body, 'i', it.title, false);
    g.items.back().var = it.var;
    if (it.var && (pb.hovered || ps.hovered) && In().right_pressed) context_menu_for(it.var, rr);

    const float hv = ease_bool(id ^ 0x40, pb.hovered || ps.hovered, motion().hover);
    const float sel = ease_bool(id ^ 0x41, it.open, motion().state);
    const Color plate = mix(g.lay.bg, c.raised, .7f * std::max(hv, .8f * sel));
    if (hv > .01f || sel > .01f) R().rect({rr.x - 6, rr.y + 1, rr.w + 12, h - 2}, A(plate), m.radius);

    // The name's line, placed as a row's label; the line under it.
    const float lit = ease_bool(id ^ 0x11, it.on, motion().state);
    const float ty = line ? rr.y + 6 : rr.y + std::round((h - font_h(F_Label)) * .5f);
    const float x0 = rr.x + (it.icon != Icon::None ? 23.f : 0.f);
    const float right = arrows_l - 6;
    if (it.icon != Icon::None)
        icon({rr.x + 8, ty + font_h(F_Label) * .5f}, it.icon, mix(c.muted, c.accent, .35f + .65f * lit), F_Icon);

    const float title_w = tw(it.title, F_Label), meta_w = it.meta ? tw(it.meta, F_Caption) + 6 : 0;
    const float side_w = it.side ? tw(it.side, F_Small) : 0;
    // The side text only where it leaves the name whole.
    const bool side = it.side && right - side_w > x0 + title_w + meta_w + 16;
    const float title_r = side ? right - side_w - 12 : right;
    const Color ink = mix(mix(c.muted, c.label, .5f + .5f * lit), c.text, hv * .6f);
    const bool cut_title = text_fade({x0, ty}, it.title, ink, F_Label, title_r - x0, plate);
    if (it.meta && !cut_title && x0 + title_w + meta_w < title_r)
        text({x0 + title_w + 6, ty + font_h(F_Label) - font_h(F_Caption)}, it.meta, c.faint, F_Caption);
    Rect side_r{};
    if (side) {
        side_r = {right - side_w, ty, side_w, font_h(F_Label)};
        text({side_r.x, ty + font_h(F_Label) - font_h(F_Small)}, it.side, c.faint, F_Small);
    }
    bool cut_line = false;
    if (line) {
        const Color lc = it.trouble ? mix(c.muted, tone_color(it.trouble_tone), .85f) : c.muted;
        cut_line = text_fade({x0, ty + font_h(F_Label) + 2}, line, lc, F_Small, right - x0, plate);
    }

    const bool over_side = side && pb.hovered && side_r.contains(In().mouse);
    if (over_side && it.side_help) area_tooltip(side_r, "%s", it.side_help);
    else if (pb.hovered && (cut_title || cut_line))
        area_tooltip({x0, rr.y, right - x0, h}, "%s%s%s", it.title, line ? "\n" : "", line ? line : "");
    else if (pb.hovered && it.help && *it.help)
        area_tooltip({x0, rr.y, right - x0, h}, "%s", it.help);
    if (pb.hovered && it.openable) g.cursor = 2;
    out.opened = it.openable && pb.clicked;

    if (it.movable) {
        // Up, then down; the one that can't move it is dimmed.
        char label[64];
        for (int k = 0; k < 2; ++k) {
            const bool up = k == 0;
            const Rect b{arrows_l, rr.y + std::round((h - 2 * arrow_h - 2) * .5f) + k * (arrow_h + 2), kArrow, arrow_h};
            const uint64_t aid = id ^ (up ? 0xa7f1ull : 0xa7f2ull);
            const bool stuck = up ? it.first : it.last;
            begin_disabled(stuck);
            const Press pa = behave(aid, b);
            snprintf(label, sizeof label, "%s %s", it.title, up ? "up" : "down");
            record(aid, b, 'u', label, false);
            const float ah = ease_bool(aid, pa.hovered, motion().hover);
            if (ah > .01f) R().rect(b, A(alpha(c.raised, ah)), m.radius);
            icon(b.center(), up ? Icon::chevron_up : Icon::chevron_down,
                 stuck ? c.faint : mix(c.muted, c.text, ah), F_IconSmall);
            if (pa.hovered) area_tooltip(b, "%s", up ? "Answer before the one above" : "Answer after the one below");
            if (pa.clicked) out.moved = up ? -1 : 1;
            end_disabled();
        }
    }

    begin_disabled(it.locked);
    out.flipped = switch_at(id ^ 0x5717, sw, it.on, ps);
    end_disabled();
    g.last_id = id; g.last_rect = rr; g.last_hovered = pb.hovered || ps.hovered;
    g_item_end = g.lay.y;
    // A gear hung on this row sits in the room left for it, titled with
    // the row's name.
    g.row_id = it.gear ? id : 0;
    g.row_var = nullptr;
    if (it.gear) {
        g.row_rect = rr;
        g.row_ctrl = sw;
        snprintf(g.label.text, sizeof g.label.text, "%s", it.title);
    }
    return out;
}

// ---- what something asks for -----------------------------------------------------------------------

int ask(const char* id_text, const char* heading, const AskLine* lines, int n, const char* yes, const char* no) {
    flush_label();
    if (g.filter && g.depth == 0) return -1;
    show_card();
    const Metrics& m = M();
    const Palette& c = C();
    const uint64_t id = id_of(id_text) ^ 0x7e71;

    // On the fields' colour; under a row, set in under its text.
    const float indent = g.lay.y == g_item_end ? 23.f : 0.f;
    const float pad = 10, x = g.lay.x + indent, w = g.lay.w - indent;
    const float lh = font_h(F_Small) + 3, new_w = tw("new", F_Caption) + 8;
    const float text_x = x + pad + 18, text_w = w - 2 * pad - 18 - new_w;
    const char* s[8]; const char* e[8];
    float hgt = pad + font_h(F_Small) + 6;
    for (int i = 0; i < n; ++i) hgt += std::min(8, wrap(lines[i].text, F_Small, text_w, s, e, 8)) * lh + 4;
    const float bh = m.ctrl_h + 4;
    hgt += 6 + bh + pad;
    const Rect box{x, g.lay.y + 2, w, hgt};
    g.lay.y = box.b() + 8;

    // Seen whole when it appears: for its first frames the page scrolls to
    // show it with the row above.
    Seen& seen = g_seen[id];
    if (seen.last + 1 != g.frame) seen.first = g.frame;
    seen.last = g.frame;
    if (g.frame < seen.first + 3) {
        const float above = indent > 0 ? m.row_h + 16 : 0.f;
        g.reveal = {box.x, box.y - g.content_top - above, box.w, box.h + above};
        g.reveal_set = true;
    }

    R().rect(box, A(c.field), m.radius);
    float y = box.y + pad;
    text({x + pad, y}, heading, c.label, F_Small);
    y += font_h(F_Small) + 6;
    for (int i = 0; i < n; ++i) {
        const int nl = std::min(8, wrap(lines[i].text, F_Small, text_w, s, e, 8));
        const Color ic = lines[i].fresh ? c.warn : c.muted;
        icon({x + pad + 6, y + font_h(F_Small) * .5f}, lines[i].icon, ic, F_IconSmall);
        for (int j = 0; j < nl; ++j)
            R().text({text_x, y + j * lh}, std::string_view(s[j], e[j] - s[j]), A(c.text), F_Small);
        if (lines[i].fresh) text({box.r() - pad - new_w + 8, y + 1}, "new", c.warn, F_Caption);
        y += nl * lh + 4;
    }
    y += 6;
    const float yw = std::ceil(tw(yes, F_Label)) + 28, nw = std::ceil(tw(no, F_Label)) + 24;
    const Rect yr{box.r() - pad - yw, y, yw, bh}, nr{yr.x - 6 - nw, y, nw, bh};
    int hit = -1;
    if (button_at(id ^ 0x2, nr, no, Style::Secondary, Icon::None)) hit = 1;
    if (button_at(id ^ 0x1, yr, yes, Style::Primary, Icon::None)) hit = 0;
    return hit;
}

// ---- a row's details ----------------------------------------------------------------------------------

namespace {
struct Inset { uint64_t id; float x, w, top, above; bool shown; };
Inset g_inset{};
} // namespace

void begin_inset(const char* id) {
    flush_label();
    const float above = g.lay.y == g_item_end ? M().row_h + 16 : 0.f;
    g_inset = {id_of(id) ^ 0x1e5e, g.lay.x, g.lay.w, g.lay.y, above, !(g.filter && g.depth == 0)};
    g.lay.x += 23;
    g.lay.w -= 23;
}

void end_inset() {
    flush_label();
    const Inset& in = g_inset;
    g.lay.x = in.x;
    g.lay.w = in.w;
    if (!in.shown || g.lay.y <= in.top + 4) return;
    R().rect({in.x + 7.5f, in.top + 2, 1, g.lay.y - in.top - 6}, A(C().divider));
    // Seen whole when it opens, with the row above, as ask() is.
    Seen& seen = g_seen[in.id];
    if (seen.last + 1 != g.frame) seen.first = g.frame;
    seen.last = g.frame;
    if (g.frame < seen.first + 3) {
        g.reveal = {in.x, in.top - g.content_top - in.above, in.w, g.lay.y - in.top + in.above};
        g.reveal_set = true;
    }
    g.lay.y += 6;
}

// ---- facts and output ---------------------------------------------------------------------------------

void fact(Icon ic, const char* fmt, ...) {
    flush_label();
    char buf[512];
    va_list va; va_start(va, fmt); vfmt(buf, sizeof buf, fmt, va); va_end(va);
    if (g.filter && g.depth == 0 && !g.card.title_match && !icontains(buf, g.filter)) return;
    show_card();
    const Palette& c = C();
    const char* s[8]; const char* e[8];
    const int n = std::min(8, wrap(buf, F_Small, g.lay.w - 23, s, e, 8));
    const float lh = font_h(F_Small) + 3, y = g.lay.y + 5;
    icon({g.lay.x + 8, y + font_h(F_Small) * .5f}, ic, c.muted, F_IconSmall);
    for (int i = 0; i < n; ++i) R().text({g.lay.x + 23, y + i * lh}, std::string_view(s[i], e[i] - s[i]), A(c.label), F_Small);
    g.lay.y = y + n * lh + 4;
}

void console(const std::string* lines, int n, int rows) {
    flush_label();
    if (g.filter && g.depth == 0 && !g.card.title_match) return;
    show_card();
    const Palette& c = C();
    const float lh = font_h(F_Mono) + 4, pad = 8, inner = g.lay.w - 2 * pad;
    // Lines wrap, up to 4 rows each; the newest that fit in `rows` rows show.
    struct Piece { const char* s; const char* e; int line; };
    Piece pieces[64];
    int np = 0;
    for (int i = n - 1; i >= 0; --i) {
        const char* s[4]; const char* e[4];
        const int k = std::min(4, wrap(lines[i].c_str(), F_Mono, inner, s, e, 4));
        if (np + k > rows || np + k > 64) break;
        for (int j = k - 1; j >= 0; --j) pieces[np++] = {s[j], e[j], i};
    }
    const Rect box{g.lay.x, g.lay.y + 4, g.lay.w, std::max(1, np) * lh + 2 * pad - 4};
    R().rect(box, A(c.field), M().radius);
    R().push_clip(intersect(inset(box, pad, 2), g.lay.clip));
    if (np == 0) text({box.x + pad, box.y + pad - 2}, "Nothing printed yet.", c.faint, F_Mono);
    for (int i = 0; i < np; ++i) {
        const Piece& p = pieces[np - 1 - i];   // collected newest first
        const bool err = lines[p.line].rfind("error", 0) == 0;
        const Color ink = err ? mix(c.muted, c.bad, .85f) : c.label;
        R().text({box.x + pad, box.y + pad - 2 + i * lh}, std::string_view(p.s, p.e - p.s), A(ink), F_Mono);
    }
    R().pop_clip();
    g.lay.y = box.b() + 8;
}

} // namespace gk::ui
