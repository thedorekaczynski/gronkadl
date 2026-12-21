// The keybinds list: a panel on screen with every bound switch, its key, its
// mode, and whether it is on right now. Placed by dragging it while the menu
// is open. Settings live on Interface / HUD.
#include "platform/binds.h"
#include "features/abilities/bind_scope.h"
#include "features/abilities/settings.h"
#include "game/frame.h"
#include "platform/events.h"
#include "ui/hud.h"
#include <cstdio>

namespace gk::hud {

cfg::Bool keybinds{"hud.keybinds", "Keybinds list", true,
                   "A panel on screen listing your key binds and whether each is on. Drag it while the menu is open."};
cfg::Int keybinds_x{"hud.keybinds.x", "Keybinds list x", -1, {.lo = -1, .hi = 16384}, nullptr, cfg::NoBind};
cfg::Int keybinds_y{"hud.keybinds.y", "Keybinds list y", -1, {.lo = -1, .hi = 16384}, nullptr, cfg::NoBind};
cfg::Bool keybinds_active_only{"hud.keybinds.active_only", "Only binds that are on", false,
                               "Lists only the binds that are on right now, and hides the panel while none is."};
cfg::Bool keybinds_mode{"hud.keybinds.mode", "Show hold or toggle", true, "Each bind's mode, beside its key."};

namespace {
void draw(gfx::Renderer&) {
    if (!keybinds.get()) return;
    const bool active_only = keybinds_active_only.get();
    ui::PanelRow rows[binds::kMax + 1];
    char keys[binds::kMax][24];
    char labels[binds::kMax][96];
    int n = 0, bound = 0;
    const auto* world = game::frame().world;
    for (const binds::Bind& b : binds::all()) {
        if (!b.target || !b.vk || n == binds::kMax) continue;
        if (!abilities::bind_applies(b.target->path(), world && world->in_match && world->local.valid ? world->local.hero : "")) continue;
        ++bound;
        const bool on = b.target->bind_on();
        if (active_only && !on) continue;
        snprintf(keys[n], sizeof keys[n], "%s", cfg::key_name(b.vk));   // key_name's buffer is reused
        // A number's or choice's bind names the value its key sets.
        if (b.target->type() == cfg::Type::Bool) snprintf(labels[n], sizeof labels[n], "%s", b.target->label());
        else {
            char value[48];
            b.target->format_value(b.value, value, sizeof value);
            snprintf(labels[n], sizeof labels[n], "%s %s", b.target->label(), value);
        }
        rows[n] = {labels[n], keys[n],
                   keybinds_mode.get() ? (b.mode == binds::Mode::Hold ? "hold" : "toggle") : nullptr, on};
        ++n;
    }
    if (abilities::needles_status && world && world->in_match && world->local.needles_loaded())
        rows[n++] = {"Healing Needles", abilities::needles_allies ? "Allies only" : "Loaded", nullptr, true};
    // While the menu is open an empty panel still shows, to be placed.
    const char* empty = !bound ? "No binds yet. Right-click a setting to add one." : "No bind is on.";
    ui::panel("Keybinds", ui::Icon::keyboard, {rows, (size_t)n}, keybinds_x, keybinds_y, empty);
}
GK_SUBSCRIBE(ev::draw_hud, draw, 0);
} // namespace

} // namespace gk::hud
