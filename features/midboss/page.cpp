// The Mid-Boss alert's card on Interface / HUD: settings only. What it sees
// right now is on the Developer page (probes, Mid-Boss).
#include "features/midboss/settings.h"
#include "platform/chime.h"
#include "ui/ui.h"

namespace gk::midboss {
namespace {
void card() {
    ui::card("Mid-Boss");
    ui::toggle(enabled, ui::Icon::bell);
    if (ui::gear()) {
        ui::toggle(chime, ui::Icon::bullhorn);
        ui::slider(volume, ui::Icon::wave);
        if (ui::button("Play the chime", ui::Style::Secondary, "Plays it once at this volume.", ui::Icon::bullhorn))
            chime::play(volume.get() / 100.f);
        ui::end_gear();
    }
}
ui::Page p{"Interface", "HUD", "General", card, ui::Icon::display, 0, 10};
} // namespace
} // namespace gk::midboss
