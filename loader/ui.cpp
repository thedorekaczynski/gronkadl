// loader/ui.cpp - see ui.h.
#include "loader/ui.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace gk::loader {

uint32_t hash_id(std::string_view s, uint32_t seed) {
    uint32_t h = seed;
    for (char c : s) { h ^= (uint8_t)c; h *= 16777619u; }
    return h ? h : 1;
}

void Ui::frame(float dt_) {
    dt = std::clamp(dt_, 0.f, 0.1f);
    time += dt;
    moving_ = false;
    cursor = Cursor::Arrow;
    caret_blink_ += dt;
    if (in.released && !in.down && active_ && !in.pressed) {
        // A release with nothing under it still ends the press (handled by press()).
    }
}

void Ui::tip(uint32_t id, const Rect& r, std::wstring_view text) {
    if (!over(r) || in.down) return;
    if (id != tip_id_) { tip_since_ = time; }
    tip_seen_ = id;
    tip_rect_ = r;
    tip_text_.assign(text);
}

void Ui::tips() {
    tip_id_ = tip_seen_;
    tip_seen_ = 0;
    if (!tip_id_) return;
    const float wait = reduced ? 0.35f : 0.45f;
    const float age = (float)(time - tip_since_);
    if (age < wait) { moving_ = true; return; }
    const float a = reduced ? 1.f : std::min(1.f, (age - wait) / 0.12f);
    if (a < 1) moving_ = true;
    const Font f{11.5f, Weight::Medium};
    const float tw = p.measure(tip_text_, f);
    const float w = tw + 16, h = 24;
    // Above the control, kept inside the card; below it when there's no room
    // above (the header's buttons).
    float x = std::clamp(tip_rect_.cx() - w / 2, 8.f, 380.f - 8 - w);
    const bool below = tip_rect_.y - h - 6 < 4;
    const float y = below ? tip_rect_.b() + 6 - 3 * (1 - a) : tip_rect_.y - h - 6 + 3 * (1 - a);
    const Rect box{x, y, w, h};
    p.fill_round(box, 6, with_alpha(rgb(0x1f2024), a));
    p.stroke_round(box, 6, white(0.12f * a), 1);
    p.text(tip_text_, {x + 8, y, tw + 2, h}, f, with_alpha(pal::ink, a));
}

void Ui::finish() {
    if (in.released) active_ = 0;
    in.pressed = in.released = false;
    in.wheel = 0;
    in.keys.clear();
    in.chars.clear();
}

float Ui::ease(uint32_t id, float target, float speed) {
    auto it = values_.find(id);
    if (it == values_.end()) { values_.emplace(id, target); return target; }
    float& v = it->second;
    if (reduced) { v = target; return v; }
    const float k = 1 - std::exp(-speed * dt);
    v += (target - v) * k;
    if (std::fabs(target - v) < 0.0015f) v = target;
    else moving_ = true;
    return v;
}

float Ui::ease_from(uint32_t id, float from, float target, float speed) {
    if (!values_.count(id)) values_.emplace(id, reduced ? target : from);
    return ease(id, target, speed);
}

bool Ui::press(uint32_t id, const Rect& r, bool enabled) {
    const bool inside = over(r);
    if (!enabled) return false;
    if (inside) cursor = Cursor::Hand;
    if (inside && in.pressed) active_ = id;
    if (active_ == id && in.released) {
        active_ = 0;
        return inside;
    }
    return false;
}

float Ui::hover(uint32_t id, const Rect& r, bool enabled) {
    return ease(id ^ 0x9e3779b9u, enabled && over(r) ? 1.f : 0.f, 22);
}

