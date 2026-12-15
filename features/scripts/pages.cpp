// The Scripts category: the Library (every script in the folder: approve,
// switch off, reload, see what it may do and what went wrong) and one page
// per script that declares settings or panels, built from what it declared.
//
// Also starts and stops the script host with the program, and hands key
// presses to the scripts whose own key settings they match.
#include "features/scripts/scripts.h"
#include "platform/events.h"
#include "ui/menu.h"
#include "ui/ui.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <string>

namespace gk::scripts {
namespace {

using script::State;
using script::View;

// ---- the views, once per frame ----------------------------------------------------------

std::vector<std::shared_ptr<const View>> g_views;
uint64_t g_views_version = ~0ull;

// ---- a page per script -------------------------------------------------------------------

// Held by pointer: the ui::Page keeps a pointer to `name`'s characters.
struct ScriptPage {
    std::string name;                       // the page's name in the menu
    std::unique_ptr<ui::Page> page;
    std::shared_ptr<const View> view;       // the newest
};
std::map<std::string, std::unique_ptr<ScriptPage>> g_pages;   // by file

void draw_script_page();

// Pages follow the views: made when a script that has something to show
// loads, gone when it unloads. Names are the scripts' own; a name two
// scripts share gets the file added.
void sync_pages() {
    std::map<std::string, int> uses;
    for (const auto& v : g_views)
        if (v->box && (v->box->has_page() || !v->box->panels.empty())) ++uses[v->header.name];
    std::map<std::string, std::unique_ptr<ScriptPage>> next;
    for (const auto& v : g_views) {
        if (!v->box || !(v->box->has_page() || !v->box->panels.empty())) continue;
        const std::string name = uses[v->header.name] > 1 ? v->header.name + " (" + v->file + ")" : v->header.name;
        auto it = g_pages.find(v->file);
        if (it != g_pages.end() && it->second->name == name) {
            it->second->view = v;
            next[v->file] = std::move(it->second);
            continue;
        }
        auto p = std::make_unique<ScriptPage>();
        p->name = name;
        p->view = v;
        next[v->file] = std::move(p);
    }
    g_pages.clear();   // pages no longer wanted leave the menu here
    for (auto& [file, p] : next)
        if (!p->page)
            p->page = std::make_unique<ui::Page>("Scripts", p->name.c_str(), "Settings", draw_script_page, ui::Icon::terminal, 0, 100);
    g_pages = std::move(next);
}

void on_frame(const ev::Frame&) {
    const uint64_t v = script::views(g_views);
    if (v == g_views_version) return;
    g_views_version = v;
    sync_pages();
}
GK_SUBSCRIBE(ev::frame, on_frame, ev::order::first);

// ---- shared bits ----------------------------------------------------------------------------

const char* state_word(const View& v) {
    switch (v.state) {
    case State::Off: return "Off";
    case State::Invalid: return "Can't read";
    case State::Waiting: return "Needs approval";
    case State::Denied: return "Denied";
    case State::Running: return "Running";
    case State::Failed: return "Failed";
    case State::Stopped: return "Stopped";
    }
    return "";
}

std::string bytes(size_t n) {
    char buf[32];
    if (n >= (1u << 20)) snprintf(buf, sizeof buf, "%.1f MB", n / 1048576.0);
    else snprintf(buf, sizeof buf, "%zu KB", (n + 1023) / 1024);
    return buf;
}

ui::Icon perm_icon(script::Perm p) {
    switch (p) {
    case script::Perm::NetGet: return ui::Icon::cloud;
    case script::Perm::DrawHud: return ui::Icon::display;
    case script::Perm::Notify: return ui::Icon::bell;
    case script::Perm::GamePlayers: return ui::Icon::users;
    case script::Perm::Store: return ui::Icon::save;
    case script::Perm::GameWorld: return ui::Icon::radar;
    }
    return ui::Icon::circle;
}

void output(const View& v) {
    if (v.output.empty()) return;
    if (ui::gear("Its output: the last lines it printed, and its errors.")) {
        ui::heading("Output");
        const size_t from = v.output.size() > 12 ? v.output.size() - 12 : 0;
        for (size_t i = from; i < v.output.size(); ++i) ui::note("%s", v.output[i].c_str());
        ui::end_gear();
    }
}

// ---- Scripts / Library ------------------------------------------------------------------------

void script_card(const View& v) {
    const std::string tag = state_word(v);
    if (!ui::card(v.header.name.c_str(), tag.c_str())) return;
    ui::push_id(v.file.c_str());
    if (!v.header.about.empty()) ui::note("%s", v.header.about.c_str());

    bool on = v.state != State::Off;
    if (ui::toggle("Enabled", &on, "Off: it doesn't run at all, whatever it was allowed.", ui::Icon::power))
        script::enable(v.file, on);

    switch (v.state) {
    case State::Waiting:
    case State::Denied: {
        if (v.state == State::Waiting)
            ui::callout(ui::Tone::Warn, v.changed_permissions ? "It changed and now asks for more. It won't run until you allow it."
                                                              : "It asks to do the following. It won't run until you allow it.");
        else
            ui::callout(ui::Tone::Neutral, "You denied it, so it stays off. Allow it whenever you want it.");
        for (const script::Permission& p : v.header.permissions) {
            const bool fresh = std::find(v.unapproved.begin(), v.unapproved.end(), p) != v.unapproved.end();
            ui::stat_tone(script::describe(p).c_str(), fresh && v.changed_permissions ? ui::Tone::Warn : ui::Tone::Neutral,
                          "%s", fresh && v.changed_permissions ? "new" : "");
        }
        const int b = v.state == State::Waiting ? ui::buttons("Allow it?", {"Allow", "Deny"}, "Allow runs it with exactly these. Deny keeps it off and stops asking.")
                                                : ui::buttons("Allow it?", {"Allow"});
        if (b == 0) script::approve(v.file);
        if (b == 1) script::deny(v.file);
        break;
    }
    case State::Running: {
        ui::stat("Status", "Running: %s of 16 MB, %.2f ms a second", bytes(v.memory).c_str(), v.cost_ms);
        output(v);
        for (const script::Permission& p : v.header.permissions) ui::stat(script::describe(p).c_str(), "Allowed");
        std::vector<const char*> names;
        const bool page = v.box && (v.box->has_page() || !v.box->panels.empty());
        if (page) names.push_back("Open its page");
        names.push_back("Reload");
        if (!v.header.permissions.empty()) names.push_back("Revoke");
        int b = -1;
        if (names.size() == 3) b = ui::buttons("Actions", {names[0], names[1], names[2]}, "Revoke takes back what you allowed: it stops and asks again.");
        else if (names.size() == 2) b = ui::buttons("Actions", {names[0], names[1]});
        else b = ui::buttons("Actions", {names[0]});
        if (b >= 0) {
            const std::string what = names[(size_t)b];
            if (what == "Open its page") {
                for (const auto& [file, p] : g_pages)
                    if (file == v.file) ui::open_page(("Scripts/" + p->name + "/Settings").c_str());
            } else if (what == "Reload") script::reload(v.file);
            else if (what == "Revoke") script::revoke(v.file);
        }
        break;
    }
    case State::Failed:
    case State::Stopped:
    case State::Invalid:
        ui::callout(ui::Tone::Bad, "%s%s", v.state == State::Stopped ? "Stopped after 3 errors. The last: " : "",
                    v.error.c_str());
        output(v);
        if (ui::button("Reload", ui::Style::Secondary, "Reads the file again and starts it.", ui::Icon::refresh))
            script::reload(v.file);
        break;
    case State::Off: break;
    }

    char file[160];
    snprintf(file, sizeof file, "%s%s%s%s", v.file.c_str(), v.header.version.empty() ? "" : " · v",
             v.header.version.c_str(), v.example ? " · example" : "");
    ui::stat("File", "%s", file);
    ui::pop_id();
}

void library() {
    int running = 0, waiting = 0;
    for (const auto& v : g_views) {
        running += v->state == State::Running;
        waiting += v->state == State::Waiting;
    }
    char tag[64];
    snprintf(tag, sizeof tag, waiting ? "%d running · %d waiting" : "%d running", running, waiting);
    if (ui::card("Scripts", tag)) {
        ui::note("Lua scripts from the scripts folder. Each says in its first lines what it wants to do; "
                 "it runs only once you allow exactly that, in a sandbox of its own (16 MB, no files, "
                 "no programs). A script that declares settings gets its own page here, under Scripts.");
        if (g_views.empty()) ui::callout(ui::Tone::Info, "No scripts yet. Put .lua files in the folder below, or restore the examples.");
    }
    for (const auto& v : g_views) script_card(*v);

    if (ui::card("Folder")) {
        ui::stat("Scripts", "%s", script::folder().c_str());
        const int b = ui::buttons("Files", {"Open folder", "Restore examples"},
                                  "Restore examples writes the example scripts back as they shipped, over your changes to them.");
        if (b == 0) script::open_folder();
        if (b == 1) script::restore_examples();
        ui::note("Saving a script's file reloads it. Writing your own: docs/scripting.md in the repository.");
    }
}
ui::Page p_library{"Scripts", "Library", "Scripts", library, ui::Icon::book, ui::Wide, 0};

// ---- a script's own page ------------------------------------------------------------------------

void draw_script_page() {
    const char* name = ui::page_name();
    const ScriptPage* sp = nullptr;
    for (const auto& [file, p] : g_pages)
        if (p->name == name) sp = p.get();
    if (!sp || !sp->view || !sp->view->box) return;
    const std::shared_ptr<const View> view = sp->view;
    script::Box& box = *view->box;

    bool open = false;
    auto ensure_card = [&] {
        if (!open) ui::card(view->header.name.c_str());
        open = true;
    };
    for (size_t i = 0; i < box.widgets.size(); ++i) {
        script::Widget& w = *box.widgets[i];
        ui::push_id((int)i);
        switch (w.kind) {
        case script::Widget::Card:
            ui::card(w.text.c_str());
            open = true;
            break;
        case script::Widget::Note:
            ensure_card();
            ui::note("%s", w.text.c_str());
            break;
        case script::Widget::Stat: {
            ensure_card();
            std::string text;
            {
                std::lock_guard lk(box.mu);
                text = i < box.stats.size() ? box.stats[i] : w.text;
            }
            ui::stat(w.label.c_str(), "%s", text.c_str());
            if (!w.help.empty()) ui::tooltip("%s", w.help.c_str());
            break;
        }
        case script::Widget::Button:
            ensure_card();
            if (ui::button(w.label.c_str(), ui::Style::Secondary, w.help.empty() ? nullptr : w.help.c_str()))
                script::click(view->box, (int)i);
            break;
        case script::Widget::Setting: {
            ensure_card();
            cfg::Var& v = *w.var;
            switch (v.type()) {
            case cfg::Type::Bool: ui::toggle((cfg::Bool&)v); break;
            case cfg::Type::Float: ui::slider((cfg::Float&)v); break;
            case cfg::Type::Choice: ui::choice((cfg::Choice&)v); break;
            case cfg::Type::Color: ui::color((cfg::Color&)v); break;
            case cfg::Type::Text: ui::text((cfg::Text&)v); break;
            case cfg::Type::Key: ui::keybind((cfg::Key&)v); break;
            default: break;
            }
            break;
        }
        }
        ui::pop_id();
    }

    if (!box.panels.empty() && ui::card("On screen")) {
        for (size_t i = 0; i < box.panels.size(); ++i) {
            ui::push_id((int)i + 1000);
            ui::toggle(*box.panels[i]->shown, (ui::Icon)box.panels[i]->icon);
            ui::pop_id();
        }
        ui::note("With the menu open, drag a panel by any part to move it%s.",
                 std::any_of(box.panels.begin(), box.panels.end(), [](const auto& p) { return p->resizable && !p->list; })
                     ? ", and its bottom right corner to resize it"
                     : "");
        if (ui::button("Reset positions and sizes", ui::Style::Secondary, nullptr, ui::Icon::refresh))
            for (auto& p : box.panels) {
                p->x->reset();
                p->y->reset();
                p->w->reset();
                p->h->reset();
            }
    }

    if (ui::card("Script", state_word(*view))) {
        if (!view->header.about.empty()) ui::note("%s", view->header.about.c_str());
        ui::stat("Running", "%s of 16 MB, %.2f ms a second", bytes(view->memory).c_str(), view->cost_ms);
        output(*view);
        const int b = ui::buttons("Actions", {"Reload", "Library"});
        if (b == 0) script::reload(view->file);
        if (b == 1) ui::open_page("Scripts/Library/Scripts");
    }
}

// ---- the host with the program -------------------------------------------------------------------

void start() { script::start(); }
void stop() { script::stop(); }
GK_SUBSCRIBE(ev::startup, start, ev::order::last);
GK_SUBSCRIBE(ev::shutdown, stop, ev::order::first);

// A key a script's own key setting is set to: the script hears it (on_key).
// Never consumed, and only keys the person chose for that script.
bool on_key(int vk, bool down) {
    if (!down || !vk) return false;
    std::vector<std::shared_ptr<const View>> list;
    script::views(list);
    for (const auto& v : list) {
        if (!v->box) continue;
        for (size_t i = 0; i < v->box->widgets.size(); ++i) {
            const script::Widget& w = *v->box->widgets[i];
            if (w.var && w.var->type() == cfg::Type::Key && ((const cfg::Key&)*w.var).get() == vk)
                script::press(v->box, (int)i);
        }
    }
    return false;
}
GK_SUBSCRIBE(ev::key, on_key, 0);

} // namespace

const std::vector<std::shared_ptr<const View>>& shown_views() { return g_views; }

} // namespace gk::scripts
