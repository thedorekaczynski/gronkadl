// The Combat / Parry page and its settings ("parry.*").
#include "platform/settings.h"
#include "ui/ui.h"

namespace gk::parry {

cfg::Bool enabled{"parry.enabled", "Auto parry", false,
                  "Parries melee that will connect: the server's chosen contact, or heavy, air and slide hits about to land. Not charges."};
cfg::Bool puddle_punch{"parry.puddle_punch", "Cover Puddle Punch", true,
                       "Viscous's punch is timed off its own state; only punches whose volume holds you."};

namespace {
void page() {
    ui::card("Parry");
    ui::toggle(enabled, ui::Icon::shield);
    ui::begin_disabled(!enabled);
    ui::toggle(puddle_punch, ui::Icon::fist);
    ui::end_disabled();
}
ui::Page p{"Combat", "Parry", "General", page, ui::Icon::shield, 0, 30};
} // namespace
} // namespace gk::parry
