// The menu window: rail, page column, header with breadcrumb and search, tabs,
// the scrolling two-column content, moving and resizing.
#include "ui/menu.h"
#include "ui/window.h"
#include "ui/internal.h"
#include "ui/pages.h"
#include "ui/prefs.h"
#include "ui/profile.h"
#include "platform/config.h"
#include "platform/notice.h"
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>

namespace gk::ui {
namespace detail { void brand_mark(Point c, float size, Color col); }
using namespace detail;

namespace prefs {
cfg::Bool developer{"menu.developer", "Developer pages", false, "Shows the Developer category: diagnostics, probes and engine state."};
cfg::Key key{"menu.key", "Menu key", VK_INSERT, "Opens and closes the menu."};
cfg::Bool take_input{"menu.take_input", "Menu takes the input", true,
                     "While the menu is open the game gets no mouse or keyboard. Off: you can play with it open, and clicks reach both."};
} // namespace prefs

namespace {
cfg::Int s_x{"menu.x", "Menu left", -1, {-100000, 100000}, nullptr, cfg::NoBind};
cfg::Int s_y{"menu.y", "Menu top", -1, {-100000, 100000}, nullptr, cfg::NoBind};
cfg::Int s_w{"menu.w", "Menu width", 0, {0, 100000}, nullptr, cfg::NoBind};
cfg::Int s_h{"menu.h", "Menu height", 0, {0, 100000}, nullptr, cfg::NoBind};
cfg::Text s_where{"menu.page", "Menu page", "Combat/Aim/General", nullptr, cfg::NoBind};
cfg::Bool& s_dev = prefs::developer;

std::atomic<bool> g_visible{false};   // read by the worker (binds) and the game thread (combat's gate)
double g_shown_at = -10, g_hidden_at = -10;
float g_scale = 0;
float g_baked = 0;
int g_baked_gen = -1;
Rect g_win{};
bool g_drawn = false;

// where we are
int g_cat = 0, g_page = 0, g_tab = 0;
// Only follow changes. A manual choice or search result stays selected
// until the hero changes or the user opens the category again.
constexpr int kExplicitPage = -2;
int g_last_playing = -1;
bool g_where_loaded = false;
std::unordered_map<std::string, int> g_last_page;   // per category
std::unordered_map<std::string, int> g_last_tab;    // per page
uint64_t g_view_key = 0; double g_view_at = -10;
float g_content_h = 0;
float g_overflow = 0;

// search
char g_search[64]{};
struct Hit { int cat, page, tab, rows; };
std::vector<Hit> g_hits;   // last frame's matches, per page: the page column lists them

// move / resize
enum Edge { L = 1, T = 2, Rt = 4, B = 8, Move = 16 };
int g_drag = 0;
Rect g_drag_from{};
Point g_drag_at{};

const char* path_part(const std::string& s, int i) {
    static std::string parts[3];
    size_t a = 0;
    for (int k = 0; k < 3; ++k) {
        const size_t b = s.find('/', a);
        parts[k] = s.substr(a, b == std::string::npos ? std::string::npos : b - a);
        a = b == std::string::npos ? s.size() : b + 1;
    }
    return parts[i].c_str();
}

bool shown(const CategoryInfo& c) { return !c.developer || s_dev.get(); }

void load_where() {
    const auto& cats = categories();
    const std::string w = s_where.get();
    const std::string c = path_part(w, 0), p = path_part(w, 1), t = path_part(w, 2);
    g_cat = g_page = g_tab = 0;
    for (int i = 0; i < (int)cats.size(); ++i) {
        if (c != cats[i].name || !shown(cats[i])) continue;
        g_cat = i;
        for (int j = 0; j < (int)cats[i].pages.size(); ++j) {
            if (p != cats[i].pages[j].name) continue;
            g_page = j;
            const auto& tabs = cats[i].pages[j].tabs;
            for (int k = 0; k < (int)tabs.size(); ++k) if (t == tabs[k].name) g_tab = k;
        }
    }
    while (g_cat < (int)cats.size() && !shown(cats[g_cat])) ++g_cat;
    if (g_cat >= (int)cats.size()) g_cat = 0;
    g_where_loaded = true;
}

void save_where() {
    const auto& cats = categories();
    if (cats.empty()) return;
    const CategoryInfo& c = cats[g_cat];
    const PageInfo& p = c.pages[g_page];
    char buf[160];
    snprintf(buf, sizeof buf, "%s/%s/%s", c.name, p.name, p.tabs[g_tab].name);
    if (strcmp(buf, s_where.get())) s_where.set(buf);
    g_last_page[c.name] = g_page;
    g_last_tab[std::string(c.name) + "/" + p.name] = g_tab;
}

void go(int cat, int page, int tab) {
    const auto& cats = categories();
    g_last_playing = page < 0 ? -1 : kExplicitPage;
    cat = std::clamp(cat, 0, (int)cats.size() - 1);
    if (page < 0) { auto it = g_last_page.find(cats[cat].name); page = it != g_last_page.end() ? it->second : 0; }
    page = std::clamp(page, 0, (int)cats[cat].pages.size() - 1);
    if (tab < 0) {
        auto it = g_last_tab.find(std::string(cats[cat].name) + "/" + cats[cat].pages[page].name);
        tab = it != g_last_tab.end() ? it->second : 0;
    }
    tab = std::clamp(tab, 0, (int)cats[cat].pages[page].tabs.size() - 1);
    g_cat = cat; g_page = page; g_tab = tab;
    save_where();
}

Rect window_rect() {
    const Metrics& m = M();
    const float sw = R().width(), sh = R().height();
    float w = s_w.get() > 0 ? (float)s_w.get() : m.window_w;
    float h = s_h.get() > 0 ? (float)s_h.get() : m.window_h;
    w = std::clamp(w, std::min(m.min_w, sw - 16), std::max(m.min_w, sw - 16));
    h = std::clamp(h, std::min(m.min_h, sh - 16), std::max(m.min_h, sh - 16));
    float x = s_x.get() >= 0 ? (float)s_x.get() : std::round((sw - w) * .5f);
    float y = s_y.get() >= 0 ? (float)s_y.get() : std::round((sh - h) * .5f);
    x = std::clamp(x, 8.f, std::max(8.f, sw - 8 - w));
    y = std::clamp(y, 8.f, std::max(8.f, sh - 8 - h));
    return {x, y, w, h};
}

// Every edge and corner resizes. Edges are a thin band either side of the
// border; corners are a larger square, so a diagonal grab is easy to land.
int edge_at(Rect win, Point p) {
    const float k = 5, corner = 14;
    if (!expand(win, k).contains(p)) return 0;
    const bool l = p.x < win.x + corner, r = p.x >= win.r() - corner;
    const bool t = p.y < win.y + corner, b = p.y >= win.b() - corner;
    if ((l || r) && (t || b)) return (l ? L : Rt) | (t ? T : B);
    if (inset(win, k).contains(p)) return 0;
    int e = 0;
    if (p.x < win.x + k) e |= L;
    if (p.x >= win.r() - k) e |= Rt;
    if (p.y < win.y + k) e |= T;
    if (p.y >= win.b() - k) e |= B;
    return e;
}
int cursor_for(int e) {
    if ((e & (L | T)) == (L | T) || (e & (Rt | B)) == (Rt | B)) return 5;
    if ((e & (Rt | T)) == (Rt | T) || (e & (L | B)) == (L | B)) return 6;
    if (e & (L | Rt)) return 3;
    if (e & (T | B)) return 4;
    return 0;
}

// ---- the rail --------------------------------------------------------------------------------
void draw_rail(Rect win) {
    const Palette& c = C();
    const Metrics& m = M();
    const auto& cats = categories();
    const float cx = win.x + m.rail_w * .5f;
    brand_mark({cx, win.y + std::round(m.header_h * .5f)}, 20, rgb(0xffffff));
    const float size = std::round(m.rail_w * .7f), pitch = size + 4;
    float y = win.y + m.header_h + 8;
    float active_y = -1;
    auto item = [&](int i, float iy) {
        const CategoryInfo& cat = cats[i];
        const Rect r{cx - size * .5f, iy, size, size};
        const uint64_t id = id_of(cat.name) ^ 0x7261;
        const Press p = behave(id, r);
        record(id, r, 'n', cat.name, false);
        const bool on = i == g_cat && !g_search[0];
        const float hv = ease_bool(id ^ 0x48, p.hovered && !on, motion().hover);
        if (hv > .01f) R().rect(r, A(alpha(c.hover, hv)), m.radius_lg);
        icon(r.center(), cat.icon, on ? c.accent : mix(c.muted, c.text, hv), F_IconLarge);
        if (on) active_y = iy;
        if (p.hovered) { tooltip("%s", cat.name); g.tip_anchor = {r.r() + 4, r.y, 0, 0}; g.cursor = 2; }
        if (p.clicked) { g_search[0] = 0; if (g.focus == id_of("##search")) g.focus = 0; go(i, -1, -1); }
    };
    int bottom = -1;
    for (int i = 0; i < (int)cats.size(); ++i) {
        if (!shown(cats[i])) continue;
        if (cats[i].bottom) { bottom = i; continue; }
        item(i, y);
        y += pitch;
    }
    if (bottom >= 0) item(bottom, win.b() - 10 - size);
    // The active plate and bar glide between items, under the icons.
    if (active_y >= 0) {
        const float py = spring_from(0x7261696cull, win.y, active_y, .16f);
        R().set_channel(gfx::Channel::Back);
        R().rect({cx - size * .5f, py, size, size}, A(c.raised), m.radius_lg);
        R().rect({win.x, py + size * .5f - 8, 3, 16}, A(c.accent), 1.5f);
        R().set_channel(gfx::Channel::Front);
    }
}

// ---- the page column -------------------------------------------------------------------------
void draw_column(Rect win) {
    const Palette& c = C();
    const Metrics& m = M();
    const auto& cats = categories();
    const Rect col{win.x + m.rail_w, win.y, m.column_w, win.h};
    const CategoryInfo& cat = cats[g_cat];
    const bool searching = g_search[0] != 0;
    text({col.x + 14, win.y + std::round((m.header_h - font_h(F_Title)) * .5f)}, searching ? "Found in" : cat.name, c.text, F_Title);
    float y = win.y + m.header_h + 2;
    const float ih = m.item_h + 2, pitch = ih + 2;
    if (searching) {
        // The pages with matches, each with its count: a click opens the page.
        for (const Hit& h : g_hits) {
            const PageInfo& p = cats[h.cat].pages[h.page];
            const Rect r{col.x + 8, y, col.w - 16, ih};
            const uint64_t id = id_of(p.name) ^ id_of(cats[h.cat].name) ^ 0x6869;
            const Press pr = behave(id, r);
            record(id, r, 'p', p.name, false);
            const float hv = ease_bool(id ^ 0x48, pr.hovered, motion().hover);
            if (hv > .01f) R().rect(r, A(alpha(c.hover, hv)), m.radius);
            icon({r.x + 16, r.center().y}, p.icon, mix(c.muted, c.label, hv), F_Icon);
            char n[16]; snprintf(n, sizeof n, "%d", h.rows);
            const float nw = std::ceil(tw(n, F_Caption)) + 12;
            const Rect badge{r.r() - 6 - nw, r.center().y - 9, nw, 18};
            R().rect(badge, A(c.chip), 9);
            text({badge.x + 6, badge.y + std::round((18 - font_h(F_Caption)) * .5f)}, n, c.label, F_Caption);
            text_fade({r.x + 34, r.y + std::round((r.h - font_h(F_Label)) * .5f)}, p.name, mix(c.label, c.text, hv), F_Label,
                      badge.x - 8 - (r.x + 34), mix(c.sidebar, c.hover, hv));
            if (pr.hovered) { g.cursor = 2; tooltip("%s / %s", cats[h.cat].name, p.name); }
            if (pr.clicked) { g_search[0] = 0; g.focus = 0; go(h.cat, h.page, h.tab); }
            y += pitch;
        }
        if (g_hits.empty()) text({col.x + 16, y + 6}, "No pages", c.faint, F_Small);
        return;
    }
    // The order pages are listed in: pinned ones first (the hero you are
    // playing) under "Playing", then the rest, with a heading above the first
    // page of each section.
    struct Line { int page; const char* heading; };
    std::vector<Line> lines;
    lines.reserve(cat.pages.size() + 4);
    bool any_pinned = false;
    for (int j = 0; j < (int)cat.pages.size(); ++j)
        if (cat.pages[j].is_pinned()) { lines.push_back({j, any_pinned ? nullptr : "Playing"}); any_pinned = true; }
    const char* section = nullptr;
    for (int j = 0; j < (int)cat.pages.size(); ++j) {
        const PageInfo& p = cat.pages[j];
        if (p.is_pinned()) continue;
        const bool heading = p.section && (!section || strcmp(section, p.section) != 0);
        lines.push_back({j, heading ? p.section : nullptr});
        if (p.section) section = p.section;
    }
    const float head_h = 26;
    float list_h = 0;
    for (const Line& l : lines) list_h += (l.heading ? head_h : 0) + pitch;

    // Scrolls when the list is taller than the column (a page per hero).
    const Rect area{col.x, y, col.w, win.b() - y - 6};
    const uint64_t sk = 0x636f6c73ull ^ (uint64_t)g_cat * 0x9e37;
    const int playing = any_pinned ? lines.front().page : -1;
    if (playing < 0) {
        g_last_playing = -1;
    } else if (g_last_playing == kExplicitPage) {
        g_last_playing = playing;
    } else if (playing != g_last_playing && g_visible && !g_drag && !g.active && !g.focus && !any_popover()) {
        go(g_cat, playing, -1);
        g_last_playing = playing;
        snap(sk ^ 1, 0);
        snap(sk, 0);
    }
    const float max_scroll = std::max(0.f, list_h - area.h + 4);
    float target = held(sk ^ 1, 0);
    if (!g.pointer_blocked && max_scroll > 0 && In().wheel != 0 && area.contains(In().mouse) && !over_popover(In().mouse) && !any_popover()) {
        target -= In().wheel * 60;
        g.anims[sk ^ 2] = {(float)g.time, 0, g.frame};
    }
    target = std::clamp(target, 0.f, max_scroll);
    snap(sk ^ 1, target);
    const float scroll = std::round(spring(sk, target, .14f) * R().scale()) / R().scale();
    R().push_clip(area);
    y -= scroll;

    float active_y = -1;
    for (const Line& l : lines) {
        if (l.heading) {
            text({col.x + 16, y + 9}, l.heading, c.faint, F_Caption);
            y += head_h;
        }
        const int j = l.page;
        const PageInfo& p = cat.pages[j];
        const Rect r{col.x + 8, y, col.w - 16, ih};
        if (r.b() < area.y || r.y > area.b()) { if (j == g_page) active_y = y; y += pitch; continue; }
        const uint64_t id = id_of(p.name) ^ 0x7067;
        const Press pr = area.contains(In().mouse) ? behave(id, r) : Press{};
        record(id, r, 'p', p.name, false);
        const bool on = j == g_page && !searching;
        const float hv = ease_bool(id ^ 0x48, pr.hovered && !on, motion().hover);
        if (hv > .01f) R().rect(r, A(alpha(c.hover, hv)), m.radius);
        const Color ink = on ? c.accent : mix(c.label, c.text, hv);
        const Color iconc = on ? c.accent : mix(c.muted, c.label, hv);
        icon({r.x + 16, r.center().y}, p.icon, iconc, F_Icon);
        text_fade({r.x + 34, r.y + std::round((r.h - font_h(F_Label)) * .5f)}, p.name, ink, F_Label, r.w - 34 - 8,
                  on ? c.raised : mix(c.sidebar, c.hover, hv));
        if (on) active_y = y;
        if (pr.hovered && !on) g.cursor = 2;
        if (pr.clicked) { g_search[0] = 0; go(g_cat, j, -1); }
        y += pitch;
    }
    if (active_y >= 0) {
        // From the list's own top, scrolled: it moves with the list, and
        // springs only when the selection changes.
        const float py = spring_from(0x636f6cull ^ (uint64_t)g_cat, col.y - scroll, active_y, .16f);
        R().set_channel(gfx::Channel::Back);
        R().rect({col.x + 8, py, col.w - 16, ih}, A(c.raised), m.radius);
        R().rect({col.x, py + ih * .5f - 8, 3, 16}, A(c.accent), 1.5f);
        R().set_channel(gfx::Channel::Front);
    }
    R().pop_clip();
    // Edges fade where the list continues.
    const float fade = 18;
    if (scroll > .5f) R().vgradient({area.x, area.y, area.w, fade}, A(c.sidebar), A(alpha(c.sidebar, 0)));
    if (scroll < max_scroll - .5f) R().vgradient({area.x, area.b() - fade, area.w, fade}, A(alpha(c.sidebar, 0)), A(c.sidebar));
}

// ---- header: breadcrumb, save, search -----------------------------------------------------------
Rect g_search_box{};
void draw_header(Rect content) {
    const Palette& c = C();
    const Metrics& m = M();
    const auto& cats = categories();
    const float pad = m.content_pad;
    const float y = content.y + std::round((m.header_h - font_h(F_Heading)) * .5f);
    float x = content.x + pad;
    if (g_search[0]) {
        text({x, y}, "Results", c.text, F_Heading);
    } else {
        const CategoryInfo& cat = cats[g_cat];
        text({x, y}, cat.name, c.muted, F_Heading);
        x += tw(cat.name, F_Heading) + 8;
        text({x, y}, "/", c.faint, F_Heading);
        x += tw("/", F_Heading) + 8;
        text({x, y}, cat.pages[g_page].name, c.accent, F_Heading);
    }
    // Search, right-aligned.
    const float sw = std::clamp(content.w * .34f, 150.f, 236.f), sh = m.ctrl_h + 2;
    const Rect box{content.r() - pad - sw, content.y + std::round((m.header_h - sh) * .5f), sw, sh};
    g_search_box = box;
    const uint64_t sid = id_of("##search");
    if (In().ctrl && In().key_pressed('F')) { focus_field(sid, g_search); In().consume_key('F'); }
    // The field draws its own box; the icon sits in its left padding.
    const bool had = g_search[0] != 0;
    const FieldResult f = field(sid, box, g_search, sizeof g_search, F_Body, "Search", false, 28);
    if (f.changed && had != (g_search[0] != 0)) g_view_at = g.time;
    if (f.cancelled) g_search[0] = 0;   // Esc in search clears it
    icon({box.x + 14, box.center().y}, Icon::search, g.focus == sid ? c.label : c.muted, F_IconSmall);
    if (g_search[0]) {
        const Rect clr{box.r() - 24, box.y + 3, 20, box.h - 6};
        const Press p = behave(sid ^ 0x636c, clr);
        icon(clr.center(), Icon::close, p.hovered ? c.text : c.muted, F_IconSmall);
        if (p.clicked) { g_search[0] = 0; g.focus = 0; }
    }
    // Save.
    const Rect save{box.x - 8 - 30, box.y, 30, box.h};
    const Press sp = behave(id_of("##save"), save);
    const float hv = ease_bool(id_of("##save") ^ 0x48, sp.hovered, motion().hover);
    if (hv > .01f) R().rect(save, A(alpha(c.raised, hv)), m.radius);
    icon(save.center(), Icon::save, mix(c.muted, c.text, hv), F_Icon);
    if (sp.hovered) { tooltip("Save config\n%s", config::status()); g.cursor = 2; }
    if (sp.clicked) {
        if (config::save()) notice::post(notice::Kind::Good, "Config saved");
        else notice::post(notice::Kind::Bad, "Couldn't save the config: %s", config::status());
    }
}

// ---- tabs -----------------------------------------------------------------------------------------
float draw_tabs(Rect content, float y) {
    const Palette& c = C();
    const Metrics& m = M();
    const PageInfo& page = categories()[g_cat].pages[g_page];
    if (page.tabs.size() < 2 || g_search[0]) return y;
    float x = content.x + m.content_pad;
    float ax = -1, aw = 0;
    for (int k = 0; k < (int)page.tabs.size(); ++k) {
        const char* name = page.tabs[k].name;
        const float w = std::ceil(tw(name, F_Label)) + 28;
        const Rect r{x, y, w, m.tabs_h};
        const uint64_t id = id_of(name) ^ 0x746162;
        const Press p = behave(id, r);
        record(id, r, 'a', name, false);
        const bool on = k == g_tab;
        const float hv = ease_bool(id ^ 0x48, p.hovered && !on, motion().hover);
        text({r.x + 14, r.y + std::round((r.h - font_h(F_Label)) * .5f)}, name, on ? c.accent : mix(c.muted, c.text, hv), F_Label);
        if (on) { ax = r.x; aw = r.w; }
        if (p.hovered && !on) g.cursor = 2;
        if (p.clicked && !on) go(g_cat, g_page, k);
        x += w + 4;
    }
    if (ax >= 0) {
        const uint64_t key = 0x74616273ull ^ id_of(page.name);
        const float px = spring_from(key, content.x, ax, .14f), pw = spring(key ^ 1, aw, .14f);
        R().set_channel(gfx::Channel::Back);
        const Rect plate{px, y, pw, m.tabs_h};
        R().shadow(plate, m.radius, 8, A(alpha(c.shadow, .35f)), {0, 2});
        R().rect(plate, A(c.raised), m.radius);
        R().set_channel(gfx::Channel::Front);
    }
    return y + m.tabs_h + 6;
}

// ---- content ---------------------------------------------------------------------------------------
void draw_content(Rect area, uint64_t view) {
    const Palette& c = C();
    const Metrics& m = M();
    const auto& cats = categories();
    const float pad = m.content_pad;
    const float inner_w = area.w - 2 * pad;
    // Scrolling.
    const uint64_t sk = view ^ 0x7363726f6c6cull;
    const float max_scroll = std::max(0.f, g_content_h - area.h);
    g_overflow = max_scroll;
    float target = held(sk ^ 1, 0);
    if (!g.pointer_blocked && In().wheel != 0 && area.contains(In().mouse) && !over_popover(In().mouse) && !any_popover()) {
        target -= In().wheel * 72;
        g.anims[sk ^ 2] = {(float)g.time, 0, g.frame};
    }
    // Something that unfolded asked to be seen: scroll until its bottom is
    // in view, never so far that its top leaves.
    if (g.reveal_set) {
        g.reveal_set = false;
        const float need = g.reveal.b() + 2 + 10 - area.h, cap = g.reveal.y - 10;
        if (need > target) target = std::max(target, std::min(need, cap));
    }
    target = std::clamp(target, 0.f, max_scroll);
    snap(sk ^ 1, target);
    const float scroll = std::round(spring(sk, target, .14f) * R().scale()) / R().scale();

    R().push_clip(area);
    const Rect saved_clip = g.lay.clip;
    g.lay.clip = area;
    const int ncols = inner_w >= 440 ? 2 : 1;
    const float top = area.y + 2 - scroll;
    g.content_top = top;
    const gfx::Renderer::Mark mark = R().mark();

    if (g_search[0]) {
        g.filter = g_search;
        begin_columns(area.x + pad, inner_w, top, ncols, m.col_gap);
        std::vector<Hit> hits;
        for (int ci = 0; ci < (int)cats.size(); ++ci) {
            const CategoryInfo& cat = cats[ci];
            if (!shown(cat)) continue;
            for (int pi = 0; pi < (int)cat.pages.size(); ++pi) {
                const PageInfo& p = cat.pages[pi];
                Hit hit{ci, pi, -1, 0};
                for (int ti = 0; ti < (int)p.tabs.size(); ++ti) {
                    const size_t before = g.items.size();
                    g.title_prefix = p.name;
                    draw_pages(cat.name, p.name, p.tabs[ti].name);
                    end_card();
                    int rows = 0;
                    for (size_t k = before; k < g.items.size(); ++k) rows += strchr("tlckbxsu", g.items[k].kind) ? 1 : 0;
                    if (rows && hit.tab < 0) hit.tab = ti;
                    hit.rows += rows;
                }
                if (hit.rows) hits.push_back(hit);
            }
        }
        g_hits = std::move(hits);
        g.title_prefix = nullptr;
        g.filter = nullptr;
        if (columns_bottom() <= top + 1) {
            char msg[128];
            snprintf(msg, sizeof msg, "Nothing matches \xE2\x80\x9C%s\xE2\x80\x9D", g_search);
            const float w = tw(msg, F_Body);
            icon({area.center().x, area.y + 64}, Icon::search, c.faint, F_IconLarge);
            text({area.center().x - w * .5f, area.y + 86}, msg, c.muted, F_Body);
        }
    } else {
        const CategoryInfo& cat = cats[g_cat];
        const PageInfo& page = cat.pages[g_page];
        const TabInfo& tab = page.tabs[g_tab];
        const bool wide = tab.flags & Wide;
        begin_columns(area.x + pad, inner_w, top, wide ? 1 : ncols, m.col_gap);
        draw_pages(cat.name, page.name, tab.name);
        end_card();
    }
    g_content_h = columns_bottom() - top + pad - m.card_gap;
    // A new page or tab rises into place.
    const float t = out_cubic((float)((g.time - g_view_at) / motion().page));
    if (t < 1) { R().fade_since(mark, t); R().shift_since(mark, 0, 8 * (1 - t)); }
    g.lay.clip = saved_clip;
    R().pop_clip();

    // Edge fades where content continues.
    const float fade = 12;
    if (scroll > .5f) R().vgradient({area.x, area.y, area.w, fade}, A(c.window), A(alpha(c.window, 0)));
    if (scroll < max_scroll - .5f) R().vgradient({area.x, area.b() - fade, area.w, fade}, A(alpha(c.window, 0)), A(c.window));
    // Scrollbar: shown while scrolling or hovered.
    if (max_scroll > 0) {
        const float last = held(sk ^ 2, -100);
        const bool close_by = Rect{area.r() - 12, area.y, 12, area.h}.contains(In().mouse);
        const float vis = ease_bool(sk ^ 3, close_by || g.time - last < .9, .12f);
        if (vis > .01f) {
            const float th = std::max(28.f, area.h * area.h / g_content_h);
            const float ty = area.y + (area.h - th) * (scroll / max_scroll);
            R().rect({area.r() - 6, ty + 3, 3, th - 6}, A(alpha(c.muted, .55f * vis)), 1.5f);
        }
    }
}

} // namespace

// ---- frame ------------------------------------------------------------------------------------------
void begin(gfx::Renderer& r, gfx::Input& in, double time, float width_px, float height_px) {
    // Menu size takes effect once the mouse button is up. Resized under a
    // held button, the menu moves the slider being dragged, which changes
    // the size again, back and forth.
    static float s_user = 0;
    if (!in.down || s_user == 0) s_user = user_scale();
    const float scale = std::clamp(height_px / 1080.f, .75f, 3.f) * s_user;
    const int gen = font_generation();
    if (scale != g_baked || gen != g_baked_gen || g_scale == 0) {
        r.set_fonts(font_specs(), scale);
        g_baked = scale; g_baked_gen = gen;
    }
    g_scale = scale;
    in.scale = scale;
    in.begin();
    r.begin(width_px, height_px, scale);
    begin_frame(r, in, time);
    r.set_layer(kLayerHud);
    g_drawn = false;
}

void draw_menu() {
    const double since_hide = g.time - g_hidden_at;
    if ((!g_visible && since_hide > .12) || categories().empty()) {
        draw_windows();
        return;
    }
    // Developer / Menu: what building it all costs, every return included.
    struct Timed {
        Timed() { profile::begin_menu(); }
        ~Timed() { profile::end_menu(); }
    } timed;
    // A page came or went (a script's): where we are is found again by name.
    static uint64_t s_tree = 0;
    if (!g_where_loaded || s_tree != tree_version()) {
        s_tree = tree_version();
        load_where();
    }
    auto& r = R();
    r.set_layer(kLayerMenu);
    r.set_channel(gfx::Channel::Front);
    const Palette& c = C();
    const Metrics& m = M();
    Rect win = window_rect();

    const bool covered = window_covers(In().mouse);
    g.pointer_blocked = covered;
    // Moving and resizing come first: an edge press must not reach a widget.
    if (g_visible) {
        const int edge = g_drag ? (g_drag & ~Move) : covered ? 0 : edge_at(win, In().mouse);
        if (!g_drag && edge && In().pressed && !any_popover()) {
            g_drag = edge; g_drag_from = win; g_drag_at = In().press_at; In().pressed = false;
        }
        if (g_drag && !(g_drag & Move)) {
            const Point d = In().mouse - g_drag_at;
            Rect n = g_drag_from;
            const float minw = m.min_w, minh = m.min_h;
            if (g_drag & L) { n.x = std::min(g_drag_from.x + d.x, g_drag_from.r() - minw); n.w = g_drag_from.r() - n.x; }
            if (g_drag & Rt) n.w = std::max(minw, g_drag_from.w + d.x);
            if (g_drag & T) { n.y = std::min(g_drag_from.y + d.y, g_drag_from.b() - minh); n.h = g_drag_from.b() - n.y; }
            if (g_drag & B) n.h = std::max(minh, g_drag_from.h + d.y);
            s_x.set(std::max(8, (int)std::lround(n.x))); s_y.set(std::max(8, (int)std::lround(n.y)));
            s_w.set((int)std::lround(n.w)); s_h.set((int)std::lround(n.h));
            win = window_rect();
        }
        if (g_drag & Move) {
            const Point d = In().mouse - g_drag_at;
            // Move in render-local coordinates. Negative config positions mean
            // "center", so clamp before saving and publish only on release.
            win.x = std::clamp(std::round(g_drag_from.x + d.x), 8.f, std::max(8.f, r.width() - 8 - win.w));
            win.y = std::clamp(std::round(g_drag_from.y + d.y), 8.f, std::max(8.f, r.height() - 8 - win.h));
            if (!In().down) {
                s_x.set((int)std::lround(win.x));
                s_y.set((int)std::lround(win.y));
            }
        }
        if (g_drag && !In().down) g_drag = 0;
        if (edge && !g.active) g.cursor = cursor_for(edge);
        if (g_drag & Move) g.cursor = 7;
    }
    g_win = win;
    g_drawn = true;

    const float op = window_opacity();
    const float rad = m.radius_window;
    // Opening and closing: a short fade with a slight growth.
    const float tin = out_cubic((float)((g.time - g_shown_at) / .16));
    const float tout = g_visible ? 1.f : 1.f - clamp01((float)(since_hide / .12));
    const float vis = std::min(tin, tout);
    const gfx::Renderer::Mark mark = r.mark();

    // ---- chrome ----
    r.set_channel(gfx::Channel::Back);
    r.shadow(win, rad, 56, alpha(c.shadow, .75f), {0, 22});
    r.shadow(win, rad, 12, alpha(c.shadow, .4f), {0, 4});
    const float side_w = m.rail_w + m.column_w;
    const Rect side{win.x, win.y, side_w, win.h};
    const Rect content{win.x + side_w, win.y, win.w - side_w, win.h};
    r.push_clip(side);
    r.rect({side.x, side.y, side.w + rad * 2, side.h}, alpha(c.sidebar, op), rad);
    r.pop_clip();
    r.push_clip(content);
    r.rect({content.x - rad * 2, content.y, content.w + rad * 2, content.h}, alpha(c.window, op), rad);
    r.pop_clip();
    r.set_channel(gfx::Channel::Front);

    if (g_visible && !g_drag) {
        draw_rail(win);
        draw_column(win);
        draw_header(content);
    } else {
        // Being dragged or closing: draw without taking input.
        ++g.disabled; const float a = g.alpha;
        draw_rail(win); draw_column(win); draw_header(content);
        --g.disabled; g.alpha = a;
    }
    const float tabs_y = content.y + m.header_h - 2;
    const float body_y = draw_tabs(content, tabs_y);
    // The scrolling area stops above the window's rounded corners, so its edge
    // fade never squares them off.
    const Rect area{content.x, body_y, content.w, win.b() - body_y - m.radius_window};
    const auto& cats = categories();
    const uint64_t view = g_search[0] ? 0x736561726368ull
                                      : id_of(cats[g_cat].name) ^ id_of(cats[g_cat].pages[g_page].name) * 31 ^ (uint64_t)g_tab * 0x9e37;
    if (view != g_view_key) { g_view_key = view; g_view_at = g.time; g_content_h = 0; }
    draw_content(area, view);

    // Window edge, over everything: a hairline that keeps the shape crisp on
    // bright scenes.
    r.rect(win, alpha(rgb(0xffffff), .055f), rad, 1);

    // The resize grip in the bottom-right corner: two short diagonal strokes
    // that brighten when the corner is under the pointer or being dragged.
    {
        const bool grip = g_visible && (edge_at(win, In().mouse) == (Rt | B) || g_drag == (Rt | B));
        const float hv = ease_bool(0x67726970ull, grip, motion().hover);
        const Color ink = alpha(mix(c.faint, c.label, hv), .55f + .45f * hv);
        const Point o{win.r() - 4.5f, win.b() - 4.5f};
        for (float s : {6.f, 10.f}) r.line({o.x - s, o.y}, {o.x, o.y - s}, ink, 1.2f);
    }

    // Dragging the window: a press that no control took, anywhere on it (the
    // page and its cards as much as the rail). Every
    // control claims its press through press(), which sets g.active first.
    if (g_visible && !covered && !g_drag && In().pressed && !g.active && !any_popover() && win.contains(In().mouse)) {
        g_drag = Move; g_drag_from = win; g_drag_at = In().press_at;
    }
    // Esc closes the menu when nothing else is using it.
    if (g_visible && In().key_pressed(VK_ESCAPE) && !g.focus && !g.capture && !any_popover()) {
        show_menu(false);
        In().consume_key(VK_ESCAPE);
    }

    g.pointer_blocked = false;
    if (vis < 1) { r.scale_since(mark, win.center(), .975f + .025f * vis); r.fade_since(mark, vis); }
    draw_windows();
}

void end() { end_frame(); }

bool menu_visible() { return g_visible; }
void show_menu(bool v) {
    if (v == g_visible) return;
    g_visible = v;
    if (v) g_shown_at = g.time; else { g_hidden_at = g.time; close_all_popovers(); g.focus = 0; g.capture = 0; g_drag = 0; }
}
void toggle_menu() { show_menu(!g_visible); }
void open_page(const char* where) {
    if (!where || !*where) return;
    s_where.set(where);
    load_where();
    g_last_playing = kExplicitPage;
    save_where();
    show_menu(true);
}
Rect menu_rect() { return g_drawn ? g_win : Rect{}; }
bool menu_covers(Point p) { return (g_visible && g_win.contains(p)) || window_covers(p) || over_popover(p); }
float scale() { return g_scale; }
float content_overflow() { return g_overflow; }
const wchar_t* cursor() {
    // The IDC_* resource numbers, wide whatever UNICODE says.
    switch (g.cursor) {
    case 1: return MAKEINTRESOURCEW(32513);   // IBEAM
    case 2: return MAKEINTRESOURCEW(32649);   // HAND
    case 3: return MAKEINTRESOURCEW(32644);   // SIZEWE
    case 4: return MAKEINTRESOURCEW(32645);   // SIZENS
    case 5: return MAKEINTRESOURCEW(32642);   // SIZENWSE
    case 6: return MAKEINTRESOURCEW(32643);   // SIZENESW
    case 7: return MAKEINTRESOURCEW(32646);   // SIZEALL
    default: return MAKEINTRESOURCEW(32512);  // ARROW
    }
}

} // namespace gk::ui
