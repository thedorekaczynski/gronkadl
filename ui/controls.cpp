// The controls: switch, slider, select, segmented, colour, key chip, buttons,
// and the rows that put them next to a label.
#include "ui/internal.h"
#include "platform/binds.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace gk::ui::detail {

static Color lift(Color c, float t) { return mix(c, rgb(0xffffff), t); }

// ---- switch ------------------------------------------------------------------------------
bool switch_at(uint64_t id, Rect r, bool on, const Press& p) {
    const Palette& c = C();
    // The knob travels on a spring; colours follow its position, so a quick
    // double flip never shows a colour that disagrees with where the knob is.
    const float t = spring(id ^ 0x5357, on ? 1.f : 0.f, .14f);
    const float k = clamp01(t);
    const float hv = ease_bool(id ^ 0x5348, p.hovered, motion().hover);
    const float held = ease_bool(id ^ 0x5350, p.held, .045f);
    Color track = mix(c.track, c.accent_soft, k);
    track = lift(track, .05f * hv);
    R().rect(r, A(track), r.h * .5f);
    const float pad = 2, d = r.h - 2 * pad;
    const float travel = r.w - 2 * pad - d;
    // Held, the knob stretches toward where it will go.
    const float stretch = 4 * held;
    const float kx = r.x + pad + travel * t - (on ? stretch : 0);
    const Rect knob{kx, r.y + pad, d + stretch, d};
    Color fill = mix(c.knob_off, c.accent, k);
    fill = lift(fill, .1f * hv);
    R().shadow(knob, d * .5f, 3, A(alpha(rgb(0), .4f)), {0, 1});
    R().rect(knob, A(fill), d * .5f);
    return p.clicked;
}

// ---- slider --------------------------------------------------------------------------------
static float to_t(float v, float lo, float hi, bool log) {
    if (hi <= lo) return 0;
    if (log && lo > 0) return clamp01(std::log(v / lo) / std::log(hi / lo));
    return clamp01((v - lo) / (hi - lo));
}
static float from_t(float t, float lo, float hi, bool log) {
    t = clamp01(t);
    if (log && lo > 0) return lo * std::pow(hi / lo, t);
    return lo + (hi - lo) * t;
}
// The number in a formatted value, for editing ("12.5 m" -> "12.5").
static void number_only(const char* in, char* out, size_t n) {
    const char* s = in;
    while (*s && !(isdigit((unsigned char)*s) || *s == '-' || *s == '.')) ++s;
    size_t i = 0;
    while (*s && i + 1 < n && (isdigit((unsigned char)*s) || *s == '-' || *s == '.')) out[i++] = *s++;
    out[i] = 0;
}

// A setting's bind as a chip ending at `right`, centred on `cy`: its key,
// red while the key is holding the setting (or has it toggled on); click it
// to change. The chip's rect, or none while the setting has no bind.
Rect bind_chip(cfg::Var* var, uint64_t id, float right, float cy, Rect row) {
    if (!var) return {};
    const auto b = binds::find(var);
    if (!b) return {};
    char name[40];
    snprintf(name, sizeof name, "%s", cfg::key_name(b->vk));
    const float w = std::ceil(tw(name, F_Caption)) + 12;
    const Rect chip{right - w, std::round(cy - 9), w, 18};
    const Press cp = behave(id ^ 0x6b63, chip);
    const float hv = ease_bool(id ^ 0x6b68, cp.hovered, motion().hover);
    const float on = ease_bool(id ^ 0x6b6f, var->type() != cfg::Type::Bool && var->bind_on(), motion().state);
    R().rect(chip, A(lift(C().chip, .06f * hv)), M().radius_sm);
    if (on > .01f) R().rect(chip, A(alpha(C().accent, .22f * on)), M().radius_sm);
    const Color ink = b->mode == binds::Mode::Hold ? mix(C().label, C().text, hv) : mix(C().label, C().accent, .6f);
    text({chip.x + 6, chip.y + std::round((18 - font_h(F_Caption)) * .5f)}, name, mix(ink, C().text, on), F_Caption);
    if (cp.hovered) {
        g.cursor = 2;
        if (var->type() == cfg::Type::Bool)
            tooltip("%s, %s. Click to change.", cfg::key_name(b->vk), b->mode == binds::Mode::Hold ? "Hold" : "Toggle");
        else {
            char value[48];
            var->format_value(b->value, value, sizeof value);
            tooltip("%s sets %s (%s). Click to change.", cfg::key_name(b->vk), value,
                    b->mode == binds::Mode::Hold ? "while held" : "Toggle");
        }
    }
    if (cp.clicked) context_menu_for(var, row);
    return chip;
}