bool Ui::button(uint32_t id, const Rect& r, std::wstring_view label, Style s, bool enabled, int icon) {
    const bool hit = press(id, r, enabled);
    const float h = hover(id, r, enabled);
    const bool down = active_ == id && over(r);
    const float on = ease(id ^ 0x51u, enabled ? 1.f : 0.f, 16);
    const float radius = kRadius;
    Color text = pal::ink;
    switch (s) {
    case Style::Primary: {
        // Off, it goes quiet grey rather than a dimmed accent.
        Color fill = mix(white(0.06f), mix(accent, white(1), 0.1f * h), on);
        if (down) fill = mix(fill, rgb(0), 0.12f);
        p.fill_round(r, radius, fill);
        // a hairline of light along the top edge
        p.line(r.x + radius, r.y + 0.5f, r.r() - radius, r.y + 0.5f, white(0.18f * on), 1);
        text = mix(pal::faint, white(1), on);
        break;
    }
    case Style::Outline:
    case Style::Danger: {
        const Color edge = s == Style::Danger ? accent : pal::ink;
        p.fill_round(r, radius, white((0.035f * h + (down ? 0.03f : 0)) * on));
        p.stroke_round(r, radius, with_alpha(edge, (0.2f + 0.14f * h) * (0.5f + 0.5f * on)), 1);
        text = s == Style::Danger ? accent : with_alpha(pal::ink, 0.45f + 0.55f * on);
        break;
    }
    case Style::Quiet:
        p.fill_round(r, radius, white((0.05f * h + (down ? 0.03f : 0)) * on));
        text = mix(pal::dim, pal::ink, h);
        if (!enabled) text = pal::faint;
        break;
    }
    // The big button speaks a size up from the bars' smaller ones.
    const Font f{r.h >= 40 ? 14.f : 13.f, s == Style::Quiet ? Weight::Medium : Weight::SemiBold};
    if (icon >= 0) {
        const float tw = p.measure(label, f);
        const float total = 16 + (label.empty() ? 0 : 8 + tw);
        const float x = r.cx() - total / 2;
        p.icon((Icon)icon, x + 8, r.cy(), 16, text, 1.5f);
        if (!label.empty()) p.text(label, {x + 24, r.y, tw + 2, r.h}, f, text);
    } else {
        p.text(label, r, f, text, Align::Center);
    }
    return hit;
}

bool Ui::icon_button(uint32_t id, const Rect& r, Icon i, bool enabled, float size, Color tint, float radius) {
    const bool hit = press(id, r, enabled);
    const float h = hover(id, r, enabled);
    p.fill_round(r, radius, white(0.06f * h + (active_ == id && over(r) ? 0.04f : 0)));
    p.icon(i, r.cx(), r.cy(), size, enabled ? mix(tint, pal::ink, h) : with_alpha(tint, 0.4f), 1.4f);
    return hit;
}

bool Ui::toggle(uint32_t id, const Rect& r, bool& v) {
    // The switch sits at the right of its row; the whole row is the target,
    // and lights under the pointer to say so.
    const bool hit = press(id, r);
    if (hit) v = !v;
    const float t = ease(id ^ 0x77u, v ? 1.f : 0.f, 18);
    const float h = hover(id, r);
    p.fill_round(r.inset(2, 4), kRadius - 2, white(0.03f * h + (active_ == id && over(r) ? 0.02f : 0)));
    const Rect sw{r.r() - 10 - 34, r.cy() - 10, 34, 20};
    p.fill_round(sw, 10, mix(white(0.0f), pal::ink, t));
    p.stroke_round(sw, 10, mix(white(0.2f + 0.1f * h), pal::ink, t), 1);
    const float kx = sw.x + 10 + t * 14;
    p.fill_circle(kx, sw.cy(), 6.5f, mix(white(0.55f + 0.2f * h), pal::bg, t));
    return hit;
}

bool Ui::stepper(uint32_t id, const Rect& r, int& v, int lo, int hi, int step, std::wstring_view unit) {
    const Rect minus{r.x, r.y, 28, r.h}, plus{r.r() - 28, r.y, 28, r.h};
    bool changed = false;
    p.stroke_round(r, kRadius, pal::line_strong, 1);
    if (icon_button(id ^ 1, minus.inset(2), Icon::Minus, v > lo, 14, pal::dim, kRadius - 2)) { v = std::max(lo, v - step); changed = true; }
    if (icon_button(id ^ 2, plus.inset(2), Icon::Plus, v < hi, 14, pal::dim, kRadius - 2)) { v = std::min(hi, v + step); changed = true; }
    wchar_t buf[48];
    swprintf(buf, 48, L"%d%.*ls", v, (int)unit.size(), unit.data());
    p.text(buf, {minus.r(), r.y, plus.x - minus.r(), r.h}, {13, Weight::Medium}, pal::ink, Align::Center);
    return changed;
}

