// features/aim/overlay.cpp - what aim draws over the game: the FOV circle,
// the target marker and its line, and the correction trail. Render thread,
// from the frame (game/frame.h) and what silent aim published (live.h).
//
// The circle is exact for any game FOV and resolution: its radius is where a
// direction exactly half the aim FOV off the crosshair lands through this
// frame's own matrix (game::cone_radius), not a guess from the screen width.
// Not from the pawn's eye and angles: a third-person camera doesn't share
// them, and the worker's snapshot trails them, so the circle would swell
// while turning.
#include "core/clock.h"
#include "features/aim/live.h"
#include "features/aim/settings.h"
#include "features/combat/circle.h"
#include "game/frame.h"
#include "gfx/renderer.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <cmath>

namespace gk::aim {
namespace {

constexpr float kRad = 3.14159265f / 180.f;
constexpr double kTrailLife = .6;   // seconds a correction stroke stays
Probe p_circle{"Aim", "Circle"};

void draw(gfx::Renderer& r) {
    if (!enabled) return;
    const game::Frame& f = game::frame();
    if (!f.view || !f.world->in_match) return;
    const Point mid{f.screen.w * .5f, f.screen.h * .5f};

    if (show_fov && now() >= combat::circle_claimed_until.load(std::memory_order_relaxed)) {
        const float radius = game::cone_radius(f.matrix, f.screen, fov.get() * .5f);
        const float focal = game::focal_px(f.matrix, f.screen);
        if (focal > 0)
            p_circle.set("%.0f px for %.1f\xC2\xB0 (the camera: %.0f\xC2\xB0 across, focal %.0f px)", radius, fov.get(),
                         2 * std::atan(f.screen.w * .5f / focal) / kRad, focal);
        if (radius > 1 && radius < f.screen.w * 2) r.circle(mid, radius, fov_color.get(), 1.5f);
    }

    const Live& L = live.acquire();
    const double t = now();
    if (t - L.time > .5) return;   // nothing from the game's thread lately

    if ((show_target || show_line) && L.has_point) {
        Point p;
        if (game::to_screen(f, L.point, p)) {
            const Color c = L.locked ? correction_color.get() : rgb(0xffffff, .7f);
            if (show_line) r.line(mid, p, alpha(c, .6f), 1.f);
            if (show_target) {
                r.circle(p, 5, alpha(rgb(0x000000), .5f), 3.f);
                r.circle(p, 5, c, 1.5f);
            }
        }
    }

    if (show_correction) {
        // The focal length in pixels: a direction d degrees off lands
        // tan(d) * focal from the crosshair.
        const float focal = game::focal_px(f.matrix, f.screen);
        if (focal > 0) {
            for (const Live::Stroke& s : L.trail) {
                const double age = t - s.time;
                if (s.time <= 0 || age < 0 || age > kTrailLife || std::fabs(s.yaw) > 80 || std::fabs(s.pitch) > 80)
                    continue;
                // Yaw grows to the left, pitch downward.
                const Point end{mid.x - std::tan(s.yaw * kRad) * focal, mid.y + std::tan(s.pitch * kRad) * focal};
                r.line(mid, end, alpha(correction_color.get(), (float)(1 - age / kTrailLife)), 2.f);
            }
        }
    }
}
GK_SUBSCRIBE(ev::draw_world, draw, ev::order::last);   // over ESP

} // namespace
} // namespace gk::aim