bool slider_core(uint64_t id, const RowOut& row, float* v, float lo, float hi, bool log, float step, bool integer,
                 const char* fmt, const char* zero, cfg::Var* bound) {
    const Palette& c = C();
    const Metrics& m = M();
    bool changed = false;
    char value[64];
    if (zero && *v == 0) snprintf(value, sizeof value, "%s", zero);   // "Off", not "0%"
    else if (integer) snprintf(value, sizeof value, fmt, (int)std::lround(*v));
    else snprintf(value, sizeof value, fmt, (double)*v);

    // The value, top right: click to type one in.
    const uint64_t fid = id ^ 0x7661;
    const float vw = std::max(34.f, tw(value, F_Value) + 12);
    const float vy = g.label.at.y - 3;
    const Rect vbox{row.row.r() - vw + 4, vy - 1, vw, font_h(F_Value) + 8};
    if (g.focus == fid) {
        const Rect fbox{row.row.r() - 66, vy - 2, 66, font_h(F_Value) + 10};
        if (g.label.set) g.label.maxw = std::min(g.label.maxw, fbox.x - 8 - g.label.at.x);
        char buf[64];
        snprintf(buf, sizeof buf, "%s", g.edit.buf);
        const FieldResult f = field(fid, fbox, buf, sizeof buf, F_Value, nullptr, true);
        if (f.committed) {
            char* end = nullptr;
            const double d = strtod(g.edit.buf, &end);
            if (end != g.edit.buf && std::isfinite(d)) {
                float nv = std::clamp((float)d, lo, hi);
                if (integer) nv = (float)std::lround(nv);
                if (nv != *v) { *v = nv; changed = true; }
            }
        }
    } else {
        // A bind's chip left of the value; while it holds the setting the
        // value reads in the accent.
        const Rect chip = bind_chip(bound, id, vbox.x - 4, vbox.center().y, row.row);
        const float left = chip.w > 0 ? chip.x : vbox.x;
        if (g.label.set) g.label.maxw = std::min(g.label.maxw, left - 8 - g.label.at.x);
        const Press p = behave(fid, vbox);
        const float hv = ease_bool(fid, p.hovered, motion().hover);
        const float held = ease_bool(fid ^ 0x68, bound && bound->bind_on(), motion().state);
        if (hv > .01f) R().rect(vbox, A(alpha(c.field_hover, hv)), m.radius_sm);
        R().text({vbox.r() - 6 - tw(value, F_Value), vy + 3}, value, A(mix(mix(c.label, c.text, hv), c.accent, held)), F_Value);
        if (p.hovered) g.cursor = 1;
        if (p.clicked) {
            char num[64];
            number_only(value, num, sizeof num);
            focus_field(fid, num);
        }
    }

    // The track.
    const float ty = row.row.b() - 10;
    const Rect track{row.row.x, ty - 2, row.row.w, 4};
    const Rect hit{track.x - 6, ty - 9, track.w + 12, 18};
    const Press p = behave(id, hit);
    const float hv = ease_bool(id ^ 0x48, p.hovered || p.held, motion().hover);
    if (p.held) {
        float t;
        if (In().shift) {   // fine adjustment: a tenth of the pointer's movement
            const float dx = In().mouse.x - In().previous.x;
            t = to_t(*v, lo, hi, log) + dx / track.w * .1f;
        } else {
            t = (In().mouse.x - track.x) / track.w;
        }
        float nv = from_t(t, lo, hi, log);
        if (step > 0) nv = std::round(nv / step) * step;
        if (integer) nv = (float)std::lround(nv);
        nv = std::clamp(nv, lo, hi);
        if (nv != *v) { *v = nv; changed = true; }
        g.cursor = 2;
    }
    const float target = to_t(*v, lo, hi, log);
    // The fill follows the value on a short spring: clicks glide, drags track.
    const float t = p.held ? (snap(id ^ 0x54, target), target) : spring(id ^ 0x54, target, .09f);
    R().rect(track, A(c.track), 2);
    const float fx = track.x + track.w * clamp01(t);
    if (fx > track.x + .5f) R().rect({track.x, track.y, fx - track.x, track.h}, A(mix(c.accent, c.accent_hover, hv)), 2);
    const float kr = 5.5f + 1.5f * hv;
    R().shadow({fx - kr, ty - kr, kr * 2, kr * 2}, kr, 3, A(alpha(rgb(0), .45f)), {0, 1});
    R().circle({fx, ty}, kr, A(c.knob));
    if (p.held) R().circle({fx, ty}, kr + 4, A(alpha(c.accent, .18f)));
    return changed;
}

// ---- select ---------------------------------------------------------------------------------
static void draw_box(Rect box, float hv, float open) {
    const Palette& c = C();
    R().rect(box, A(mix(mix(c.field, c.field_hover, hv), c.field_hover, open)), M().radius);
    if (open > .01f) R().rect(box, A(alpha(c.accent, .45f * open)), M().radius, 1);
}

