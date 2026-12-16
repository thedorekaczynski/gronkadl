// ui/profile.h - what the menu costs to build: the whole menu each frame it
// is open, each page and each card on it, timed where the layout opens and
// closes them (the controls' drawing included). Shown on Developer / Menu;
// the harness prints it after visiting every page.
//
// The menu's thread only (the render thread, or the harness's).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gk::ui::profile {

struct Row {
    std::string page;        // "Combat / Aim / General"
    std::string card;        // empty: the page as a whole
    double avg_us = 0;       // a recent average, microseconds
    double max_us = 0;       // the worst since the last reset
    uint64_t frames = 0;     // frames it was built in
};

struct Total {
    double avg_us = 0, max_us = 0;
    uint64_t frames = 0;
};

// Every page and card built since the last reset, slowest first.
std::vector<Row> rows();
// The whole menu.
Total menu();
void reset();

// ---- the layout's and the shell's hooks ----
void begin_menu();
void end_menu();
void begin_page(const char* category, const char* page, const char* tab);
void end_page();
void begin_card(const char* title);
void end_card();

} // namespace gk::ui::profile
