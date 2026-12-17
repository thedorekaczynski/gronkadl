// Scripts' panels on the game screen: the newest drawing each script made
// (script/host.h, Frame), replayed every frame on the render thread.
//
// Hover readouts are worked out here rather than in the script, so they
// follow the pointer at the frame rate: a graph shows the value under the
// pointer (its time, and how far it is from the latest), a tip shows its
// rows. There is a pointer only while the menu is open.
#include "features/scripts/scripts.h"
#include "platform/events.h"
#include "ui/art.h"
#include "ui/hud.h"
#include "ui/menu.h"
#include "ui/theme.h"
#include "core/clock.h"
#include "game/frame.h"
#include "game/screen.h"
#include <algorithm>
#include <cmath>
#include <ctime>
#include <unordered_map>

namespace gk::scripts {
namespace {

using script::Frame;
using script::Ink;
using script::Op;

Color resolve(const Ink& ink) {
    const ui::Palette& c = ui::colors();
    Color out;
    switch (ink.theme) {
    case Ink::Fixed: out = ink.rgba; break;
    case Ink::Text: out = c.text; break;
    case Ink::Label: out = c.label; break;
    case Ink::Muted: out = c.muted; break;
    case Ink::Faint: out = c.faint; break;
    case Ink::Accent: out = c.accent; break;
    case Ink::Good: out = c.good; break;
    case Ink::Warn: out = c.warn; break;
    case Ink::Bad: out = c.bad; break;
    case Ink::Info: out = c.info; break;
    }
    return alpha(out, ink.alpha);
}

int font_of(script::Font f) {
    switch (f) {
    case script::Font::Caption: return ui::F_Caption;
    case script::Font::Small: return ui::F_Small;
    case script::Font::Body: return ui::F_Body;
    case script::Font::Title: return ui::F_Title;
    case script::Font::Heading: return ui::F_Heading;
    case script::Font::Display: return ui::F_Display;
    case script::Font::Number: return ui::F_Value;
    }
    return ui::F_Body;
}

// A time for the readout: the clock alone today, the day too before that.
std::string when(double unix) {
    const time_t t = (time_t)unix, now_t = time(nullptr);
    tm at{}, today{};
    if (localtime_s(&at, &t) || localtime_s(&today, &now_t)) return {};
    char buf[48];
    const bool same_day = at.tm_year == today.tm_year && at.tm_yday == today.tm_yday;
    strftime(buf, sizeof buf, same_day ? "Today %H:%M" : (now_t - t < 6 * 86400 ? "%a %H:%M" : "%b %d %H:%M"), &at);
    return buf;
}

// The one readout drawn this frame: the last thing hovered.
struct Hover {
    bool on = false;
    Point at{};
    std::string title;
    std::vector<std::string> labels, values;
    std::vector<ui::ReadoutRow> rows;
    void add(std::string label, std::string value, Color tint = {}, bool tinted = false) {
        labels.push_back(std::move(label));
        values.push_back(std::move(value));
        rows.push_back({nullptr, nullptr, tint, tinted});
    }
    void draw() {
        if (!on) return;
        for (size_t i = 0; i < rows.size(); ++i) {
            rows[i].label = labels[i].c_str();
            rows[i].value = values[i].c_str();
        }
        ui::readout(at, title.c_str(), rows);
    }
};

void draw_graph(gfx::Renderer& r, const Frame& f, const Op& op, Point o, Hover& hover) {
    if (op.count < 2 || op.w <= 2 || op.h <= 2) return;
    const Rect g{o.x + op.x, o.y + op.y, op.w, op.h};
    const float* v = f.values.data() + op.first;
    const double* t = op.has_times ? f.times.data() + op.first : nullptr;
    const int n = (int)op.count;
    const double t0 = t ? t[0] : 0, t1 = t ? t[n - 1] : 1;
    const float span = op.hi - op.lo;
    auto px = [&](int i) {
        const double k = t && t1 > t0 ? (t[i] - t0) / (t1 - t0) : (double)i / (n - 1);
        return g.x + (float)k * g.w;
    };
    auto py = [&](int i) { return g.b() - std::clamp((v[i] - op.lo) / (span > 0 ? span : 1), 0.f, 1.f) * g.h; };

    // More points than pixels: keep each pixel column's extremes, so a spike
    // stays visible. One buffer for every graph (render thread only), so
    // drawing allocates nothing once it has grown.
    static std::vector<Point> pts;
    pts.clear();
    pts.reserve((size_t)std::min(n, (int)g.w * 2 + 2));
    if (n > g.w * 2) {
        int i = 0;
        while (i < n) {
            const int col = (int)(px(i) - g.x);
            int lo = i, hi = i, j = i;
            while (j < n && (int)(px(j) - g.x) == col) {
                if (v[j] < v[lo]) lo = j;
                if (v[j] > v[hi]) hi = j;
                ++j;
            }
            const int a = std::min(lo, hi), b = std::max(lo, hi);
            pts.push_back({px(a), py(a)});
            if (b != a) pts.push_back({px(b), py(b)});
            i = j;
        }
    } else {
        for (int i = 0; i < n; ++i) pts.push_back({px(i), py(i)});
    }

    const Color line = resolve(op.ink);
    if (op.fill) {
        // A soft fill under the line, fading toward the floor.
        const Color top = alpha(line, .22f), low = alpha(line, .02f);
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            const Point a = pts[i], b = pts[i + 1];
            const float ka = (a.y - g.y) / g.h, kb = (b.y - g.y) / g.h;
            const Color ca = mix(top, low, ka), cb = mix(top, low, kb);
            const Color mid = mix(ca, cb, .5f);
            r.triangle(a, b, {b.x, g.b()}, mid);
            r.triangle(a, {b.x, g.b()}, {a.x, g.b()}, mid);
        }
    }
    r.polyline(pts.data(), (int)pts.size(), line, op.width);
    r.circle(pts.back(), 2.5f, line);   // the latest value

