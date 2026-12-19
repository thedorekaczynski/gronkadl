#include "features/esp/layout.h"
#include <algorithm>
#include <cmath>

namespace gk::esp::layout {

namespace {

// The elements on `side` that are on, nearest first (order, then element).
int on_side(const Item (&items)[kElements], int side, int skip, int (&out)[kElements]) {
    int n = 0;
    for (int e = 0; e < kElements; ++e)
        if (items[e].on && items[e].side == side && e != skip) out[n++] = e;
    std::stable_sort(out, out + n, [&](int a, int b) { return items[a].order < items[b].order; });
    return n;
}

Rect rounded(Rect r) { return {std::round(r.x), std::round(r.y), std::round(r.w), std::round(r.h)}; }

} // namespace

const char* name(int element) {
    switch (element) {
    case Health: return "Health bar";
    case HeroName: return "Hero name";
    case PlayerName: return "Player name";
    case Portrait: return "Portrait";
    case Abilities: return "Abilities";
    case HealthNumber: return "Health number";
    case Unspent: return "Unspent souls";
    case Distance: return "Distance";
    case Parry: return "Parry cooldown";
    case Status: return "Invulnerable, invisible";
    }
    return "?";
}

Placed place(Rect box, const Item (&items)[kElements], float gap) {
    Placed out;
    gap = std::max(0.f, gap);
    for (int side = Left; side <= Bottom; ++side) {
        int list[kElements];
        const int n = on_side(items, side, -1, list);
        const bool vertical = side == Left || side == Right;
        float off = gap;                  // outwards from the box's edge
        float lane_w = 0, lane_y = 0;     // the open shared lane (left and right)
        for (int k = 0; k < n; ++k) {
            const int e = list[k];
            const Item& it = items[e];
            Rect r;
            if (!vertical) {
                const Size s = it.across;
                r = {box.center().x - s.w * .5f, side == Top ? box.y - off - s.h : box.b() + off, s.w, s.h};
                off += s.h + gap;
            } else {
                const Size s = it.along;
                if (it.bar) {
                    if (lane_w > 0) { off += lane_w + gap; lane_w = lane_y = 0; }
                    r = {side == Left ? box.x - off - s.w : box.r() + off, box.y + (box.h - s.h) * .5f, s.w, s.h};
                    off += s.w + gap;
                } else {
                    r = {side == Left ? box.x - off - s.w : box.r() + off, box.y + lane_y, s.w, s.h};
                    lane_y += s.h + gap;
                    lane_w = std::max(lane_w, s.w);
                }
            }
            out.rect[e] = rounded(r);
            out.shown[e] = true;
            out.vertical[e] = vertical;
        }
    }
    return out;
}

int side_at(Rect box, Point p, int previous) {
    const float past[4] = {box.x - p.x, p.x - box.r(), box.y - p.y, p.y - box.b()};
    int best = -1;
    float most = 0;
    for (int s = 0; s < 4; ++s)
        if (past[s] > most || (past[s] == most && past[s] > 0 && s == previous)) { most = past[s]; best = s; }
    return best < 0 ? previous : best;
}

int order_at(const Placed& placed, const Item (&items)[kElements], int dragged, int side, Point p) {
    int list[kElements];
    const int n = on_side(items, side, dragged, list);
    for (int k = 0; k < n; ++k) {
        const int c = list[k];
        if (!placed.shown[c]) continue;
        const Rect r = placed.rect[c];
        const Point m = r.center();
        bool before = false;
        switch (side) {
        case Top: before = p.y > m.y; break;      // nearer the box: lower
        case Bottom: before = p.y < m.y; break;
        case Left:
        case Right: {
            const bool in_lane = p.x >= r.x && p.x <= r.r();
            if (in_lane && !items[c].bar) before = p.y < m.y;
            else before = side == Left ? p.x > m.x : p.x < m.x;
            break;
        }
        }
        if (before) return k;
    }
    return n;
}

void move(Item (&items)[kElements], int element, int side, int order) {
    if (element < 0 || element >= kElements || side < Left || side > Bottom) return;
    const int from = items[element].side;
    int list[kElements];
    const int n = on_side(items, side, element, list);
    order = std::clamp(order, 0, n);
    int k = 0;
    for (int i = 0; i <= n; ++i) {
        if (i == order) items[element].order = k++;
        if (i < n) items[list[i]].order = k++;
    }
    items[element].side = side;
    if (from != side) {   // close the gap it left
        const int m = on_side(items, from, element, list);
        for (int i = 0; i < m; ++i) items[list[i]].order = i;
    }
}

} // namespace gk::esp::layout