void Ui::focus(uint32_t id, bool select_all) {
    focus_ = id;
    focus_select_ = select_all;
    caret_blink_ = 0;
}

Edit Ui::field(uint32_t id, const Rect& r, std::wstring& s, std::wstring_view placeholder, size_t max, const Font& f) {
    Edit out = Edit::None;
    const bool inside = over(r);
    if (inside) cursor = Cursor::IBeam;
    const float pad = 10;
    const Rect inner{r.x + pad, r.y, r.w - 2 * pad, r.h};

    if (focus_ == id && focus_select_) {
        anchor_ = 0;
        caret_ = s.size();
        focus_select_ = false;
        field_scroll_ = 0;
    }
    if (in.pressed && inside) {
        if (focus_ != id) { focus_ = id; field_scroll_ = 0; }
        caret_ = anchor_ = p.hit_index(s, f, in.mx - inner.x + field_scroll_);
        caret_blink_ = 0;
        active_ = id;
    } else if (in.pressed && focus_ == id && !inside) {
        focus_ = 0;
        return Edit::Commit;
    }
    if (focus_ == id && active_ == id && in.down) {
        caret_ = p.hit_index(s, f, in.mx - inner.x + field_scroll_);
    }

    if (focus_ == id) {
        caret_ = std::min(caret_, s.size());
        anchor_ = std::min(anchor_, s.size());
        auto has_sel = [&] { return caret_ != anchor_; };
        auto erase_sel = [&] {
            const size_t a = std::min(caret_, anchor_), b = std::max(caret_, anchor_);
            s.erase(a, b - a);
            caret_ = anchor_ = a;
        };
        auto insert = [&](std::wstring_view t) {
            if (has_sel()) erase_sel();
            std::wstring clean;
            for (wchar_t c : t) if (c >= 32 && c != 127) clean += c;
            const size_t room = s.size() >= max ? 0 : max - s.size();
            if (clean.size() > room) clean.resize(room);
            s.insert(caret_, clean);
            caret_ += clean.size();
            anchor_ = caret_;
        };
        for (uint32_t k : in.keys) {
            caret_blink_ = 0;
            switch (k) {
            case VK_RETURN: focus_ = 0; return Edit::Commit;
            case VK_ESCAPE: focus_ = 0; return Edit::Cancel;
            case VK_BACK:
                if (has_sel()) erase_sel();
                else if (caret_ > 0) { s.erase(caret_ - 1, 1); anchor_ = --caret_; }
                out = Edit::Changed;
                break;
            case VK_DELETE:
                if (has_sel()) erase_sel();
                else if (caret_ < s.size()) s.erase(caret_, 1);
                out = Edit::Changed;
                break;
            case VK_LEFT:
                if (has_sel() && !in.shift) caret_ = anchor_ = std::min(caret_, anchor_);
                else { if (caret_ > 0) --caret_; if (!in.shift) anchor_ = caret_; }
                break;
            case VK_RIGHT:
                if (has_sel() && !in.shift) caret_ = anchor_ = std::max(caret_, anchor_);
                else { if (caret_ < s.size()) ++caret_; if (!in.shift) anchor_ = caret_; }
                break;
            case VK_HOME: caret_ = 0; if (!in.shift) anchor_ = caret_; break;
            case VK_END: caret_ = s.size(); if (!in.shift) anchor_ = caret_; break;
            case 'A': if (in.ctrl) { anchor_ = 0; caret_ = s.size(); } break;
            case 'C': case 'X':
                if (in.ctrl && has_sel() && OpenClipboard(nullptr)) {
                    const size_t a = std::min(caret_, anchor_), b = std::max(caret_, anchor_);
                    const std::wstring part = s.substr(a, b - a);
                    EmptyClipboard();
                    if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (part.size() + 1) * sizeof(wchar_t))) {
                        memcpy(GlobalLock(g), part.c_str(), (part.size() + 1) * sizeof(wchar_t));
                        GlobalUnlock(g);
                        SetClipboardData(CF_UNICODETEXT, g);
                    }
                    CloseClipboard();
                    if (k == 'X') { erase_sel(); out = Edit::Changed; }
                }
                break;
            case 'V':
                if (in.ctrl && OpenClipboard(nullptr)) {
                    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
                        if (const wchar_t* t = (const wchar_t*)GlobalLock(h)) { insert(t); GlobalUnlock(h); out = Edit::Changed; }
                    }
                    CloseClipboard();
                }
                break;
            default: break;
            }
        }
        if (!in.chars.empty()) { insert(in.chars); out = Edit::Changed; caret_blink_ = 0; }
    }

    // Draw.
    const bool f_on = focus_ == id;
    const float fo = ease(id ^ 0x33u, f_on ? 1.f : 0.f, 20);
    const float h = hover(id, r);
    p.fill_round(r, kRadius, white(0.03f + 0.015f * h));
    p.stroke_round(r, kRadius, mix(white(0.1f + 0.05f * h), white(0.38f), fo), 1);
    p.push_clip(inner);
    const float cx = p.caret_x(s, f, caret_);
    if (f_on) {
        if (cx - field_scroll_ > inner.w - 2) field_scroll_ = cx - inner.w + 2;
        if (cx - field_scroll_ < 0) field_scroll_ = cx;
    } else {
        field_scroll_ = 0;
    }
    const float tx = inner.x - field_scroll_;
    if (f_on && caret_ != anchor_) {
        const float ax = p.caret_x(s, f, anchor_);
        const float x0 = std::min(ax, cx), x1 = std::max(ax, cx);
        p.fill({tx + x0, r.cy() - f.size * 0.75f, x1 - x0, f.size * 1.5f}, white(0.2f));
    }
    if (s.empty() && !placeholder.empty()) p.text(placeholder, {inner.x, r.y, inner.w, r.h}, f, pal::faint);
    else p.text(s, {tx, r.y, std::max(inner.w, p.measure(s, f) + 4), r.h}, f, pal::ink);
    if (f_on) {
        const bool lit = std::fmod(caret_blink_, 1.06f) < 0.6f;
        if (lit) p.line(tx + cx + 0.5f, r.cy() - f.size * 0.62f, tx + cx + 0.5f, r.cy() + f.size * 0.62f, pal::ink, 1.2f);
        moving_ = true;
    }
    p.pop_clip();
    return out;
}

