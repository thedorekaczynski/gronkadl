// features/abilities/cast_overlay.cpp - what the cast assist draws: the
// ability's cone around the crosshair while its cast waits or goes out, and
// the prediction marker (where to aim the cast, joined to
// where they are now). Render thread, from the frame and cast_live.
#include "core/clock.h"
#include "features/abilities/cast_live.h"
#include "features/abilities/settings.h"
#include "game/frame.h"
#include "gfx/renderer.h"
#include "platform/events.h"
#include "ui/theme.h"
#include <cmath>
#include <cstdio>

namespace gk::abilities {
namespace {

void draw(gfx::Renderer& r) {
    const game::Frame& f = game::frame();
    if (!f.view || !f.world->in_match) return;
    const CastLive& L = cast_live.acquire();
    if (now() - L.time > .12) return;
    const Point mid{f.screen.w * .5f, f.screen.h * .5f};
    if (*L.feedback) {
        const float width = r.text_width(L.feedback, ui::F_Small);
        const Point at{std::round(mid.x - width * .5f), mid.y + 42};
        r.text(at + Point{1, 1}, L.feedback, rgb(0x000000, .8f), ui::F_Small);
        r.text(at, L.feedback, rgb(0xffb44a), ui::F_Small);
    }
    if (!L.open) return;
    if (L.circle) {
        const float radius = game::cone_radius(f.matrix, f.screen, L.cone);
        if (radius > 1 && radius < f.screen.w * 2) r.circle(mid, radius, L.color, 1.5f);
    }
    if (L.prediction && L.has_point) {
        Point meet, now_at;
        const bool m = game::to_screen(f, L.point, meet);
        if (m && L.led && game::to_screen(f, L.target_point, now_at)) r.line(now_at, meet, rgb(0xffffff, .45f), 1.f);
        if (m) {
            // Sure hits only: green while the hit is sure, amber with the
            // way out while it isn't.
            const Color ring = !L.sure_on ? rgb(0x7fd4ff) : L.sure ? rgb(0x5ad68c) : rgb(0xffb44a);
            r.circle(meet, 6, alpha(rgb(0x000000), .5f), 3.f);
            r.circle(meet, 6, ring, 1.5f);
            if (L.sure_on) {
                char text[64];
                if (L.sure) snprintf(text, sizeof text, "sure");
                else snprintf(text, sizeof text, "%s", L.miss && *L.miss ? L.miss : "not sure");
                const float w = r.text_width(text, ui::F_Small);
                const Point at{std::round(meet.x - w * .5f), std::round(meet.y + 10)};
                r.text(at + Point{1, 1}, text, rgb(0x000000, .7f), ui::F_Small);
                r.text(at, text, ring, ui::F_Small);
            }
        }
    }
}
GK_SUBSCRIBE(ev::draw_world, draw, ev::order::last);

} // namespace
} // namespace gk::abilities