    Point at;
    if (!ui::hud_pointer(g, at)) return;
    // The value nearest the pointer, by x.
    int best = 0;
    float bd = 1e9f;
    for (int i = 0; i < n; ++i) {
        const float d = std::fabs(px(i) - at.x);
        if (d < bd) { bd = d; best = i; }
    }
    const Point p{px(best), py(best)};
    const ui::Palette& c = ui::colors();
    r.line({p.x, g.y}, {p.x, g.b()}, alpha(c.text, .25f), 1);
    r.line({g.x, p.y}, {g.r(), p.y}, alpha(c.text, .12f), 1);
    r.circle(p, 5.5f, alpha(line, .25f));
    r.circle(p, 3.5f, line);
    r.circle(p, 3.5f, alpha(c.window, .9f), 1.2f);

    hover = {};
    hover.on = true;
    hover.at = at;
    hover.title = std::string(f.text(op.str, op.str_len));
    const std::string pre(f.text(op.pre, op.pre_len)), suf(f.text(op.suf, op.suf_len));
    hover.add("Value", pre + script::format_number(v[best], op.decimals) + suf);
    if (t) hover.add("Time", when(t[best]));
    if (best != n - 1 && op.change == Op::Percent && v[best] != 0) {
        const double change = (v[n - 1] - v[best]) / std::fabs(v[best]) * 100;
        char buf[32];
        snprintf(buf, sizeof buf, "%+.2f%%", change);
        hover.add("Since then", buf, change >= 0 ? c.good : c.bad, true);
    } else if (best != n - 1 && op.change == Op::Difference) {
        const double d = (double)v[n - 1] - v[best];
        hover.add("Since then", (d >= 0 ? "+" : "-") + pre + script::format_number(std::fabs(d), op.decimals) + suf,
                  d >= 0 ? c.good : c.bad, true);
    }
    // Range high and low, for scale.
    float hi = v[0], lo = v[0];
    for (int i = 1; i < n; ++i) { hi = std::max(hi, v[i]); lo = std::min(lo, v[i]); }
    hover.add("Range", pre + script::format_number(lo, op.decimals) + " – " + script::format_number(hi, op.decimals) + suf);
}

void replay(gfx::Renderer& r, const Frame& f, const script::PanelDraw& pd, Rect body, Hover& hover) {
    const Point o{body.x, body.y};
    r.push_clip(body);
    for (uint32_t i = 0; i < pd.ops; ++i) {
        const Op& op = f.ops[pd.first_op + i];
        switch (op.kind) {
        case Op::Text: {
            const std::string_view s = f.text(op.str, op.str_len);
            const int font = font_of(op.font);
            float x = o.x + op.x;
            const float maxw = op.w > 0 ? op.w : 1e9f;
            if (op.align != script::Align::Left) {
                const float w = std::min(r.text_width(s, font), maxw);
                x -= op.align == script::Align::Right ? w : std::round(w * .5f);
            }
            // Too long for max_w: cut with an ellipsis.
            r.text_fit({std::round(x), std::round(o.y + op.y)}, s, resolve(op.ink), font, maxw);
            break;
        }
        case Op::Rect: r.rect({o.x + op.x, o.y + op.y, op.w, op.h}, resolve(op.ink), op.radius, op.width); break;
        case Op::Line: r.line({o.x + op.x, o.y + op.y}, {o.x + op.w, o.y + op.h}, resolve(op.ink), op.width); break;
        case Op::Circle: r.circle({o.x + op.x, o.y + op.y}, op.radius, resolve(op.ink), op.width); break;
        case Op::Graph: draw_graph(r, f, op, o, hover); break;
        case Op::Tip: {
            Point at;
            if (!ui::hud_pointer(intersect({o.x + op.x, o.y + op.y, op.w, op.h}, body), at)) break;
            hover = {};
            hover.on = true;
            hover.at = at;
            hover.title = std::string(f.text(op.str, op.str_len));
            for (uint32_t k = 0; k < op.count; ++k) {
                const script::TipRow& tr = f.tips[op.first + k];
                const bool tinted = tr.ink.theme != Ink::Text || tr.ink.alpha < 1;
                hover.add(std::string(f.text(tr.label, tr.label_len)), std::string(f.text(tr.value, tr.value_len)),
                          resolve(tr.ink), tinted);
            }
            break;
        }
        }
    }
    r.pop_clip();
}

// hud.ring: a circle flat on the ground, as segments between the points of
// it that are in front of the camera; the label at its edge nearest to you.
void draw_ring(gfx::Renderer& r, const game::Frame& gf, const script::Frame& frame, const script::Ring& g) {
    constexpr int kSides = 72;
    Point p[kSides];
    bool on[kSides];
    for (int i = 0; i < kSides; ++i) {
        const float a = (float)i / kSides * 6.2831853f;
        on[i] = game::to_screen(gf, {g.at.x + g.radius * std::cos(a), g.at.y + g.radius * std::sin(a), g.at.z}, p[i]);
    }
    const Color col = resolve(g.ink);
    Point centre;
    if (g.fill > 0 && game::to_screen(gf, g.at, centre)) {
        const Color inside = alpha(col, g.fill * col.a);
        for (int i = 0; i < kSides; ++i) {
            const int j = (i + 1) % kSides;
            if (on[i] && on[j]) r.triangle(centre, p[i], p[j], inside);
        }
    }
    const Color shade = alpha(rgb(0x000000), .5f * col.a);
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < kSides; ++i) {
            const int j = (i + 1) % kSides;
            if (on[i] && on[j]) r.line(p[i], p[j], pass ? col : shade, pass ? g.width : g.width + 2);
        }
    const std::string_view label = frame.text(g.str, g.str_len);
    if (label.empty() || !gf.world) return;
    const V3 me = gf.world->local.origin;
    float dx = me.x - g.at.x, dy = me.y - g.at.y;
    const float d = std::sqrt(dx * dx + dy * dy);
    if (d < 1) dx = 1, dy = 0;
    else dx /= d, dy /= d;
    Point at;
    if (!game::to_screen(gf, {g.at.x + dx * g.radius, g.at.y + dy * g.radius, g.at.z}, at)) return;
    const std::string s(label);
    const float w = r.text_width(s, ui::F_Small);
    const Point t{std::round(at.x - w * .5f), std::round(at.y - r.font_height(ui::F_Small) - 4)};
    r.text(t + Point{1, 1}, s, alpha(rgb(0x000000), .8f * col.a), ui::F_Small);
    r.text(t, s, mix(col, ui::colors().text, .35f), ui::F_Small);
}

