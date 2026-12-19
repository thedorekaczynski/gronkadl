// Developer / Menu: what the menu costs to build (ui/profile.h), the whole of
// it and each page and card, so the slow ones are found. A page counts only
// once it has been opened; its cards are its pieces.
#include "ui/profile.h"
#include "ui/ui.h"
#include <cstdio>

namespace gk::developer {
namespace {

ui::Tone tone_of(double us) {
    return us >= 2000 ? ui::Tone::Bad : us >= 500 ? ui::Tone::Warn : ui::Tone::Neutral;
}

void page() {
    const ui::profile::Total t = ui::profile::menu();
    ui::card("The menu");
    ui::stat_tone("Each frame", tone_of(t.avg_us), "%.2f ms", t.avg_us / 1000);
    ui::tooltip("Building the menu on the render thread: every row's layout and drawing, before the GPU draws it.");
    ui::stat("Worst frame", "%.2f ms", t.max_us / 1000);
    ui::stat("Frames", "%llu", (unsigned long long)t.frames);
    if (ui::button("Reset", ui::Style::Secondary, "Start the averages and the worst again.", ui::Icon::refresh))
        ui::profile::reset();

    const std::vector<ui::profile::Row> rows = ui::profile::rows();
    ui::card("Pages");
    int shown = 0;
    for (const ui::profile::Row& r : rows) {
        if (!r.card.empty()) continue;
        ui::push_id(r.page.c_str());
        ui::stat_tone(r.page.c_str(), tone_of(r.avg_us), "%.2f ms, worst %.2f", r.avg_us / 1000, r.max_us / 1000);
        ui::pop_id();
        ++shown;
    }
    if (!shown) ui::note("Open a page and it shows here.");

    ui::card("Slowest cards");
    shown = 0;
    for (const ui::profile::Row& r : rows) {
        if (r.card.empty()) continue;
        if (shown == 15) break;
        char label[200];
        snprintf(label, sizeof label, "%s: %s", r.page.c_str(), r.card.c_str());
        ui::push_id(label);
        ui::stat_tone(label, tone_of(r.avg_us), "%.2f ms, worst %.2f", r.avg_us / 1000, r.max_us / 1000);
        ui::pop_id();
        ++shown;
    }
    if (!shown) ui::note("Open a page and its cards show here.");
}

void calls() {
    const auto& d = ui::profile::draws();
    ui::card("Draw calls last frame");
    ui::stat("Total", "%zu", d.total);
    ui::stat("World", "%zu", d.world);
    ui::stat("HUD", "%zu", d.hud);
    ui::stat("Main menu", "%zu", d.menu);
    ui::stat("Popovers, tips and cursor", "%zu", d.overlays);
    ui::card("Floating windows");
    if (d.windows.empty()) ui::note("No floating windows were drawn.");
    for (size_t i = 0; i < d.windows.size(); ++i) {
        ui::push_id((int)i);
        ui::stat(d.windows[i].name.c_str(), "%zu", d.windows[i].calls);
        ui::pop_id();
    }
}

ui::Page counts{"Developer", "Menu", "Draw calls", calls, ui::Icon::stopwatch, ui::Wide, 31};
ui::Page p{"Developer", "Menu", "Cost", page, ui::Icon::stopwatch, ui::Wide, 30};

} // namespace
} // namespace gk::developer
