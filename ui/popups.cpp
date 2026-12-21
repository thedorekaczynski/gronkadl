// Popover content: the colour picker and the right-click menu of a setting.
#include "ui/internal.h"
#include "platform/binds.h"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gk::ui::detail {

// ---- colour ---------------------------------------------------------------------------------
static void to_hsv(Color c, float& h, float& s, float& v) {
    const float mx = std::max({c.r, c.g, c.b}), mn = std::min({c.r, c.g, c.b}), d = mx - mn;
    v = mx;
    s = mx > 0 ? d / mx : 0;
    if (d <= 1e-6f) return;   // grey: keep the hue we had
    if (mx == c.r) h = std::fmod((c.g - c.b) / d, 6.f);
    else if (mx == c.g) h = (c.b - c.r) / d + 2;
    else h = (c.r - c.g) / d + 4;
    h /= 6; if (h < 0) h += 1;
}
static Color from_hsv(float h, float s, float v, float a) {
    h = std::fmod(h, 1.f) * 6; if (h < 0) h += 6;
    const int i = (int)h; const float f = h - i;
    const float p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
    switch (i) {
    case 0: return {v, t, p, a};
    case 1: return {q, v, p, a};
    case 2: return {p, v, t, a};
    case 3: return {p, q, v, a};
    case 4: return {t, p, v, a};
    default: return {v, p, q, a};
    }
}
static void hex_of(Color c, char* out, size_t n) {
    if (c.a >= .999f) snprintf(out, n, "%06X", to_rgb(c));
    else snprintf(out, n, "%06X%02X", to_rgb(c), (unsigned)std::lround(clamp01(c.a) * 255));
}
static bool parse_hex(const char* s, Color* c) {
    while (*s == '#' || *s == ' ') ++s;
    const size_t n = strlen(s);
    if (n != 6 && n != 8) return false;
    for (size_t i = 0; i < n; ++i) if (!isxdigit((unsigned char)s[i])) return false;
    const unsigned long v = strtoul(s, nullptr, 16);
    if (n == 6) *c = rgb((unsigned)v, c->a);
    else *c = rgb((unsigned)(v >> 8), (v & 255) / 255.f);
    return true;
}

static void knob_ring(Point p, float r, Color fill) {
    R().shadow({p.x - r, p.y - r, 2 * r, 2 * r}, r, 3, A(alpha(rgb(0), .5f)), {0, 1});
    R().circle(p, r, A(rgb(0xffffff)));
    R().circle(p, r - 2, A(fill));
}