bool select_core(uint64_t id, Rect box, int* v, const char* const* names, int count, bool row_hovered,
                 const char* const* helps, uint32_t locked, const char* why) {
    const auto is_locked = [&](int i) { return i >= 0 && i < 32 && (locked >> i & 1); };
    const Palette& c = C();
    const Metrics& m = M();
    const Press p = behave(id, box);
    const bool open = popover_open(id);
    const float hv = ease_bool(id ^ 0x48, p.hovered || (row_hovered && !open), motion().hover);
    const float ov = ease_bool(id ^ 0x4f, open, motion().hover);
    draw_box(box, hv, ov);
    const char* cur = *v >= 0 && *v < count ? names[*v] : "";
    const float th = font_h(F_Body);
    text_fade({box.x + 9, box.y + std::round((box.h - th) * .5f)}, cur, c.text, F_Body, box.w - 9 - 24,
              mix(mix(c.field, c.field_hover, hv), c.field_hover, ov));
    icon({box.r() - 13, box.center().y}, open ? Icon::chevron_up : Icon::chevron_down, mix(c.muted, c.text, hv), F_IconSmall);
    if (p.hovered) g.cursor = 2;
    if (p.pressed) { if (open) g.npop = g.depth; else open_popover(id, {box.center().x, box.b()}); }

    bool changed = false;
    float widest = 0;
    for (int i = 0; i < count; ++i) widest = std::max(widest, tw(names[i], F_Body));
    const float w = std::max(box.w, std::min(320.f, widest + 46));
    if (!begin_popover(id, box, w)) return false;
    g.lay.bg = c.overlay;
    // Keyboard: arrows move the highlight, Enter picks it.
    const uint64_t hk = id ^ 0x6869;
    int hi = (int)std::lround(held(hk, (float)*v));
    const bool navigating = In().key_pressed(VK_DOWN) || In().key_pressed(VK_UP);
    if (In().key_pressed(VK_DOWN)) { hi = std::min(count - 1, hi + 1); In().consume_key(VK_DOWN); }
    if (In().key_pressed(VK_UP)) { hi = std::max(0, hi - 1); In().consume_key(VK_UP); }
    const float ih = m.item_h;
    const float maxh = 10.5f * ih;
    const float full = count * ih;
    const bool scrolls = full > maxh;
    const Rect area{g.lay.x, g.lay.y, g.lay.w, std::min(full, maxh)};
    float scroll = 0;
    if (scrolls) {
        const uint64_t sk = id ^ 0x7363;
        float target = held(sk ^ 1, -1);
        if (target < 0) target = std::clamp((*v - 4.f) * ih, 0.f, full - maxh);   // first frame: show the selection
        if (mouse_in(area) && In().wheel != 0) { target -= In().wheel * ih * 3; In().wheel = 0; }
        // Only arrow navigation should pull the list back to the highlight.
        if (navigating) {
            if (hi * ih < target) target = hi * ih;
            if ((hi + 1) * ih > target + maxh) target = (hi + 1) * ih - maxh;
        }
        target = std::clamp(target, 0.f, full - maxh);
        snap(sk ^ 1, target);
        scroll = spring(sk, target, .12f);
        R().push_clip(area);
    }
    for (int i = 0; i < count; ++i) {
        const Rect it{area.x, area.y + i * ih - scroll, area.w, ih};
        if (it.b() < area.y || it.y > area.b()) continue;
        const Press ip = behave(id_of(i) ^ id, intersect(it, area));
        if (ip.hovered && (In().mouse.x != In().previous.x || In().mouse.y != In().previous.y)) hi = i;
        const bool sel = i == *v;
        const bool shut = is_locked(i);
        const float hl = shut ? 0.f : ease_bool(id ^ 0x100 ^ (uint64_t)i, i == hi, .04f);
        if (hl > .01f) R().rect(inset(it, 0, 1), A(alpha(c.raised, hl)), m.radius_sm + 1);
        const float ty = it.y + std::round((ih - font_h(F_Body)) * .5f);
        text_fade({it.x + 9, ty}, names[i], shut ? alpha(c.muted, .6f) : sel ? c.accent : mix(c.label, c.text, hl),
                  F_Body, it.w - 36, mix(c.overlay, c.raised, hl));
        if (shut) icon({it.r() - 14, it.center().y}, Icon::lock, alpha(c.muted, .6f), F_IconSmall);
        else if (sel) icon({it.r() - 14, it.center().y}, Icon::check, c.accent, F_IconSmall);
        const char* tip = shut ? why : helps ? helps[i] : nullptr;
        if (ip.hovered && tip && *tip) {
            snprintf(g.tip, sizeof g.tip, "%s", tip);
            g.tip_owner = id_of(i) ^ id ^ 0x7469; g.tip_anchor = intersect(it, area); g.tip_set = true;
        }
        if (ip.clicked && !shut) { *v = i; changed = true; g.npop = g.depth - 1; }
    }
    if (scrolls) {
        R().pop_clip();
        // A thin indicator of where the list is.
        const float bar = area.h * area.h / full;
        const float by = area.y + (area.h - bar) * (scroll / (full - maxh));
        R().rect({area.r() + 1, by + 2, 2, bar - 4}, A(alpha(c.muted, .5f)), 1);
    }
    g.lay.y += area.h;
    snap(hk, (float)hi);
    // Enter is the list's while it's open, a locked option's too (it just
    // picks nothing).
    if (In().key_pressed(VK_RETURN)) {
        In().consume_key(VK_RETURN);
        if (!is_locked(hi)) { *v = hi; changed = true; g.npop = g.depth - 1; }
    }
    end_popover();
    return changed;
}

// ---- segmented ------------------------------------------------------------------------------
static float segment_width(const char* const* names, int count) {
    float w = 0;
    for (int i = 0; i < count; ++i) w += std::ceil(tw(names[i], F_Label)) + 20;
    return w + 4;
}

