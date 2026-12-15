// Developer / Events: every subscriber on the bus, how long it last took
// and at its worst, and whether a fault switched it off. A switched-off
// subscriber can be given another chance from here.
#include "game/command.h"
#include "platform/events.h"
#include "ui/ui.h"
#include <cstdio>
#include <cstring>

namespace gk::developer {
namespace {

// Events time their subscribers; gates (ev::key) don't.
template <class S>
void timing(const S& s, const char* label) {
    if constexpr (requires { s.last_ms; }) ui::stat(label, "%.3f ms, peak %.3f", s.last_ms, s.peak_ms);
    else ui::stat(label, "on");
}

// "hud/keybinds: draw": the file says whose it is, the name which function.
void label_of(const char* where, const char* name, char* out, size_t n) {
    const char* file = where ? where : "";
    for (const char* c = file; *c; ++c)
        if (*c == '/' || *c == '\\') {
            if (!strncmp(c + 1, "features", 8) || !strncmp(c + 1, "app", 3) || !strncmp(c + 1, "game", 4) ||
                !strncmp(c + 1, "ui", 2))
                file = c + 1;
        }
    if (!strncmp(file, "features", 8) && (file[8] == '/' || file[8] == '\\')) file += 9;
    const char* dot = strrchr(file, '.');
    const int len = dot ? (int)(dot - file) : (int)strlen(file);
    snprintf(out, n, "%.*s: %s", len, file, name && name[0] ? name : "(unnamed)");
    for (char* c = out; *c; ++c) if (*c == '\\') *c = '/';
}

template <class E>
void event_card(E& e) {
    const auto subs = e.subscribers();
    if (!ui::card(e.name())) return;
    if (subs.empty()) { ui::note("No subscribers."); return; }
    int failed = 0;
    for (int i = 0; i < (int)subs.size(); ++i) {
        const auto& s = subs[i];
        char label[96];
        label_of(s.where, s.name, label, sizeof label);
        ui::push_id(i);
        if (s.failed) {
            ++failed;
            ui::stat_tone(label, ui::Tone::Bad, "off: exception 0x%08lX", s.fault);
        } else {
            timing(s, label);
        }
        if (s.where && s.where[0]) ui::tooltip("%s\norder %d", s.where, s.order);
        ui::pop_id();
    }
    if (failed && ui::button("Switch them back on", ui::Style::Secondary,
                             "They were switched off after a fault. If the fault comes back, so does the switch-off.",
                             ui::Icon::refresh))
        e.reset_failed();
}

void worker() {
    event_card(ev::startup);
    event_card(ev::session_reset);
    event_card(ev::tick);
    event_card(ev::shutdown);
}

void render() {
    event_card(ev::frame);
    event_card(ev::draw_world);
    event_card(ev::draw_hud);
    event_card(ev::key);
}

// CreateMove's thread: what edits the outgoing command.
void game_thread() { event_card(game::on_command); }

ui::Page p_worker{"Developer", "Events", "Worker", worker, ui::Icon::bolt, ui::Wide, 10};
ui::Page p_render{"Developer", "Events", "Render", render, ui::Icon::bolt, ui::Wide, 11};
ui::Page p_game{"Developer", "Events", "Commands", game_thread, ui::Icon::bolt, ui::Wide, 12};

} // namespace
} // namespace gk::developer
