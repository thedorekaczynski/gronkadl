// Active reload's card on Combat / Trigger, after the trigger's: settings
// only. What it did with the last reload is on the Developer page (probes,
// Reload).
#include "features/reload/settings.h"
#include "ui/ui.h"

namespace gk::reload {
namespace {
void card() {
    ui::card("Reload");
    ui::toggle(active, ui::Icon::refresh);
    ui::slider(offset_ms, ui::Icon::stopwatch);
}
ui::Page p{"Combat", "Trigger", "General", card, ui::Icon::bolt, 0, 25};
} // namespace
} // namespace gk::reload