bool color_core(uint64_t id, Rect sw, Color* col) {
    const Palette& c = C();
    const Press p = behave(id, sw);
    const bool open = popover_open(id);
    const float hv = ease_bool(id ^ 0x48, p.hovered || open, motion().hover);
    if (hv > .01f) R().rect(expand(sw, 2.5f), A(alpha(c.text, .16f * hv)), M().radius_sm + 2.5f, 1);
    swatch(sw, *col, M().radius_sm);
    if (p.hovered) g.cursor = 2;
    if (p.clicked) { if (open) g.npop = g.depth; else open_popover(id, sw.center()); }
    if (!begin_popover(id, sw, 232, true)) return false;
    g.lay.bg = c.overlay;

    if (g.pick_id != id || !(g.pick_last == *col)) {
        to_hsv(*col, g.pick_h, g.pick_s, g.pick_v);
        g.pick_id = id;
        hex_of(*col, g.pick_hex, sizeof g.pick_hex);
    }
    bool changed = false;
    const float x = g.lay.x + 3, w = g.lay.w - 6;
    float y = g.lay.y + 3;

    // Saturation / value.
    const Rect sv{x, y, w, 136};
    {
        const Press q = behave(id ^ 0x5356, sv);
        if (q.held) {
            g.pick_s = clamp01((In().mouse.x - sv.x) / sv.w);
            g.pick_v = 1 - clamp01((In().mouse.y - sv.y) / sv.h);
            changed = true;
        }
        R().rect(sv, A(from_hsv(g.pick_h, 1, 1, 1)), M().radius);
        R().hgradient(sv, A(rgb(0xffffff)), A(rgb(0xffffff, 0)), M().radius);
        R().vgradient(sv, A(rgb(0, 0)), A(rgb(0)), M().radius);
        R().rect(sv, A(rgb(0xffffff, .06f)), M().radius, 1);
        knob_ring({sv.x + g.pick_s * sv.w, sv.y + (1 - g.pick_v) * sv.h}, 7, from_hsv(g.pick_h, g.pick_s, g.pick_v, 1));
        y = sv.b() + 12;
    }
    // Hue.
    {
        const Rect hb{x, y, w, 10};
        const Press q = behave(id ^ 0x4855, expand(hb, 4));
        if (q.held) { g.pick_h = clamp01((In().mouse.x - hb.x) / hb.w) * .9999f; changed = true; }
        const float r = hb.h * .5f;
        R().circle({hb.x + r, hb.center().y}, r, A(from_hsv(0, 1, 1, 1)));
        R().circle({hb.r() - r, hb.center().y}, r, A(from_hsv(0, 1, 1, 1)));
        const float seg = (hb.w - 2 * r) / 6;
        for (int i = 0; i < 6; ++i)
            R().hgradient({hb.x + r + i * seg - .25f, hb.y, seg + .5f, hb.h}, A(from_hsv(i / 6.f, 1, 1, 1)), A(from_hsv((i + 1) / 6.f, 1, 1, 1)));
        knob_ring({hb.x + r + g.pick_h * (hb.w - 2 * r), hb.center().y}, 7, from_hsv(g.pick_h, 1, 1, 1));
        y = hb.b() + 12;
    }
    // Alpha.
    float a = col->a;
    {
        const Rect ab{x, y, w, 10};
        const Press q = behave(id ^ 0x4150, expand(ab, 4));
        if (q.held) { a = clamp01((In().mouse.x - ab.x) / ab.w); changed = true; }
        checker(ab, ab.h * .5f);
        const Color solid = from_hsv(g.pick_h, g.pick_s, g.pick_v, 1);
        R().hgradient(ab, A(alpha(solid, 0)), A(solid), ab.h * .5f);
        const float r = ab.h * .5f;
        knob_ring({ab.x + r + a * (ab.w - 2 * r), ab.center().y}, 7, alpha(solid, std::max(a, .15f)));
        y = ab.b() + 12;
    }
    // Hex.
    {
        const Rect hx{x, y, w - 34, M().ctrl_h};
        const FieldResult f = field(id ^ 0x4858, hx, g.pick_hex, sizeof g.pick_hex, F_Value, "RRGGBB");
        if (f.changed || f.committed) {
            Color parsed = *col;
            if (parse_hex(g.pick_hex, &parsed)) { *col = parsed; to_hsv(parsed, g.pick_h, g.pick_s, g.pick_v); a = parsed.a; g.pick_last = parsed; changed = false; }
        }
        swatch({hx.r() + 8, hx.y, 26, hx.h}, *col, M().radius_sm + 1);
        y = hx.b() + 10;
    }
    // Presets.
    {
        static constexpr unsigned kPresets[] = {0xef3b3b, 0xf97316, 0xf5c542, 0x4ccb61, 0x22c7d6, 0x3b82f6, 0x8b5cf6, 0xec4899, 0xffffff, 0x0e1215};
        const int n = (int)std::size(kPresets);
        const float s = std::floor((w - (n - 1) * 4) / n);
        for (int i = 0; i < n; ++i) {
            const Rect r{x + i * (s + 4), y, s, s};
            const Press q = behave(id ^ (0x7000 + (uint64_t)i), r);
            const float qh = ease_bool(id ^ (0x7100 + (uint64_t)i), q.hovered, motion().hover);
            R().rect(r, A(rgb(kPresets[i])), M().radius_sm);
            R().rect(expand(r, 1.5f * qh), A(alpha(c.text, .5f * qh)), M().radius_sm + 1.5f * qh, 1);
            if (q.clicked) { *col = rgb(kPresets[i], col->a); to_hsv(*col, g.pick_h, g.pick_s, g.pick_v); g.pick_last = *col; hex_of(*col, g.pick_hex, sizeof g.pick_hex); a = col->a; changed = true; }
            if (q.hovered) g.cursor = 2;
        }
        y += s + 4;
    }
    g.lay.y = y;
    if (changed) {
        const Color nc = from_hsv(g.pick_h, g.pick_s, g.pick_v, a);
        if (!(nc == *col)) { *col = nc; g.pick_last = nc; hex_of(nc, g.pick_hex, sizeof g.pick_hex); }
        else changed = false;
    }
    end_popover();
    return changed;
}

// ---- the right-click menu ------------------------------------------------------------------------
static const uint64_t kMenuId = 0x6d656e75ull;

