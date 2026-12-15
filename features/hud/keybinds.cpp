// The keybinds list: a panel on screen with every bound switch, its key, its
// mode, and whether it is on right now. Placed by dragging it while the menu
// is open. Settings live on Interface / HUD.
#include "platform/binds.h"
#include "platform/events.h"
#include "ui/hud.h"
#include <cstdio>

namespace gk::hud {

cfg::Bool keybinds{"hud.keybinds", "Keybinds list", true,
                   "A panel on screen listing your key binds and whether each is on. Drag it while the menu is open."};
cfg::Int keybinds_x{"hud.keybinds.x", "Keybinds list x", -1, {.lo = -1, .hi = 16384}, nullptr, cfg::NoBind};
cfg::Int keybinds_y{"hud.keybinds.y", "Keybinds list y", -1, {.lo = -1, .hi = 16384}, nullptr, cfg::NoBind};

namespace {
void draw(gfx::Renderer&) {
    if (!keybinds.get()) return;
    ui::PanelRow rows[binds::kMax];
    char keys[binds::kMax][24];
    int n = 0;
    for (const binds::Bind& b : binds::all()) {
        if (!b.target || !b.vk || n == binds::kMax) continue;
        snprintf(keys[n], sizeof keys[n], "%s", cfg::key_name(b.vk));   // key_name's buffer is reused
        rows[n] = {b.target->label(), keys[n], b.mode == binds::Mode::Hold ? "hold" : "toggle", b.target->get()};
        ++n;
    }
    ui::panel("Keybinds", ui::Icon::keyboard, {rows, (size_t)n}, keybinds_x, keybinds_y,
              "No binds yet. Right-click a switch to add one.");
}
GK_SUBSCRIBE(ev::draw_hud, draw, 0);
} // namespace

} // namespace gk::hud