bool segmented_core(uint64_t id, Rect box, int* v, const char* const* names, int count) {
    const Palette& c = C();
    const Metrics& m = M();
    R().rect(box, A(c.field), m.radius);
    // Segments share the width in proportion to their labels.
    float natural = 0, widths[cfg::Choice::kMax]{};
    for (int i = 0; i < count; ++i) { widths[i] = std::ceil(tw(names[i], F_Label)) + 20; natural += widths[i]; }
    const float inner = box.w - 4;
    const float k = inner / std::max(1.f, natural);
    float x = box.x + 2;
    float sel_x = x, sel_w = 0;
    bool changed = false;
    Rect seg[cfg::Choice::kMax];
    for (int i = 0; i < count; ++i) {
        seg[i] = {std::round(x), box.y + 2, std::round(x + widths[i] * k) - std::round(x), box.h - 4};
        if (i == *v) { sel_x = seg[i].x; sel_w = seg[i].w; }
        x += widths[i] * k;
    }
    // The selection plate glides between segments.
    const float px = spring_from(id ^ 0x7078, box.x, sel_x, .12f), pw = spring(id ^ 0x7077, sel_w, .12f);
    const Rect plate{px, box.y + 2, pw, box.h - 4};
    R().shadow(plate, m.radius - 1, 4, A(alpha(rgb(0), .35f)), {0, 1});
    R().rect(plate, A(c.chip), m.radius - 1);
    for (int i = 0; i < count; ++i) {
        const Press p = behave(id ^ (0x5300 + (uint64_t)i), seg[i]);
        const float hv = ease_bool(id ^ (0x5400 + (uint64_t)i), p.hovered, motion().hover);
        const bool sel = i == *v;
        const Color ink = sel ? c.text : mix(c.muted, c.label, hv);
        const float w = tw(names[i], F_Label);
        const float avail = seg[i].w - 8;
        if (w <= avail) text({seg[i].x + std::round((seg[i].w - w) * .5f), seg[i].y + std::round((seg[i].h - font_h(F_Label)) * .5f)}, names[i], ink, F_Label);
        else text_fade({seg[i].x + 4, seg[i].y + std::round((seg[i].h - font_h(F_Label)) * .5f)}, names[i], ink, F_Label, avail, sel ? c.chip : c.field);
        if (p.hovered && !sel) g.cursor = 2;
        if (p.clicked && !sel) { *v = i; changed = true; }
    }
    return changed;
}

// ---- key chip --------------------------------------------------------------------------------
bool key_chip(uint64_t id, Rect box, int* vk, bool allow_mouse) {
    const Palette& c = C();
    const Metrics& m = M();
    const Press p = behave(id, box);
    const bool listening = g.capture == id;
    if (listening) g.capture_seen = true;
    const float hv = ease_bool(id ^ 0x48, p.hovered, motion().hover);
    const float lv = ease_bool(id ^ 0x4c, listening, motion().state);
    R().rect(box, A(mix(lift(c.chip, .04f * hv), c.accent_soft, lv)), m.radius_sm + 1);
    if (lv > .01f) {
        const float pulse = .55f + .45f * std::sin((float)g.time * 6.f);
        R().rect(box, A(alpha(c.accent, (.35f + .4f * pulse) * lv)), m.radius_sm + 1, 1);
    }
    char name[32];
    const char* shown = listening ? "Press a key" : *vk ? cfg::key_name(*vk) : "None";
    snprintf(name, sizeof name, "%s", shown);
    const Color ink = listening ? c.text : *vk ? mix(c.label, c.text, hv) : c.faint;
    const int f = F_Small;
    const float w = tw(name, f);
    if (w <= box.w - 10) text({box.x + std::round((box.w - w) * .5f), box.y + std::round((box.h - font_h(f)) * .5f)}, name, ink, f);
    else text_fade({box.x + 5, box.y + std::round((box.h - font_h(f)) * .5f)}, name, ink, f, box.w - 10, c.chip);
    if (p.hovered) g.cursor = 2;
    bool changed = false;
    if (p.clicked && !listening) { g.capture = id; g.capture_seen = true; g.focus = 0; }
    else if (listening) {
        for (int i = 0; i < In().nkeys; ++i) {
            const int k = In().keys[i];
            if (!k) continue;
            if (k == VK_ESCAPE) { g.capture = 0; In().consume_key(k); break; }
            if (k == VK_BACK || k == VK_DELETE) { *vk = 0; changed = true; g.capture = 0; In().consume_key(k); break; }
            if (!allow_mouse && (k == VK_RBUTTON || k == VK_MBUTTON || k == VK_XBUTTON1 || k == VK_XBUTTON2)) continue;
            if (k == VK_RBUTTON && p.hovered) continue;   // a right-click on the chip is not a bind
            *vk = k; changed = true; g.capture = 0; In().consume_key(k);
            break;
        }
        // A left click elsewhere stops listening.
        if (In().pressed && !p.hovered) g.capture = 0;
    }
    return changed;
}

// ---- colour swatch --------------------------------------------------------------------------------
void checker(Rect r, float radius) {
    R().rect(r, A(rgb(0xd8dadc)), radius);
    // A 2x? grid of darker squares, clipped to the shape by drawing small rects.
    const float s = 5;
    R().push_clip(r);
    for (float y = r.y; y < r.b(); y += s)
        for (float x = r.x + (std::fmod((y - r.y) / s, 2.f) < 1 ? 0 : s); x < r.r(); x += 2 * s)
            R().rect({x, y, std::min(s, r.r() - x), std::min(s, r.b() - y)}, A(rgb(0x9a9ea2)));
    R().pop_clip();
}

// A colour with alpha shows both: the left half opaque, the right half over a
// checkerboard, so the hue and the transparency each read at a glance.
void swatch(Rect r, Color col, float radius) {
    if (col.a < .995f) {
        checker(r, radius);
        R().rect(r, A(col), radius);
        R().push_clip({r.x, r.y, std::round(r.w * .5f), r.h});
        R().rect(r, A(alpha(col, 1 / std::max(col.a, .001f))), radius);
        R().pop_clip();
    } else {
        R().rect(r, A(col), radius);
    }
    R().rect(r, A(rgb(0xffffff, .1f)), radius, 1);
}

} // namespace gk::ui::detail