// hud.marker: marks at world points, projected with this frame's view.
void draw_markers(gfx::Renderer& r) {
    const game::Frame& gf = game::frame();
    if (!gf.view) return;
    const ui::Palette& c = ui::colors();
    for (const auto& v : shown_views()) {
        if (!v->box) continue;
        std::shared_ptr<const Frame> frame;
        {
            std::lock_guard lk(v->box->mu);
            frame = v->box->frame;
        }
        if (!frame) continue;
        for (const script::Ring& g : frame->rings) draw_ring(r, gf, *frame, g);
        for (const script::Marker& m : frame->markers) {
            Point p;
            if (!game::to_screen(gf, {m.at.x, m.at.y, m.at.z + m.lift}, p)) continue;
            const Color col = resolve(m.ink);
            const float s = m.size;
            if (m.has_icon) {
                // The game's art on a dark disc, so a glyph reads over anything;
                // a picture keeps its colours and takes only the alpha.
                const ui::Icon icon = ui::art::icon(m.icon[0], m.icon[1], m.icon[2], m.icon[3],
                                                    m.picture ? ui::art::Look::Picture : ui::art::Look::Glyph);
                r.circle(p, s + 3, alpha(rgb(0x000000), .6f * col.a));
                const Rect box{p.x - s, p.y - s, s * 2, s * 2};
                if (!ui::art::draw(r, box, icon, m.picture ? Color{1, 1, 1, col.a} : col, m.picture ? s : 0))
                    r.circle(p, s * .5f, col);
            } else switch (m.shape) {
            case script::Marker::Dot:
                r.circle(p, s + 1.2f, alpha(rgb(0x000000), .55f * col.a));
                r.circle(p, s, col);
                break;
            case script::Marker::Ring:
                r.circle(p, s, alpha(rgb(0x000000), .5f * col.a), 3.f);
                r.circle(p, s, col, 1.6f);
                break;
            case script::Marker::Diamond: {
                const Point t{p.x, p.y - s}, rt{p.x + s, p.y}, b{p.x, p.y + s}, l{p.x - s, p.y};
                const Point rim[4] = {{t.x, t.y - 1.2f}, {rt.x + 1.2f, rt.y}, {b.x, b.y + 1.2f}, {l.x - 1.2f, l.y}};
                r.triangle(rim[0], rim[1], rim[2], alpha(rgb(0x000000), .55f * col.a));
                r.triangle(rim[0], rim[2], rim[3], alpha(rgb(0x000000), .55f * col.a));
                r.triangle(t, rt, b, col);
                r.triangle(t, b, l, col);
                break;
            }
            }
            std::string label(frame->text(m.str, m.str_len));
            if (m.distance) {
                const float units = game::range_to(*gf.world, m.at);
                if (units > 0) label += (label.empty() ? "" : "  ") + script::format_distance(units);
            }
            if (label.empty()) continue;
            const float w = r.text_width(label, ui::F_Small);
            const Point at{std::round(p.x - w * .5f), std::round(p.y - s - 4 - r.font_height(ui::F_Small))};
            r.text(at + Point{1, 1}, label, alpha(rgb(0x000000), .8f * col.a), ui::F_Small);
            r.text(at, label, mix(col, c.text, .35f), ui::F_Small);
        }
    }
}
GK_SUBSCRIBE(ev::draw_world, draw_markers, 5);

