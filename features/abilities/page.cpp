// Heroes / Assist: what every ability's aiming shares. Each ability's own
// choice is on its hero's page (hero_pages.cpp).
#include "features/abilities/settings.h"
#include "ui/ui.h"

namespace gk::abilities {
namespace {

void shared() {
    // Two columns of about the same height: the cards are placed in turn into
    // whichever column is shorter.
    ui::card("Ability assist");
    ui::toggle(assist, ui::Icon::wand);
    ui::begin_disabled(!assist);
    ui::toggle(visible_only, ui::Icon::eye);
    ui::slider(cone, ui::Icon::circle);
    ui::toggle(prediction, ui::Icon::map_pin);
    ui::end_disabled();

    ui::card("Casting");
    ui::begin_disabled(!assist);
    ui::choice(request, ui::Icon::hand);
    ui::slider(timeout, ui::Icon::hourglass);
    ui::slider(cancel, ui::Icon::ban);
    ui::end_disabled();

    ui::card("Indicators");
    ui::begin_disabled(!assist);
    ui::slider(indicator_range, ui::Icon::ruler);
    ui::end_disabled();

    ui::card("Steer camera");
    ui::begin_disabled(!assist);
    ui::slider(response, ui::Icon::wave);
    ui::slider(speed, ui::Icon::gauge);
    ui::slider(alignment, ui::Icon::ruler);
    ui::toggle(yaw_only, ui::Icon::arrow_up_right);
    ui::end_disabled();
}

ui::Page p_shared{"Heroes", "Assist", "General", shared, ui::Icon::wand, 0, 0};

} // namespace
} // namespace gk::abilities