namespace gk::ui {
using namespace detail;

// ---- toggle ----------------------------------------------------------------------------------------
static bool toggle_impl(const char* label, const char* help, Icon icon, bool* v, cfg::Bool* var) {
    RowSpec s{label};
    s.help = help; s.icon = icon; s.var = var; s.kind = 't';
    s.ctrl_w = M().switch_w; s.ctrl_h = M().switch_h;
    const uint64_t pre = var ? id_of(var->path()) : id_of(label);
    s.lit = ease_bool(pre ^ 0x4c, *v, motion().state);
    RowOut o;
    if (!row(s, o)) return false;
    // The bind, as a chip left of the switch: click it to change the key.
    // Unbound, a faint key after the label while the row is hovered: click
    // it to give one. Both open the row's menu (Key, Hold or Toggle).
    float left = o.ctrl.x;
    Rect hint{};
    if (var) {
        if (const auto b = binds::find(var)) {
            char name[40];
            snprintf(name, sizeof name, "%s", cfg::key_name(b->vk));
            const float w = std::ceil(tw(name, F_Caption)) + 12;
            const Rect chip{o.ctrl.x - 8 - w, o.row.y + std::round((o.row.h - 18) * .5f), w, 18};
            const Press cp = behave(o.id ^ 0x6b63, chip);
            const float hv = ease_bool(o.id ^ 0x6b68, cp.hovered, motion().hover);
            R().rect(chip, A(lift(C().chip, .06f * hv)), M().radius_sm);
            text({chip.x + 6, chip.y + std::round((18 - font_h(F_Caption)) * .5f)}, name,
                 b->mode == binds::Mode::Hold ? mix(C().label, C().text, hv) : mix(C().label, C().accent, .6f), F_Caption);
            if (cp.hovered) {
                g.cursor = 2;
                tooltip("%s, %s. Click to change.", cfg::key_name(b->vk), b->mode == binds::Mode::Hold ? "Hold" : "Toggle");
            }
            if (cp.clicked) context_menu_for(var, o.row);
            left = chip.x;
            if (g.label.set) g.label.maxw = std::min(g.label.maxw, chip.x - 8 - g.label.at.x);
        } else if (!(var->flags() & (cfg::NoBind | cfg::Detached)) && o.hovered && g.label.set && !blocked()) {
            // Drawn with the label (flush_label), once any gear or swatch
            // has taken its room; its spot is the label's end.
            g.label.hint = var;
            g.label.hint_id = o.id ^ 0x6b69;
            hint = key_hint_rect(g.label);
            if (held(g.label.hint_id ^ 2, 0) < .5f) hint = {};   // not drawn last frame: no spot to keep clear
        }
    }
    g.row_ctrl.x = left;
    // The whole row is the target, except the strip where a gear goes and
    // the key hint.
    const Point mp = In().mouse;
    const bool in_gap = (mp.x >= left - 34 && mp.x < o.ctrl.x - 1) || (hint.w > 0 && hint.contains(mp));
    const Press p = behave(o.id, in_gap ? Rect{} : o.row);
    if (p.hovered) g.cursor = 2;
    switch_at(o.id, o.ctrl, *v, p);
    g.last_id = o.id; g.last_rect = o.row; g.last_hovered = o.hovered;
    if (p.clicked) { *v = !*v; return true; }
    return false;
}

bool toggle(cfg::Bool& v, Icon icon) {
    bool b = v.get();
    if (!toggle_impl(v.label(), v.help(), icon, &b, &v)) return false;
    v.set(b);
    return true;
}
bool toggle(const char* label, bool* v, const char* help, Icon icon) { return toggle_impl(label, help, icon, v, nullptr); }

bool toggle_color(cfg::Bool& on, cfg::Color& c, Icon icon) {
    const bool changed = toggle(on, icon);
    if (!g.row_id) return changed;
    // The swatch sits left of the switch (and its bind chip).
    const Rect sw{g.row_ctrl.x - 8 - 26, g.row_rect.y + std::round((g.row_rect.h - 16) * .5f), 26, 16};
    gk::Color col = c.get();
    const uint64_t id = id_of(c.path());
    const bool picked = color_core(id, sw, &col);
    if (picked) c.set(col);
    if (g.label.set) g.label.maxw = std::min(g.label.maxw, sw.x - 8 - g.label.at.x);
    g.row_ctrl.x = sw.x;
    return changed || picked;
}

// ---- sliders ---------------------------------------------------------------------------------------
static bool slider_impl(const char* label, const char* help, Icon icon, cfg::Var* var, float* v, float lo, float hi,
                        bool log, float step, bool integer, const char* fmt, const char* zero = nullptr) {
    RowSpec s{label};
    s.help = help; s.icon = icon; s.var = var; s.stacked = true; s.kind = 'l';
    RowOut o;
    if (!row(s, o)) return false;
    return slider_core(o.id, o, v, lo, hi, log, step, integer, fmt, zero, var);
}

bool slider(cfg::Float& v, Icon icon) {
    const float hi = v.top();
    float f = std::min(v.get(), hi);
    if (!slider_impl(v.label(), v.help(), icon, &v, &f, v.opts.lo, hi, v.opts.log, v.opts.step, false, v.opts.fmt,
                     v.opts.zero)) return false;
    v.set(v.clamp(std::min(f, hi)));
    return true;
}
bool slider(cfg::Int& v, Icon icon) {
    const int hi = v.top();
    float f = (float)std::min(v.get(), hi);
    if (!slider_impl(v.label(), v.help(), icon, &v, &f, (float)v.opts.lo, (float)hi, false, (float)std::max(1, v.opts.step), true, v.opts.fmt)) return false;
    v.set(v.clamp(std::min((int)std::lround(f), hi)));
    return true;
}
bool slider(const char* label, float* v, float lo, float hi, const char* fmt, const char* help) {
    return slider_impl(label, help, Icon::None, nullptr, v, lo, hi, false, 0, false, fmt);
}
bool slider(const char* label, int* v, int lo, int hi, const char* fmt, const char* help) {
    float f = (float)*v;
    if (!slider_impl(label, help, Icon::None, nullptr, &f, (float)lo, (float)hi, false, 1, true, fmt)) return false;
    *v = (int)std::lround(f);
    return true;
}

// ---- selects ------------------------------------------------------------------------------------------
// `rules`: the choice whose helps and locks the list shows (the row's own
// setting, or the one a key's value is for).
static bool select_impl(const char* label, const char* help, Icon icon, cfg::Var* var, int* v, const char* const* names,
                        int count, const cfg::Choice* rules = nullptr) {
    RowSpec s{label};
    s.help = help; s.icon = icon; s.var = var; s.kind = 'c';
    // As wide as its longest option needs, up to what the label leaves free.
    float widest = 0;
    for (int i = 0; i < count; ++i) widest = std::max(widest, tw(names[i], F_Body));
    // Narrower than the usual control when that keeps the label whole and the
    // longest option still fits.
    const float room = g.lay.w - std::ceil(tw(label, F_Label)) - (icon != Icon::None ? 23 : 0) - 20;
    const float need = std::ceil(widest) + 9 + 30;
    s.ctrl_w = need <= room ? std::min(std::max(M().ctrl_w, need), room) : std::max(M().ctrl_w, room);
    RowOut o;
    if (!row(s, o)) return false;
    const Rect chip = bind_chip(var, o.id, o.ctrl.x - 8, o.ctrl.center().y, o.row);
    if (chip.w > 0 && g.label.set) g.label.maxw = std::min(g.label.maxw, chip.x - 8 - g.label.at.x);
    const cfg::Choice* ch = rules ? rules
                            : var && var->type() == cfg::Type::Choice ? static_cast<cfg::Choice*>(var) : nullptr;
    return select_core(o.id ^ 0x5e1, o.ctrl, v, names, count, false, ch ? ch->helps : nullptr,
                       ch ? ch->locks() : 0u, ch ? ch->lock.why : nullptr);
}

bool detail::bind_value(cfg::Var& var, double* value) {
    switch (var.type()) {
    // A key's value stops where the setting's own row does: its top, its
    // locked options.
    case cfg::Type::Float: {
        auto& f = static_cast<cfg::Float&>(var);
        const float hi = f.top();
        float x = std::min(f.clamp((float)*value), hi);
        if (!slider_impl("Value", nullptr, Icon::sliders, nullptr, &x, f.opts.lo, hi, f.opts.log, f.opts.step, false,
                         f.opts.fmt, f.opts.zero)) return false;
        *value = std::min(f.clamp(x), hi);
        return true;
    }
    case cfg::Type::Int: {
        auto& n = static_cast<cfg::Int&>(var);
        const int hi = n.top();
        float x = (float)std::min(n.clamp((int)std::lround(*value)), hi);
        if (!slider_impl("Value", nullptr, Icon::sliders, nullptr, &x, (float)n.opts.lo, (float)hi, false,
                         (float)std::max(1, n.opts.step), true, n.opts.fmt)) return false;
        *value = std::min(n.clamp((int)std::lround(x)), hi);
        return true;
    }
    case cfg::Type::Choice: {
        auto& c = static_cast<cfg::Choice&>(var);
        int i = c.clamp((int)std::lround(*value));
        if (!select_impl("Value", nullptr, Icon::sliders, nullptr, &i, c.names, c.count, &c)) return false;
        if (c.locked(i)) return false;
        *value = c.clamp(i);
        return true;
    }
    default: return false;
    }
}

bool select(cfg::Choice& v, Icon icon) {
    int i = v.get();
    if (!select_impl(v.label(), v.help(), icon, &v, &i, v.names, v.count)) return false;
    v.set(v.clamp(i));
    return true;
}
bool select(const char* label, int* v, const char* const* names, int count, const char* help, Icon icon) {
    return select_impl(label, help, icon, nullptr, v, names, count);
}
bool select(const char* label, int* v, std::initializer_list<const char*> names, const char* help) {
    return select_impl(label, help, Icon::None, nullptr, v, names.begin(), (int)names.size());
}

bool choice(cfg::Choice& v, Icon icon) {
    // Segmented when every option fits beside the label, a dropdown when not.
    const float need = segment_width(v.names, v.count);
    const float room = g.lay.w - M().label_min - (icon != Icon::None ? 23 : 0);
    // A choice with locked options is a dropdown, where a lock can show.
    if (v.count > 4 || need > room || v.locks()) return select(v, icon);
    RowSpec s{v.label()};
    s.help = v.help(); s.icon = icon; s.var = &v; s.kind = 'c';
    s.ctrl_w = std::max(M().ctrl_w, need);
    RowOut o;
    if (!row(s, o)) return false;
    const Rect chip = bind_chip(&v, o.id, o.ctrl.x - 8, o.ctrl.center().y, o.row);
    if (chip.w > 0 && g.label.set) g.label.maxw = std::min(g.label.maxw, chip.x - 8 - g.label.at.x);
    int i = v.get();
    if (!segmented_core(o.id ^ 0x5e9, o.ctrl, &i, v.names, v.count)) return false;
    v.set(v.clamp(i));
    return true;
}

// ---- tabs ------------------------------------------------------------------------------------
bool tabs(const char* id_text, int* v, const char* const* names, int count) {
    count = std::min(count, (int)cfg::Choice::kMax);
    const Rect box = canvas(M().ctrl_h + 2);
    if (box.w <= 0 || count <= 0) return false;
    const uint64_t id = id_of(id_text);
    // Each tab's place, as segmented_core shares the width, for lookup.
    float natural = 0, widths[cfg::Choice::kMax]{};
    for (int i = 0; i < count; ++i) { widths[i] = std::ceil(tw(names[i], F_Label)) + 20; natural += widths[i]; }
    const float k = (box.w - 4) / std::max(1.f, natural);
    float x = box.x + 2;
    for (int i = 0; i < count; ++i) {
        record(id ^ (0x7a00 + (uint64_t)i), {x, box.y, widths[i] * k, box.h}, 'h', names[i], false);
        x += widths[i] * k;
    }
    return segmented_core(id, box, v, names, count);
}

// ---- colour ---------------------------------------------------------------------------------------------
bool color(cfg::Color& v, Icon icon) {
    RowSpec s{v.label()};
    s.help = v.help(); s.icon = icon; s.var = &v; s.kind = 'k';
    s.ctrl_w = 34; s.ctrl_h = 18;
    RowOut o;
    if (!row(s, o)) return false;
    gk::Color c = v.get();
    if (!color_core(o.id ^ 0xc01, o.ctrl, &c)) return false;
    v.set(c);
    return true;
}

// ---- key bind -------------------------------------------------------------------------------------------------
bool keybind(cfg::Key& v, Icon icon) {
    RowSpec s{v.label()};
    s.help = v.help(); s.icon = icon; s.var = &v; s.kind = 'b';
    s.ctrl_w = 96; s.ctrl_h = 22;
    RowOut o;
    if (!row(s, o)) return false;
    int vk = v.get();
    if (!key_chip(o.id ^ 0x6b, o.ctrl, &vk, true)) return false;
    v.set(vk);
    return true;
}

// ---- text ---------------------------------------------------------------------------------------------------
bool text(cfg::Text& v, const char* placeholder, Icon icon) {
    RowSpec s{v.label()};
    s.help = v.help(); s.icon = icon; s.var = &v; s.kind = 'x';
    RowOut o;
    if (!row(s, o)) return false;
    const FieldResult f = field(o.id ^ 0x78, o.ctrl, v.buffer(), cfg::Text::kCap, F_Body, placeholder);
    if (f.changed) v.touch();
    return f.changed;
}
bool input(const char* label, char* buf, size_t cap, const char* placeholder, const char* help) {
    RowSpec s{label};
    s.help = help; s.kind = 'x';
    RowOut o;
    if (!row(s, o)) return false;
    return field(o.id ^ 0x78, o.ctrl, buf, cap, F_Body, placeholder).changed;
}

// ---- buttons ---------------------------------------------------------------------------------------------------
bool detail::button_at(uint64_t id, Rect r, const char* label, Style style, Icon ic) {
    const Palette& c = C();
    record(id, r, 'b', label, false);
    const Press p = behave(id, r);
    const float hv = ease_bool(id ^ 0x48, p.hovered, motion().hover);
    const float dn = ease_bool(id ^ 0x44, p.held, .04f);
    Color bg, ink;
    switch (style) {
    case Style::Primary: bg = mix(c.accent, c.accent_hover, hv); ink = c.on_accent; break;
    case Style::Danger: bg = mix(alpha(c.bad, .14f), alpha(c.bad, .26f), hv); ink = mix(c.bad, c.text, .4f); break;
    case Style::Ghost: bg = alpha(c.raised, hv); ink = mix(c.label, c.text, hv); break;
    default:
        // A quiet field that warms to the accent under the pointer.
        bg = mix(c.field, mix(c.field, c.accent, .55f), hv); ink = mix(c.label, c.text, hv); break;
    }
    bg = mix(bg, rgb(0), .18f * dn);
    if (style == Style::Secondary) R().rect(r, A(lift(bg, 0)), M().radius);
    else R().rect(r, A(bg), M().radius);
    if (style == Style::Secondary) R().rect(r, A(alpha(rgb(0xffffff), .035f * (1 - hv))), M().radius, 1);
    const float w = tw(label, F_Label) + (ic != Icon::None ? 20 : 0);
    float x = r.x + std::round((r.w - w) * .5f);
    const float y = r.y + std::round((r.h - font_h(F_Label)) * .5f);
    if (ic != Icon::None) { icon({x + 7, r.center().y}, ic, ink, F_IconSmall); x += 20; }
    if (w <= r.w - 12) text({x, y}, label, ink, F_Label);
    else text_fade({r.x + 8, y}, label, ink, F_Label, r.w - 16, bg);
    if (p.hovered) g.cursor = 2;
    return p.clicked;
}

bool button(const char* label, Style style, const char* help, Icon ic) {
    flush_label();
    if (g.filter && g.depth == 0 && !g.card.title_match && !icontains(label, g.filter)) return false;
    if (g.depth == 0) { g.card.shown = true; if (!g.card.titled) { g.card.titled = true; } }
    const float h = M().ctrl_h + 4;
    const Rect r{g.lay.x, g.lay.y + 3, g.lay.w, h};
    g.lay.y += h + 6;
    const uint64_t id = id_of(label);
    record(id, r, 'u', label, false);
    const bool clicked = button_at(id, r, label, style, ic);
    if (help && g.last_hovered) tooltip("%s", help);
    return clicked;
}

bool button(const char* label, cfg::Key& key, Style style, const char* help, Icon ic) {
    flush_label();
    if (g.filter && g.depth == 0 && !g.card.title_match && !icontains(label, g.filter)) return false;
    if (g.depth == 0) { g.card.shown = true; if (!g.card.titled) { g.card.titled = true; } }
    const float h = M().ctrl_h + 4;
    const Rect r{g.lay.x, g.lay.y + 3, g.lay.w, h};
    g.lay.y += h + 6;
    const uint64_t id = id_of(label);
    record(id, r, 'u', label, false);
    const bool clicked = button_at(id, r, label, style, ic);
    // Its key at the right end, as a switch shows its bind.
    if (const int vk = key.get()) {
        const char* name = cfg::key_name(vk);
        const float w = std::ceil(tw(name, F_Caption)) + 12;
        const Rect chip{r.r() - 6 - w, r.y + std::round((r.h - 18) * .5f), w, 18};
        R().rect(chip, A(C().chip), M().radius_sm);
        text({chip.x + 6, chip.y + std::round((18 - font_h(F_Caption)) * .5f)}, name, C().label, F_Caption);
    }
    if (g.last_hovered && In().right_pressed) context_menu_for(&key, r);
    if (g.last_hovered) {
        if (help) tooltip("%s Right-click to give it a key.", help);
        else tooltip("Right-click to give it a key.");
    }
    return clicked;
}

void bind_row(cfg::Var& target, Icon icon) {
    const auto b = binds::find(&target);
    if (!b) return;
    const int vk = b->vk;
    const binds::Mode mode = b->mode;
    const double value = b->value;
    // The setting's name (and the value its key sets) on its line, its key,
    // Hold or Toggle and the cross on the line under it.
    // The cross at the right end, Hold or Toggle before it, the key's chip
    // taking the rest of the card's width.
    constexpr float kModes = 104, kGap = 6, kX = 22;
    char label[128];
    if (target.type() == cfg::Type::Bool) snprintf(label, sizeof label, "%s", target.label());
    else {
        char v[48];
        target.format_value(value, v, sizeof v);
        snprintf(label, sizeof label, "%s: %s", target.label(), v);
    }
    RowSpec s{label};
    s.help = target.help(); s.icon = icon; s.var = &target; s.kind = 'k';
    s.stacked = true; s.ctrl_h = 22; s.height = M().row_h + 28;
    RowOut o;
    if (!row(s, o)) return;
    const float x0 = o.ctrl.x;
    const float kChip = std::clamp(o.ctrl.w - kX - kModes - 2 * kGap, 56.f, 140.f);
    int key = vk;
    if (key_chip(o.id ^ 0x6b, {x0, o.ctrl.y, kChip, o.ctrl.h}, &key, true)) {
        binds::set(&target, key, mode, value);   // none: the bind goes
        return;
    }
    static const char* kNames[] = {"Hold", "Toggle"};
    int m = mode == binds::Mode::Toggle;
    if (segmented_core(o.id ^ 0x6d, {o.ctrl.r() - kX - kGap - kModes, o.ctrl.y, kModes, o.ctrl.h}, &m, kNames, 2)) {
        binds::set(&target, vk, m ? binds::Mode::Toggle : binds::Mode::Hold, value);
        return;
    }
    const Rect x{o.ctrl.r() - kX, o.ctrl.y, kX, o.ctrl.h};
    const Press p = behave(o.id ^ 0x78, x);
    const float hv = ease_bool(o.id ^ 0x79, p.hovered, motion().hover);
    if (hv > .01f) R().rect(x, A(alpha(C().bad, .18f * hv)), M().radius_sm);
    detail::icon(x.center(), Icon::close, mix(C().faint, C().bad, hv), F_IconSmall);
    if (p.hovered) { g.cursor = 2; tooltip("Remove this key"); }
    if (p.clicked) binds::set(&target, 0, mode);
}

int buttons(const char* label, std::initializer_list<const char*> names, const char* help) {
    float need = 0;
    for (const char* n : names) need += std::ceil(tw(n, F_Label)) + 24 + 6;
    RowSpec s{label};
    s.help = help; s.kind = 'u';
    s.ctrl_w = need - 6;
    RowOut o;
    if (!row(s, o)) return -1;
    int hit = -1, i = 0;
    float x = o.ctrl.x;
    for (const char* n : names) {
        const float w = std::ceil(tw(n, F_Label)) + 24;
        if (button_at(o.id ^ (0xb700 + (uint64_t)i), {x, o.ctrl.y, w, o.ctrl.h}, n, Style::Secondary, Icon::None)) hit = i;
        x += w + 6; ++i;
    }
    return hit;
}

} // namespace gk::ui
