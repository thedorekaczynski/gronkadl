// Developer / Log: the newest lines of this session's log and how much the
// log has written, dropped and folded.
#include "core/log.h"
#include "ui/ui.h"
#include "ui/window.h"
#include "platform/events.h"
#include <cstdio>

namespace gk::developer {
namespace {

ui::Window log_window;

// Both views share one formatted snapshot, but have independent scroll and search.
ui::LogLines snapshot() {
    static uint64_t revision = 0;
    static log::Line recent[256];
    static ui::LogLines cached;
    const int n = log::recent(recent, 256, &revision);
    if (n < 0) return cached;
    auto lines = std::make_shared<std::vector<std::string>>();
    lines->reserve(n);
    for (int i = 0; i < n; ++i) {
        const auto& l = recent[i];
        const int sec = (int)l.time;
        const char* level = l.level == log::Level::Error ? "Error  " : l.level == log::Level::Warn ? "Warning  " :
                            l.level == log::Level::Debug ? "Debug  " : "";
        char line[256];
        snprintf(line, sizeof line, "%s%02d:%02d  %s", level, sec / 60 % 60, sec % 60, l.text);
        lines->emplace_back(line);
    }
    cached = lines;
    return cached;
}

void feed(ui::LogView& viewer, ui::Window* pop_out) {
    ui::card("Session messages");
    ui::log_view(viewer, snapshot(), "Nothing logged yet.", pop_out);
}

void draw_log(gfx::Renderer&) {
    log_window.pinnable = true;   // pinned, it stays up with the menu closed
    if (!log_window.open) return;
    ui::window(log_window, "Developer", "Log", [] {
        static ui::LogView viewer;
        feed(viewer, nullptr);
    });
}
GK_SUBSCRIBE(ev::draw_hud, draw_log, 3);

void page() {
    static ui::LogView viewer;
    feed(viewer, &log_window);
}

void totals() {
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
}

ui::Page p{"Developer", "Log", "Recent", page, ui::Icon::terminal, ui::Wide, 20};
ui::Page counters{"Developer", "Log", "Totals", totals, ui::Icon::terminal, ui::Wide, 21};

} // namespace
} // namespace gk::developer
