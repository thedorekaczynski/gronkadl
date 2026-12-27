// The Combat / Parry page.
#include "features/parry/settings.h"
#include "ui/ui.h"

namespace gk::parry {
namespace {
void page() {
    ui::card("Parry");
    ui::toggle(enabled, ui::Icon::shield);
    ui::begin_disabled(!enabled);
    ui::toggle(light_melee, ui::Icon::bolt);
    ui::toggle(puddle_punch, ui::Icon::fist);
    ui::toggle(spells, ui::Icon::shield_check);
    ui::end_disabled();
}
ui::Page p{"Combat", "Parry", "General", page, ui::Icon::shield, 0, 30};
} // namespace
} // namespace gk::parry
