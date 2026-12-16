// The Scripts category: the Library (what the scripts are, how many run, the
// folder) and a page per script in the folder, listed in the page column with
// its state as the icon. A script's page has the script on the left (allow,
// switch off, reload, what went wrong, what it may do) and what it declared
// (settings, panels) on the right.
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
    ui::Icon icon = ui::Icon::terminal;     // its state, in the page column
    std::unique_ptr<ui::Page> page;
    std::shared_ptr<const View> view;       // the newest
};
std::map<std::string, std::unique_ptr<ScriptPage>> g_pages;   // by file

void draw_script_page();

// Its icon in the list: its own (--@icon) while it runs, else what needs you.
ui::Icon list_icon(const View& v) {
    switch (v.state) {
    case State::Running: return v.header.icon ? (ui::Icon)v.header.icon : ui::Icon::terminal;
    case State::Off: return ui::Icon::power;
    case State::Waiting: return ui::Icon::bell;
    case State::Denied: return ui::Icon::ban;
    case State::Failed:
    case State::Stopped:
    case State::Invalid: return ui::Icon::warning;
    }
    return ui::Icon::terminal;
}

// Pages follow the views: one per script in the folder, in the folder's
// order, named as the script names itself (a name two scripts share gets the
// file added). A page's icon is fixed when it is made, so a script that
// changes state, or a script that comes or goes, has the list made again;
// the menu finds the open page again by its name.
void sync_pages() {
    std::map<std::string, int> uses;
    for (const auto& v : g_views) ++uses[v->header.name];
    struct Want { const std::shared_ptr<const View>* view; std::string name; ui::Icon icon; };
    std::vector<Want> want;
    for (const auto& v : g_views) {
        std::string name = v->header.name.empty() ? v->file : v->header.name;
        if (!v->header.name.empty() && uses[v->header.name] > 1) name += " (" + v->file + ")";
        want.push_back({&v, std::move(name), list_icon(*v)});
    }
    bool same = want.size() == g_pages.size();
    for (size_t i = 0; same && i < want.size(); ++i) {
        auto it = g_pages.find((*want[i].view)->file);
        same = it != g_pages.end() && it->second->name == want[i].name && it->second->icon == want[i].icon;
    }
    if (same) {
        for (const Want& w : want) g_pages[(*w.view)->file]->view = *w.view;
        return;
    }
    g_pages.clear();   // pages no longer wanted leave the menu here
    int order = 100;
    for (Want& w : want) {
        auto p = std::make_unique<ScriptPage>();
        p->name = std::move(w.name);
        p->icon = w.icon;
        p->view = *w.view;
        p->page = std::make_unique<ui::Page>("Scripts", p->name.c_str(), "Script", draw_script_page, p->icon, 0, order++);
        p->page->section = "Installed";
        g_pages[p->view->file] = std::move(p);
    }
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

// A row for what it printed, the lines behind its gear.
void output(const View& v) {
    if (v.output.empty()) return;
    if (v.output.size() == 1) ui::stat("Output", "1 line");
    else ui::stat("Output", "%zu lines", v.output.size());
    if (ui::gear("The last lines it printed, and its errors.")) {
        ui::heading("Output");
        const size_t from = v.output.size() > 12 ? v.output.size() - 12 : 0;
        for (size_t i = from; i < v.output.size(); ++i) ui::note("%s", v.output[i].c_str());
        ui::end_gear();
    }
}

// ---- a script's own page: the script ------------------------------------------------------------

// Its state, the switch, and what can be done about it now.
void script_card(const View& v) {
    if (!ui::card("Script", state_word(v))) return;
    if (!v.header.about.empty()) ui::note("%s", v.header.about.c_str());

    // Its own switch. The one for every script is on Library; while that is
    // off this one still says what the script does once scripts are on.
    bool on = !v.switched_off;
    if (ui::toggle("Enabled", &on, "Off: it doesn't run at all, whatever it was allowed.", ui::Icon::power))
        script::enable(v.file, on);
    if (!script::all.get()) {
        ui::callout(ui::Tone::Neutral, "Every script is switched off, this one too.");
        if (ui::buttons("Scripts", {"Switch scripts on"}, "The switch for every script, also on the Library page.") == 0)
            script::all.set(true);
    }

    switch (v.state) {
    case State::Waiting: {
        ui::callout(ui::Tone::Warn, v.changed_permissions ? "It changed and now asks for more. It won't run until you allow it."
                                                          : "It asks for what is listed under Permissions. It won't run until you allow it.");
        const int b = ui::buttons("Allow it?", {"Allow", "Deny"}, "Allow runs it with exactly these. Deny keeps it off and stops asking.");
        if (b == 0) script::approve(v.file);
        if (b == 1) script::deny(v.file);
        break;
    }
    case State::Denied:
        ui::callout(ui::Tone::Neutral, "You denied it, so it stays off. Allow it whenever you want it.");
        if (ui::buttons("Allow it?", {"Allow"}) == 0) script::approve(v.file);
        break;
    case State::Running: {
        ui::stat("Memory", "%s of 16 MB", bytes(v.memory).c_str());
        ui::stat("Time", "%.2f ms a second", v.cost_ms);
        output(v);
        const int b = v.header.permissions.empty()
                          ? ui::buttons("Actions", {"Reload"})
                          : ui::buttons("Actions", {"Reload", "Revoke"}, "Revoke takes back what you allowed: it stops and asks again.");
        if (b == 0) script::reload(v.file);
        if (b == 1) script::revoke(v.file);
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
}

// What it may do, each as the person is asked it, in full (wrapped, never
// cut); the card's tag says where they stand, and one new since the last
// approval says so.
void permissions_card(const View& v) {
    const bool asking = v.state == State::Waiting || v.state == State::Denied;
    const char* tag = v.header.permissions.empty() ? "" : v.state == State::Denied ? "Denied" : asking ? "Asked for" : "Allowed";
    if (!ui::card("Permissions", tag)) return;
    if (v.header.permissions.empty()) {
        ui::note("It asks for nothing: it can only put settings on its page here and print.");
        return;
    }
    for (const script::Permission& p : v.header.permissions) {
        const bool fresh = v.changed_permissions && std::find(v.unapproved.begin(), v.unapproved.end(), p) != v.unapproved.end();
        if (fresh) ui::callout(ui::Tone::Warn, "New: %s.", script::describe(p).c_str());
        else ui::note("%s.", script::describe(p).c_str());
    }
}

// ---- Scripts / Library ------------------------------------------------------------------------

void library() {
    int running = 0, waiting = 0, off = 0, broken = 0;
    for (const auto& v : g_views) {
        running += v->state == State::Running;
        waiting += v->state == State::Waiting;
        off += v->state == State::Off || v->state == State::Denied;
        broken += v->state == State::Failed || v->state == State::Stopped || v->state == State::Invalid;
    }
    ui::column(0);
    if (ui::card("Scripts", script::all.get() ? "" : "All off")) {
        ui::toggle(script::all, ui::Icon::power);
        ui::note("Lua scripts from the scripts folder, each on its own page in the list on the left. A script says in "
                 "its first lines what it wants to do; it runs only once you allow exactly that, in a sandbox of its "
                 "own (16 MB, no files, no programs).");
        if (g_views.empty()) {
            ui::callout(ui::Tone::Info, "No scripts yet. Put .lua files in the folder, or restore the examples.");
        } else if (!script::all.get()) {
            const int own = (int)std::count_if(g_views.begin(), g_views.end(), [](const auto& v) { return !v->switched_off; });
            ui::callout(ui::Tone::Neutral, "Every script is switched off. Switch them on and each runs as its own switch "
                        "says (%d of %zu on).", own, g_views.size());
        } else {
            ui::stat_tone("Running", running ? ui::Tone::Good : ui::Tone::Neutral, "%d", running);
            if (waiting) ui::stat_tone("Asking to run", ui::Tone::Warn, "%d", waiting);
            if (off) ui::stat("Off", "%d", off);
            if (broken) ui::stat_tone("Failed", ui::Tone::Bad, "%d", broken);
            if (waiting) ui::callout(ui::Tone::Warn, "%s", waiting == 1 ? "A script is waiting for your answer: open it from the list."
                                                                         : "Scripts are waiting for your answer: open each from the list.");
        }
        if (ui::button("Refresh", ui::Style::Secondary,
                       "Reads every script in the folder again: new files show up, removed ones go, and the ones that run restart.",
                       ui::Icon::refresh))
            script::reload_all();
    }
    ui::column(1);
    if (ui::card("Folder")) {
        const int b = ui::buttons("Files", {"Open folder", "Restore examples"},
                                  "Restore examples writes the example scripts back as they shipped, over your changes to them.");
        if (b == 0) script::open_folder();
        if (b == 1) script::restore_examples();
        ui::note("Saving a script's file reloads it. Writing your own: docs/scripting.md in the repository.");
    }
}
ui::Page p_library{"Scripts", "Library", "Scripts", library, ui::Icon::book, 0, 0};

// ---- a script's own page: what it declared -----------------------------------------------------

void declared(const View& view);

void draw_script_page() {
    const char* name = ui::page_name();
    const ScriptPage* sp = nullptr;
    for (const auto& [file, p] : g_pages)
        if (p->name == name) sp = p.get();
    if (!sp || !sp->view) return;
    const View& v = *sp->view;
    const bool has = v.box && (v.box->has_page() || !v.box->panels.empty());
    // The script on the left; what it declared beside it. With nothing
    // declared, its permissions take the right.
    ui::column(0);
    script_card(v);
    if (!has) ui::column(1);
    permissions_card(v);
    if (has) {
        ui::column(1);
        declared(v);
    }
}

// Its settings, as it laid them out (its own cards, or one "Settings" card),
// then the switches for its panels.
void declared(const View& v) {
    script::Box& box = *v.box;
    bool open = false;
    auto ensure_card = [&] {
        if (!open) ui::card("Settings");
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
                script::click(v.box, (int)i);
            break;
        case script::Widget::Setting: {
            ensure_card();
            cfg::Var& s = *w.var;
            switch (s.type()) {
            case cfg::Type::Bool: ui::toggle((cfg::Bool&)s); break;
            case cfg::Type::Float: ui::slider((cfg::Float&)s); break;
            case cfg::Type::Choice: ui::choice((cfg::Choice&)s); break;
            case cfg::Type::Color: ui::color((cfg::Color&)s); break;
            case cfg::Type::Text: ui::text((cfg::Text&)s); break;
            case cfg::Type::Key: ui::keybind((cfg::Key&)s); break;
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