void context_menu_for(cfg::Var* var, Rect row) {
    g.menu_var = var; g.menu_row = row; g.menu_depth = g.depth; g.menu_at = In().mouse;
    open_popover(kMenuId, In().mouse);
    const auto b = binds::find(var);
    g.menu_mode = b && b->mode == binds::Mode::Toggle ? 1 : 0;
    // A new bind starts at what the setting is set to now.
    g.menu_value = b ? b->value : var ? var->number() : 0;
    In().right_pressed = false;   // used: rows drawn after this one must not also take it
}

static bool menu_item(const char* label, Icon ic, const char* right, bool enabled) {
    const Palette& c = C();
    const Rect r{g.lay.x, g.lay.y, g.lay.w, M().item_h};
    g.lay.y += r.h;
    const uint64_t id = id_of(label);
    if (!enabled) ++g.disabled;
    const Press p = behave(id, r);
    if (!enabled) --g.disabled;
    const float hv = ease_bool(id ^ 0x48, p.hovered, .04f);
    if (hv > .01f) R().rect(r, A(alpha(c.raised, hv)), M().radius_sm + 1);
    const float k = enabled ? 1.f : .4f;
    icon({r.x + 13, r.center().y}, ic, alpha(mix(c.muted, c.text, hv), k), F_IconSmall);
    const float ty = r.y + std::round((r.h - font_h(F_Body)) * .5f);
    const float lw = tw(label, F_Body);
    text({r.x + 28, ty}, label, alpha(mix(c.label, c.text, hv), k), F_Body);
    if (right && *right) {
        const float room = r.r() - 10 - (r.x + 28 + lw + 16);
        const float rw = tw(right, F_Small);
        const float ry = r.y + std::round((r.h - font_h(F_Small)) * .5f);
        if (rw <= room) text({r.r() - 10 - rw, ry}, right, alpha(c.faint, k), F_Small);
        else if (room > 24) text_fade({r.r() - 10 - room, ry}, right, alpha(c.faint, k), F_Small, room, mix(c.overlay, c.raised, hv));
    }
    if (p.hovered && enabled) g.cursor = 2;
    return enabled && p.clicked;
}

static void menu_divider() {
    R().rect({g.lay.x - 1, g.lay.y + 4, g.lay.w + 2, 1}, A(C().divider));
    g.lay.y += 9;
}

