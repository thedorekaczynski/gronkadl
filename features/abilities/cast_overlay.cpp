// The optional tracking cone and cast feedback.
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
}
GK_SUBSCRIBE(ev::draw_world, draw, ev::order::last);

} // namespace
} // namespace gk::abilities
