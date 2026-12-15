// Notifications on screen: "Config saved", "Aim hit an error and was switched
// off". Anything can post one (platform/notice.h); this draws them.
#include "platform/events.h"
#include "ui/hud.h"

namespace gk::hud {

cfg::Bool notices{"hud.notices", "Notifications", true,
                  "Short messages on screen, like a saved config or a feature that was switched off after an error."};
cfg::Float notice_time{"hud.notices.time", "Show for", 4.f, {.lo = 2, .hi = 10, .fmt = "%.1f s", .step = .5f},
                       "How long each one stays. Problems stay twice as long."};
cfg::Int notices_x{"hud.notices.x", "Notifications x", -1, {.lo = -1, .hi = 16384}, nullptr, cfg::NoBind};
cfg::Int notices_y{"hud.notices.y", "Notifications y", -1, {.lo = -1, .hi = 16384}, nullptr, cfg::NoBind};

namespace {
void draw(gfx::Renderer&) {
    if (notices.get()) ui::notices(notices_x, notices_y, notice_time.get());
}
GK_SUBSCRIBE(ev::draw_hud, draw, 10);
} // namespace

} // namespace gk::hud
