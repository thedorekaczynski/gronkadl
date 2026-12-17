// The spectator list: a panel on screen naming everyone whose spectator
// camera is on you (dead teammates, spectators, the GOTV relay), first or
// third person; never a living player who can see you (game/players.h says
// how that is read). Hidden while nobody is; a new watcher makes it pulse. Placed by dragging it while the menu is open; its
// switch is on Interface / HUD.
#include "game/kit.h"
#include "game/players.h"
#include "platform/events.h"
#include "platform/notice.h"
#include "ui/hud.h"
#include <algorithm>
#include <cmath>

namespace gk::hud {

cfg::Bool spectators{"hud.spectators", "Spectator list", true,
                     "A panel on screen naming whoever is spectating you: dead teammates, spectators and GOTV, "
                     "while their camera is on you. Hidden while nobody is. Drag it while the menu is open."};
cfg::Int spectators_x{"hud.spectators.x", "Spectator list x", -1, {.lo = -1, .hi = 16384}, nullptr, cfg::NoBind};
cfg::Int spectators_y{"hud.spectators.y", "Spectator list y", -1, {.lo = -1, .hi = 16384}, nullptr, cfg::NoBind};
cfg::Bool spectators_always{"hud.spectators.always", "Show while nobody is", false,
                            "Keeps the panel on screen with \"Nobody is watching you\" instead of hiding it."};
cfg::Bool spectators_what{"hud.spectators.what", "Show what they are", true,
                          "Beside each name: a dead teammate's hero, \"spectator\" or GOTV."};
cfg::Bool spectators_teammates{"hud.spectators.teammates", "Dead teammates", true,
                               "Lists teammates whose death camera is on you."};
cfg::Bool spectators_pulse{"hud.spectators.pulse", "Flash on a new watcher", true,
                           "The panel's edge lights up for a moment when someone starts watching."};
cfg::Bool spectators_notify{"hud.spectators.notify", "Notify on a new watcher", false,
                            "A notification with their name when someone starts watching you."};

namespace {
constexpr double kPulseFor = 2.5;   // seconds a new watcher lights the panel

// Render thread.
uint32_t g_seen[game::players::kMax];   // the watchers of the last snapshot, by controller
int g_nseen = 0;
double g_arrived = -1e9;

void draw(gfx::Renderer&) {
    if (!spectators.get()) return;
    const game::players::Snapshot& s = game::players::acquire();
    ui::PanelRow rows[game::players::kMax];
    int n = 0;
    uint32_t now_seen[game::players::kMax];
    int nnow = 0;
    for (int i = 0; i < s.count; ++i) {
        const game::players::Player& p = s.player[i];
        if (!p.watching_you) continue;
        // A watcher with a hero and not the relay is a dead teammate.
        if (!spectators_teammates.get() && p.hero && !p.relay) continue;
        now_seen[nnow++] = p.controller;
        const char* name = p.name[0] ? p.name : "Someone";
        if (std::find(g_seen, g_seen + g_nseen, p.controller) == g_seen + g_nseen) {
            g_arrived = ui::time();
            if (spectators_notify.get()) notice::post(notice::Kind::Info, "%s is watching you.", name);
        }
        // A dead teammate shows their hero; the relay is the broadcast.
        const char* what = p.relay ? "GOTV" : p.hero ? p.hero->name : "spectator";
        rows[n++] = {name, spectators_what.get() ? what : "", nullptr, true};
    }
    std::copy(now_seen, now_seen + nnow, g_seen);
    g_nseen = nnow;

    // A beat that fades out: bright on arrival, three soft pulses after.
    const double since = ui::time() - g_arrived;
    float pulse = 0;
    if (n && since < kPulseFor && spectators_pulse.get()) {
        const float fade = 1 - (float)(since / kPulseFor);
        pulse = fade * (.55f + .45f * std::cos((float)since * 7.5f));
    }
    ui::PanelLook look;
    look.empty = "Nobody is watching you.";
    look.home_y = .58f;
    look.pulse = pulse;
    // Shown while nobody is: one faint row in place of the panel's empty text.
    const ui::PanelRow nobody{"Nobody is watching you.", "", nullptr, false};
    if (!n && spectators_always.get()) {
        ui::panel("Spectators", ui::Icon::eye, {&nobody, 1}, spectators_x, spectators_y, look);
        return;
    }
    ui::panel(n ? "Watching you" : "Spectators", ui::Icon::eye, {rows, (size_t)n}, spectators_x, spectators_y, look);
}
GK_SUBSCRIBE(ev::draw_hud, draw, 1);
} // namespace

} // namespace gk::hud