void draw_context_menu() {
    cfg::Var* var = g.menu_var;
    if (!var) return;
    const int saved_depth = g.depth;
    g.depth = g.menu_depth;
    if (!popover_open(kMenuId)) { g.menu_var = nullptr; g.depth = saved_depth; return; }
    const Palette& c = C();
    begin_popover(kMenuId, {g.menu_at.x, g.menu_at.y - 4, 0, 0}, 240);
    g.lay.bg = c.overlay;
    push_id("##context");

    // Which setting this is.
    text({g.lay.x + 8, g.lay.y + 5}, var->label(), c.text, F_Label);
    g.lay.y += font_h(F_Label) + 8;
    // Its path in the config; a script's own setting has none of ours.
    if (!(var->flags() & cfg::Detached)) {
        text({g.lay.x + 8, g.lay.y}, var->path(), c.faint, F_Caption);
        g.lay.y += font_h(F_Caption) + 6;
    } else {
        g.lay.y -= 2;
    }
    menu_divider();

    bool close = false;
    // A key on a switch.
    if (var->type() == cfg::Type::Bool && !(var->flags() & cfg::NoBind)) {
        auto* b = static_cast<cfg::Bool*>(var);
        const auto bind = binds::find(var);
        int vk = bind ? bind->vk : 0;
        const Rect r{g.lay.x, g.lay.y, g.lay.w, M().item_h + 2};
        icon({r.x + 13, r.center().y}, Icon::keyboard, c.muted, F_IconSmall);
        text({r.x + 28, r.y + std::round((r.h - font_h(F_Body)) * .5f)}, "Key", c.label, F_Body);
        const Rect chip{r.r() - 104, r.y + 3, 104, r.h - 6};
        if (key_chip(id_of("key"), chip, &vk, true)) binds::set(b, vk, g.menu_mode ? binds::Mode::Toggle : binds::Mode::Hold);
        record(id_of("key"), chip, 'm', "Key", false);   // 'm': in the right-click menu
        g.lay.y += r.h + 2;
        const Rect mr{g.lay.x, g.lay.y, g.lay.w, M().item_h + 2};
        icon({mr.x + 13, mr.center().y}, Icon::refresh, c.muted, F_IconSmall);
        text({mr.x + 28, mr.y + std::round((mr.h - font_h(F_Body)) * .5f)}, "Mode", c.label, F_Body);
        static const char* kModes[] = {"Hold", "Toggle"};
        int mode = g.menu_mode;
        if (segmented_core(id_of("mode"), {mr.r() - 104, mr.y + 3, 104, mr.h - 6}, &mode, kModes, 2)) {
            g.menu_mode = mode;
            if (bind) binds::set(b, bind->vk, mode ? binds::Mode::Toggle : binds::Mode::Hold);
        }
        g.lay.y += mr.h + 2;
        menu_divider();
    } else if ((var->type() == cfg::Type::Int || var->type() == cfg::Type::Float || var->type() == cfg::Type::Choice) &&
               var->bindable()) {
        // A key on a number or a choice: the value it sets, Hold (while the
        // key is down) or Toggle (from one press to the next).
        const auto bind = binds::find(var);
        const binds::Mode mode = g.menu_mode ? binds::Mode::Toggle : binds::Mode::Hold;
        int vk = bind ? bind->vk : 0;
        const Rect r{g.lay.x, g.lay.y, g.lay.w, M().item_h + 2};
        icon({r.x + 13, r.center().y}, Icon::keyboard, c.muted, F_IconSmall);
        text({r.x + 28, r.y + std::round((r.h - font_h(F_Body)) * .5f)}, "Key", c.label, F_Body);
        const Rect chip{r.r() - 104, r.y + 3, 104, r.h - 6};
        if (key_chip(id_of("key"), chip, &vk, true)) binds::set(var, vk, mode, g.menu_value);
        record(id_of("key"), chip, 'm', "Key", false);
        g.lay.y += r.h + 2;
        const Rect mr{g.lay.x, g.lay.y, g.lay.w, M().item_h + 2};
        icon({mr.x + 13, mr.center().y}, Icon::refresh, c.muted, F_IconSmall);
        text({mr.x + 28, mr.y + std::round((mr.h - font_h(F_Body)) * .5f)}, "Mode", c.label, F_Body);
        static const char* kModes[] = {"Hold", "Toggle"};
        int m = g.menu_mode;
        if (segmented_core(id_of("mode"), {mr.r() - 104, mr.y + 3, 104, mr.h - 6}, &m, kModes, 2)) {
            g.menu_mode = m;
            if (bind) binds::set(var, bind->vk, m ? binds::Mode::Toggle : binds::Mode::Hold, g.menu_value);
        }
        g.lay.y += mr.h + 2;
        if (bind_value(*var, &g.menu_value) && bind) binds::set(var, bind->vk, bind->mode, g.menu_value);
        flush_label();   // the Value row's label, inside this menu
        menu_divider();
    } else if (var->type() == cfg::Type::Key) {
        // A key setting (a script button's key among them): set it here.
        auto* k = static_cast<cfg::Key*>(var);
        int vk = k->get();
        const Rect r{g.lay.x, g.lay.y, g.lay.w, M().item_h + 2};
        icon({r.x + 13, r.center().y}, Icon::keyboard, c.muted, F_IconSmall);
        text({r.x + 28, r.y + std::round((r.h - font_h(F_Body)) * .5f)}, "Key", c.label, F_Body);
        const Rect chip{r.r() - 104, r.y + 3, 104, r.h - 6};
        if (key_chip(id_of("key"), chip, &vk, true)) k->set(vk);
        record(id_of("key"), chip, 'm', "Key", false);
        g.lay.y += r.h + 2;
        menu_divider();
    }

    char def[96], cur[96], clip[96];
    var->format_default(def, sizeof def);
    var->format(cur, sizeof cur);
    const bool same_type = g.clip.size && g.clip.type == var->type() && g.clip.size == var->raw_size();
    snprintf(clip, sizeof clip, "%s", same_type ? g.clip.text : "");
    if (menu_item("Reset to default", Icon::reset, def, !var->is_default())) { var->reset(); close = true; }
    if (menu_item("Copy value", Icon::copy, cur, true)) {
        g.clip.type = var->type(); g.clip.size = std::min(var->raw_size(), sizeof g.clip.bytes);
        memcpy(g.clip.bytes, var->raw(), g.clip.size);
        snprintf(g.clip.text, sizeof g.clip.text, "%s", cur);
        gfx::clipboard_set(cur);
        close = true;
    }
    if (menu_item("Paste value", Icon::paste, clip, same_type)) { var->set_raw(g.clip.bytes); close = true; }
    g.lay.y += 1;
    pop_id();
    end_popover();
    if (close) { g.npop = g.menu_depth; g.menu_var = nullptr; }
    g.depth = saved_depth;
}

} // namespace gk::ui::detail
