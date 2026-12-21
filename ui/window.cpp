#include "ui/window.h"
#include "ui/internal.h"
#include "ui/menu.h"
#include "ui/profile.h"
#include <algorithm>
#include <mutex>

namespace gk::ui {
using namespace detail;
namespace {
struct Pending {
    Window* state;
    std::string owner, title;
    std::function<void()> draw;
};
std::vector<Pending> pending;
// Input can query the last complete frame while a new one is being drawn.
std::mutex coverage_mu;
std::vector<Rect> covered;
uint64_t order = 0;

bool caption_button(const char* name, Rect r, Icon glyph, bool on = false) {
    const auto id = id_of(name);
    const Press p = behave(id, r);
    record(id, r, 'w', name, false);
    if (p.hovered) {
        R().rect(r, C().raised, M().radius);
        g.cursor = 2;
    }
    icon(r.center(), glyph, on ? C().accent : p.hovered ? C().text : C().muted, F_IconSmall);
    return p.clicked;
}

void draw_one(Pending& item, int layer) {
    auto& w = *item.state;
    auto& r = R();
    r.set_layer(layer);
    r.set_channel(gfx::Channel::Front);
    g.lay.clip = {0, 0, r.width(), r.height()};
    const float head = M().header_h, pad = M().col_gap;
    // With the menu closed only a pinned window is here: no caption
    // buttons, no grip, nothing takes the mouse.
    const bool live = menu_visible();
    const float buttons = !live ? 0.f : w.pinnable ? 3.f : 2.f;
    Rect& b = w.bounds;
    const Rect handle{b.x, b.y, b.w - std::max(buttons, 1.f) * head, head};
    const auto id = id_of("move");
    const Press drag = behave(id, handle);
    record(id, handle, 'w', "Move window", false);
    if (drag.pressed) w.grab = In().press_at - Point{b.x, b.y};
    if (drag.held) {
        const Point pos = In().mouse - w.grab;
        b.x = std::clamp(pos.x, 0.f, std::max(0.f, r.width() - b.w));
        b.y = std::clamp(pos.y, 0.f, std::max(0.f, r.height() - b.h));
        g.cursor = 7;
    }
    if (!w.minimized) {
        const Rect grip{b.r() - 16, b.b() - 16, 16, 16};
        const Press resize = behave(id_of("resize"), grip);
        record(id_of("resize"), grip, 'w', "Resize window", false);
        if (resize.pressed) w.resize_from = {b.w, b.h};
        if (resize.hovered || resize.held) g.cursor = 5;
        if (resize.held) {
            const Point size = w.resize_from + (In().mouse - In().press_at);
            const float right = r.width() - b.x, bottom = r.height() - b.y;
            w.preferred = {std::clamp(size.x, std::min(300.f, right), right),
                           std::clamp(size.y, std::min(180.f, bottom), bottom)};
            b.w = w.preferred.x;
            b.h = w.preferred.y;
        }
    }
    r.set_channel(gfx::Channel::Back);
    r.shadow(b, M().radius_window, 24, alpha(C().shadow, .65f), {0, 8});
    r.rect(b, alpha(C().window, .5f + .5f * window_opacity()), M().radius_window);
    r.rect(b, C().overlay_border, M().radius_window, 1);
    r.set_channel(gfx::Channel::Front);
    float x = b.x + M().card_pad_x;
    const float right = b.r() - buttons * head - M().card_pad_x;
    const float y = b.y + (head - font_h(F_Label)) * .5f;
    if (!w.minimized && !item.owner.empty()) {
        const float width = std::min(tw(item.owner.c_str(), F_Label), (right - x) * .38f);
        r.text_fit({x, y}, item.owner, C().muted, F_Label, width);
        icon({x + width + 12, b.y + head * .5f}, Icon::chevron_right, C().faint, F_IconSmall);
        x += width + 24;
    }
    r.text_fit({x, y}, item.title, C().text, F_Label, std::max(0.f, right - x));
    if (!live) {
        if (w.minimized) return;
    } else {
        if (w.pinnable && caption_button(w.pinned ? "Unpin" : "Pin", inset({b.r() - 3 * head, b.y, head, head}, 4),
                                         Icon::pin, w.pinned))
            w.pinned = !w.pinned;
        const bool fold = caption_button(w.minimized ? "Restore" : "Minimize",
            inset({b.r() - 2 * head, b.y, head, head}, 4), w.minimized ? Icon::expand : Icon::minus);
        if (caption_button("Close", inset({b.r() - head, b.y, head, head}, 4), Icon::close)) {
            w.show(false);
            w.scroll = 0;
            return;
        }
        if (fold || drag.double_click) {
            w.minimized = !w.minimized;
            return;
        }
        if (w.minimized) return;
        for (float size : {5.f, 9.f})
            r.line({b.r() - 4 - size, b.b() - 4}, {b.r() - 4, b.b() - 4 - size}, C().faint, 1);
    }
    const Rect area{b.x + pad, b.y + head, b.w - 2 * pad, b.h - head - pad - 6};
    if (area.empty()) return;
    if (w.overflow > 0 && mouse_in(area) && In().wheel && !any_popover()) {
        w.scroll = std::clamp(w.scroll - In().wheel * M().row_h * 2, 0.f, w.overflow);
        In().wheel = 0;
    }
    g.lay.clip = area;
    r.push_clip(area);
    const float top = area.y - w.scroll;
    g.content_top = top;
    begin_columns(area.x, area.w, top, 1, 0);
    item.draw();
    end_card();
    r.pop_clip();
    w.overflow = std::max(0.f, columns_bottom() - M().card_gap - top - area.h);
    w.scroll = std::min(w.scroll, w.overflow);
    if (w.overflow > 0) {
        const float h = area.h * area.h / (area.h + w.overflow);
        r.rect({area.r() + 2, area.y + (area.h - h) * w.scroll / w.overflow, 2, h}, C().muted, 1);
    }
}
} // namespace

void window(Window& state, const char* owner, const char* title, std::function<void()> body) {
    if (!state.open || (!menu_visible() && !state.pinned)) return;
    if (state.raise.exchange(false)) {
        state.order = ++order;
        state.minimized = false;
    }
    pending.push_back({&state, owner, title, std::move(body)});
}

bool window_covers(Point p) {
    std::lock_guard lock(coverage_mu);
    return menu_visible() && std::any_of(covered.begin(), covered.end(), [p](Rect r) { return r.contains(p); });
}

void draw_windows() {
    const bool live = menu_visible();
    if (pending.empty()) {
        std::lock_guard lock(coverage_mu);
        covered.clear();
        return;
    }
    std::vector<Rect> next;
    auto above = [](const Pending& a, const Pending& b) { return a.state->order < b.state->order; };
    std::stable_sort(pending.begin(), pending.end(), above);
    constexpr size_t capacity = kLayerPopover - kLayerMenu - 1;
    if (pending.size() > capacity) {
        const auto first = pending.end() - capacity;
        for (auto i = pending.begin(); i != first; ++i) i->state->show(false);
        pending.erase(pending.begin(), first);
    }
    const Rect menu = menu_rect();
    for (auto& item : pending) {
        auto& w = *item.state;
        Rect& b = w.bounds;
        const bool fresh = b.empty();
        b.w = std::min(R().width(), w.minimized ? 240.f : w.preferred.x);
        b.h = std::min(R().height(), w.minimized ? M().header_h : w.preferred.y);
        if (fresh) {
            const float shift = float((w.order - 1) % 5) * M().row_h;
            b.x = menu.r() + M().card_gap + b.w <= R().width() ? menu.r() + M().card_gap : menu.center().x - b.w * .5f;
            b.y = menu.y + shift;
        }
        b.x = std::clamp(b.x, 0.f, R().width() - b.w);
        b.y = std::clamp(b.y, 0.f, R().height() - b.h);
    }
    Window* hit = nullptr;
    for (auto& item : pending) if (live && item.state->bounds.contains(In().mouse)) hit = item.state;
    if (hit && In().pressed && !any_popover()) {
        hit->order = ++order;
        std::stable_sort(pending.begin(), pending.end(), above);
    }
    int layer = kLayerMenu;
    for (auto& item : pending) {
        auto& w = *item.state;
        if (++layer >= kLayerPopover) break;
        g.pointer_blocked = hit != &w;
        const auto key = reinterpret_cast<uintptr_t>(&w);
        push_id((int)key);
        push_id((int)(key >> 32));
        profile::window_layer(layer, item.owner, item.title);
        profile::begin_page("Window", item.owner.c_str(), item.title.c_str());
        draw_one(item, layer);
        profile::end_page();
        pop_id();
        pop_id();
        if (w.open && live) next.push_back(w.bounds);
    }
    g.pointer_blocked = false;
    g.lay.clip = {0, 0, R().width(), R().height()};
    R().set_layer(kLayerMenu);
    pending.clear();
    std::lock_guard lock(coverage_mu);
    covered.swap(next);
}

namespace {
void layout_log(LogView& state, const LogLines& lines, float width, float lh) {
    const auto& c = C();
    if (state.source == lines && state.width == width && state.font == font_generation() &&
        state.line_height == lh && state.scale == R().scale() && state.ink == c.label) return;
    auto& rows = state.rows;
    rows.clear();
    state.source = lines;
    state.width = width;
    state.font = font_generation();
    state.line_height = lh;
    state.scale = R().scale();
    state.ink = c.label;
    state.height = 0;
    if (!lines) return;
    rows.reserve(lines->size());
    float y = 0;
    bool anchored = false;
    std::string newest;
    // Preserve the top entry when new messages arrive while reading older ones.
    for (auto it = state.source->rbegin(); it != state.source->rend(); ++it) {
        if (state.filter[0] && !icontains(it->c_str(), state.filter)) continue;
        if (rows.empty()) newest = *it;
        if (!anchored && state.offset > 0 && *it == state.newest) {
            state.offset += y;
            anchored = true;
        }
        std::string_view rest = *it;
        const Color ink = rest.starts_with("Error") ? c.bad : rest.starts_with("Warning") ? c.warn : c.label;
        bool first = true;
        do {
            const auto newline = rest.find('\n');
            auto part = rest.substr(0, newline);
            if (R().text_width(part, F_Small) > width) {
                const auto fit = R().text_fit_count(part, F_Small, std::max(1.f, width - 8));
                if (fit) {
                    const auto space = part.rfind(' ', fit);
                    part = part.substr(0, space != part.npos && space > fit / 2 ? space : fit);
                }
            }
            rows.push_back({part, y, first && newline != rest.npos && !it->starts_with("Error") && !it->starts_with("Warning") ? c.muted : ink, first});
            y += lh;
            rest.remove_prefix(part.size());
            if (!rest.empty() && (rest.front() == '\n' || rest.front() == ' ')) rest.remove_prefix(1);
            first = false;
        } while (!rest.empty());
        y += 4;
    }
    state.newest = std::move(newest);
    state.height = y;
}
} // namespace

void log_view(LogView& state, const LogLines& lines, const char* empty, Window* pop_out) {
    const auto& c = C();
    const auto& m = M();
    const float lh = font_h(F_Small) + 3;
    // Reserve the page's bottom padding so only the feed scrolls. The
    // available height must not depend on the enclosing scroll position.
    const float pad = R().layer() == kLayerMenu ? m.content_pad : 0.f;
    const float height = g.lay.clip.h - (g.lay.y - g.content_top) - m.card_pad_bottom - 6 - pad;
    const Rect box = canvas(std::max(5 * lh, std::min(height, R().height() * .8f)));
    if (box.empty()) return;
    const float right = pop_out ? m.ctrl_h + 6 : 0;
    const Rect search{box.x, box.y, box.w - right, m.ctrl_h};
    const auto sid = id_of("Log filter");
    record(sid, search, 'x', "Filter", false);
    if (field(sid, search, state.filter, sizeof state.filter, F_Small, "Filter entries").changed) {
        state.offset = 0;
        state.width = -1;
    }
    if (pop_out && caption_button("Pop out", {search.r() + 6, box.y, m.ctrl_h, m.ctrl_h}, Icon::arrow_up_right))
        pop_out->show();

    const float available = box.b() - search.b() - 6;
    const Rect view{box.x, search.b() + 6, box.w, std::floor(available / (lh + 4)) * (lh + 4)};
    const float width = view.w - 14;
    layout_log(state, lines, width, lh);
    const auto& rows = state.rows;
    const float y = state.height;
    const float limit = std::max(0.f, y - view.h);
    if (mouse_in(view) && In().wheel && !any_popover()) {
        state.offset -= In().wheel * 3 * lh;
        In().wheel = 0;
    }
    state.offset = std::clamp(state.offset, 0.f, limit);
    if (limit > 0) {
        const Rect track{view.r() - 10, view.y, 10, view.h};
        const float thumb = std::min(track.h - 1, std::max(m.ctrl_h, track.h * track.h / y));
        const float travel = track.h - thumb;
        const float top = track.y + state.offset * travel / limit;
        const auto id = id_of("Log scroll");
        const Press p = behave(id, track);
        if (p.pressed) {
            const float at = In().press_at.y - top;
            state.grab = at >= 0 && at <= thumb ? at : thumb * .5f;
        }
        if (p.held || p.pressed)
            state.offset = std::clamp((In().mouse.y - track.y - state.grab) / travel, 0.f, 1.f) * limit;
        const Rect bar{track.x + 3, track.y + state.offset * travel / limit, 4, thumb};
        record(id, bar, 'w', "Log scroll", false);
        R().rect({bar.x, track.y, bar.w, track.h}, c.raised, 2);
        R().rect(bar, p.hovered || p.held ? c.label : c.faint, 2);
    }
    R().push_clip(intersect(view, g.lay.clip));
    if (rows.empty()) text({view.x, view.y + 4}, state.filter[0] ? "No matching entries." : empty, c.muted, F_Small);
    auto it = std::lower_bound(rows.begin(), rows.end(), std::round(state.offset) - lh,
                               [](const LogView::Row& row, float start) { return row.top < start; });
    for (; it != rows.end(); ++it) {
        const auto& row = *it;
        const float top = view.y + row.top - std::round(state.offset);
        if (top >= view.b()) break;
        if (row.first && row.top > 0) R().rect({view.x, top - 1, width, 1}, alpha(c.border, .5f));
        if (row.first && row.text.size() > 7 && row.text[2] == ':' && row.text.substr(5, 2) == "  ") {
            R().text({view.x, top + 2}, row.text.substr(0, 5), c.muted, F_Small);
            R().text({view.x + 40, top + 2}, row.text.substr(7), row.ink, F_Small);
        } else {
            R().text({view.x, top + 2}, row.text, row.ink, F_Small);
        }
    }
    R().pop_clip();
}
} // namespace gk::ui