float Ui::scroll(uint32_t id, const Rect& view, float content) {
    Scroll& s = scrolls_[id];
    s.max = std::max(0.f, content - view.h);
    if (over(view) && in.wheel != 0) s.target -= in.wheel * 56;
    s.target = std::clamp(s.target, 0.f, s.max);
    if (reduced) s.at = s.target;
    else {
        s.at += (s.target - s.at) * (1 - std::exp(-18 * dt));
        if (std::fabs(s.target - s.at) < 0.3f) s.at = s.target;
        else moving_ = true;
    }
    s.at = std::clamp(s.at, 0.f, s.max);
    return s.at;
}

void Ui::scroll_to_end(uint32_t id) {
    Scroll& s = scrolls_[id];
    s.target = 1e9f;
}

void Ui::scrollbar(uint32_t id, const Rect& view, float content) {
    const Scroll& s = scrolls_[id];
    if (s.max <= 0) return;
    const float h = std::max(24.f, view.h * view.h / content);
    const float y = view.y + (view.h - h) * (s.at / s.max);
    const float lit = ease(id ^ 0x5cu, over(view) ? 1.f : 0.f, 10);
    p.fill_round({view.r() - 5, y + 2, 3, h - 4}, 1.5f, white(0.08f + 0.1f * lit));
}

} // namespace gk::loader