float pulse_of(double at) {
    if (at < 0) return 0;
    const double since = now() - at;
    if (since < 0 || since > 2.5) return 0;
    return (1 - (float)(since / 2.5)) * (.55f + .45f * std::cos((float)since * 7.5f));
}

// The fonts' measures, for hud.text_width: handed over each time they are baked.
void share_metrics(const gfx::Renderer& r) {
    static uint64_t s_version = 0;
    if (r.fonts_version() == s_version) return;
    s_version = r.fonts_version();
    auto m = std::make_shared<script::TextMetrics>();
    for (int i = 0; i < 7; ++i) {
        auto measure = r.measure(font_of((script::Font)i));
        if (!measure) continue;
        m->height[i] = measure->height();
        m->width[i] = [measure](std::string_view s) { return measure->width(s); };
    }
    script::set_text_metrics(std::move(m));
}

// Each canvas panel's body as last drawn (render thread), by its panel key:
// for the harness.
std::unordered_map<uint64_t, Rect> g_bodies;
uint64_t panel_key(const std::string& file, int panel) { return std::hash<std::string>{}(file) * 31 + (uint64_t)panel; }

void draw(gfx::Renderer& r) {
    share_metrics(r);
    const auto& list = shown_views();
    Hover hover;
    for (const auto& v : list) {
        if (!v->box) continue;
        script::Box& box = *v->box;
        std::shared_ptr<const Frame> frame;
        {
            std::lock_guard lk(box.mu);
            frame = box.frame;
        }
        if (!frame) continue;
        for (const script::PanelDraw& pd : frame->panels) {
            if (pd.panel < 0 || pd.panel >= (int)box.panels.size()) continue;
            script::PanelSpot& s = *box.panels[(size_t)pd.panel];
            if (!s.shown->get()) continue;
            ui::PanelLook look;
            look.empty = s.empty.empty() ? nullptr : s.empty.c_str();
            look.home_y = .16f;   // unplaced panels stack from here (ui::panel finds each a free spot)
            look.pulse = pulse_of(pd.pulse_at);
            const ui::Icon icon = (ui::Icon)s.icon;
            if (s.list) {
                std::vector<std::string> strings;
                strings.reserve(pd.rows.size() * 3);
                std::vector<ui::PanelRow> rows;
                for (const auto& row : pd.rows) {
                    strings.emplace_back(frame->text(row.label, row.label_len));
                    strings.emplace_back(frame->text(row.value, row.value_len));
                    strings.emplace_back(frame->text(row.detail, row.detail_len));
                }
                for (size_t i = 0; i < pd.rows.size(); ++i)
                    rows.push_back({strings[i * 3].c_str(), strings[i * 3 + 1].c_str(),
                                    strings[i * 3 + 2].empty() ? nullptr : strings[i * 3 + 2].c_str(), pd.rows[i].on});
                ui::panel(s.title.c_str(), icon, rows, *s.x, *s.y, look);
                continue;
            }
            ui::PanelSize size;
            if (s.resizable) {
                size.w = s.w.get();
                size.h = s.h.get();
                size.min = {s.min_w, s.min_h};
                size.max = {s.max_w, s.max_h};
            }
            const uint64_t key = panel_key(v->file, pd.panel);
            const Point body{std::clamp((float)s.w->get(), s.min_w, s.max_w), std::clamp((float)s.h->get(), s.min_h, s.max_h)};
            const Rect at = ui::panel_body(key, s.title.c_str(), icon, body, *s.x, *s.y, look, s.resizable ? &size : nullptr);
            g_bodies[key] = at;
            if (!at.empty()) replay(r, *frame, pd, at, hover);
        }
    }
    hover.draw();
}
GK_SUBSCRIBE(ev::draw_hud, draw, 2);

} // namespace

Rect panel_body_of(const std::string& file, int panel) {
    auto it = g_bodies.find(panel_key(file, panel));
    return it == g_bodies.end() ? Rect{} : it->second;
}
} // namespace gk::scripts
