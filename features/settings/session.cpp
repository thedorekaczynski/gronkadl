// Settings / Menu: the session card. Unloading takes gronkadl out of the game
// (hooks, window procedure, threads) so a new build can go in without a
// restart. It only shows where there is something to unload: in the game,
// not in the harness.
#include "core/clock.h"
#include "platform/lifecycle.h"
#include "ui/ui.h"

namespace gk::settings {
namespace {

double g_confirm_until = 0;   // a first click asks for a second within 3 s

void session() {
    if (!lifecycle::unloadable()) return;
    ui::card("Session");
    const bool confirming = now() < g_confirm_until;
    if (ui::button(confirming ? "Click again to unload" : "Unload gronkadl", ui::Style::Danger,
                   "Takes it out of the game: hooks, window procedure, threads. The config is saved first.",
                   ui::Icon::power)) {
        if (confirming) {
            lifecycle::request_unload("the Settings page");
            g_confirm_until = 0;
        } else {
            g_confirm_until = now() + 3;
        }
    }
    if (lifecycle::unload_requested()) ui::note("Unloading...");
}

ui::Page p{"Settings", "Menu", "General", session, ui::Icon::sliders, 0, 1};

} // namespace
} // namespace gk::settings
