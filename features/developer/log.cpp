// Developer / Log: the newest lines of this session's log and how much the
// log has written, dropped and folded.
#include "core/log.h"
#include "ui/ui.h"

namespace gk::developer {
namespace {

ui::Tone tone_of(log::Level l) {
    switch (l) {
    case log::Level::Warn: return ui::Tone::Warn;
    case log::Level::Error: return ui::Tone::Bad;
    default: return ui::Tone::Neutral;
    }
}

void page() {
    const log::Stats s = log::stats();
    ui::card("Totals");
    ui::stat("File", "%s", log::path()[0] ? log::path() : "not open: lines stay in memory");
    if (log::path()[0]) ui::tooltip("%s", log::path());
    ui::stat("Written", "%llu %s, %.1f KiB", (unsigned long long)s.lines, s.lines == 1 ? "line" : "lines",
             (double)s.bytes / 1024.0);
    ui::stat("Folded repeats", "%llu", (unsigned long long)s.collapsed);
    ui::stat_tone("Dropped messages", s.suppressed ? ui::Tone::Warn : ui::Tone::Neutral, "%llu",
                  (unsigned long long)s.suppressed);
    if (s.suppressed) {
        ui::stat("Per-source limit", "%llu", (unsigned long long)s.site_drops);
        ui::stat("Overall limit", "%llu", (unsigned long long)s.global_drops);
        ui::stat("Queue full", "%llu", (unsigned long long)s.queue_drops);
        if (s.top_drops) ui::stat("Most limited source", "%s (%llu)", s.top_source, s.top_drops);
        if (*s.last_source) ui::stat("Last limited source", "%s", s.last_source);
    }

    static log::Line lines[40];
    const int n = log::recent(lines, 40);
    ui::card("Newest lines");
    if (!n) { ui::note("Nothing logged yet."); return; }
    for (int i = n - 1; i >= 0; --i) {
        const log::Line& l = lines[i];
        const int sec = (int)l.time;
        ui::push_id(i);
        ui::stat_tone("", tone_of(l.level), "%02d:%02d  %s", sec / 60 % 60, sec % 60, l.text);
        ui::tooltip("%s", l.text);
        ui::pop_id();
    }
}

ui::Page p{"Developer", "Log", "Recent", page, ui::Icon::terminal, ui::Wide, 20};

} // namespace
} // namespace gk::developer
