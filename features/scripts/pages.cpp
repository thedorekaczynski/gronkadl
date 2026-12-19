// The Scripts category. The Library lists every script in the folder, each
// with its switch: nothing runs until it is turned on there, and turning one
// on first lists what it asks for under its row; clicking a row shows how it
// is doing, what it was allowed and what it printed. A script that runs and
// declared settings or panels gets a page of its own in the page column,
// holding only those.
//
// Also starts and stops the script host with the program, and hands key
// presses to the scripts whose own key settings they match.
#include "features/scripts/scripts.h"
#include "platform/events.h"
#include "ui/menu.h"
#include "ui/ui.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

namespace gk::scripts {
namespace {

using script::Perm;
using script::State;
using script::View;

// ---- the views, once per frame ----------------------------------------------------------

std::vector<std::shared_ptr<const View>> g_views;
uint64_t g_views_version = ~0ull;

// In the Library, by file: the script whose permissions are listed because
// its switch was flipped on, and the one whose details are open. Empty: none.
std::string g_review, g_open;

// ---- what a permission is called ----------------------------------------------------------

struct PermLook { ui::Icon icon; const char* name; };
PermLook look_of(Perm p) {
    switch (p) {
    case Perm::NetGet: return {ui::Icon::cloud, "Web"};
    case Perm::DrawHud: return {ui::Icon::display, "Screen"};
    case Perm::Notify: return {ui::Icon::bell, "Notices"};
    case Perm::GamePlayers: return {ui::Icon::users, "Players"};
    case Perm::Store: return {ui::Icon::save, "Storage"};
    case Perm::GameWorld: return {ui::Icon::map, "World"};
    case Perm::GameAbilities: return {ui::Icon::wand, "Abilities"};
    case Perm::ChatSend: return {ui::Icon::comments, "Chat"};
    case Perm::SteamName: return {ui::Icon::users, "Steam name"};
    case Perm::GameStats: return {ui::Icon::gauge, "Stats"};
    }
    return {ui::Icon::code, "?"};
}

bool is_new(const View& v, const script::Permission& p) {
    return v.changed_permissions && std::find(v.unapproved.begin(), v.unapproved.end(), p) != v.unapproved.end();
}

// "Storage and Chat": the short names of what it asks for and wasn't given.
std::string new_names(const View& v) {
    std::vector<const char*> names;
    for (const script::Permission& p : v.unapproved) {
        const char* n = look_of(p.kind).name;
        if (std::find_if(names.begin(), names.end(), [&](const char* x) { return !strcmp(x, n); }) == names.end())
            names.push_back(n);
    }
    std::string out;
    for (size_t i = 0; i < names.size(); ++i) {
        if (i) out += i + 1 == names.size() ? " and " : ", ";
        out += names[i];
    }
    return out;
}

// ---- a page per script that is on ----------------------------------------------------------

// Held by pointer: the ui::Page keeps a pointer to `name`'s characters.
struct ScriptPage {
    std::string name;                       // the page's name in the menu
    ui::Icon icon = ui::Icon::terminal;     // its state, in the page column
    std::unique_ptr<ui::Page> page;
    std::shared_ptr<const View> view;       // the newest
};
std::map<std::string, std::unique_ptr<ScriptPage>> g_pages;   // by file

void draw_script_page();

ui::Icon own_icon(const View& v) { return v.header.icon ? (ui::Icon)v.header.icon : ui::Icon::terminal; }

// Its icon in the list: its own while it runs, else what needs you.
// Whether it has a page: running, with settings or panels of its own.
bool has_page(const View& v) {
    return v.state == State::Running && v.box && (v.box->has_page() || !v.box->panels.empty());
}

// Its name in the menu, as the script names itself (a name two scripts share
// gets the file added).
std::string page_name_of(const View& v) {
    int uses = 0;
    for (const auto& o : g_views) uses += o->header.name == v.header.name;
    std::string name = v.header.name.empty() ? v.file : v.header.name;
    if (!v.header.name.empty() && uses > 1) name += " (" + v.file + ")";
    return name;
}

// Pages follow the views: one per script that is on, in the folder's order.
// A page's icon is fixed when it is made, so a script that changes state, or
// one turned on or off, has the list made again; the menu finds the open
// page again by its name.
void sync_pages() {
    struct Want { const std::shared_ptr<const View>* view; std::string name; ui::Icon icon; };
    std::vector<Want> want;
    for (const auto& v : g_views)
        if (has_page(*v)) want.push_back({&v, page_name_of(*v), own_icon(*v)});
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
        p->page->section = "On";
        g_pages[p->view->file] = std::move(p);
    }
}

void on_frame(const ev::Frame&) {
    const uint64_t v = script::views(g_views);
    if (v == g_views_version) return;
    g_views_version = v;
    sync_pages();
    // What it asks for closes once the script went away or was turned on
    // meanwhile; its details close when it went away.
    auto find = [](const std::string& file) {
        return std::find_if(g_views.begin(), g_views.end(), [&](const auto& x) { return x->file == file; });
    };
    if (!g_review.empty()) {
        auto it = find(g_review);
        if (it == g_views.end() || ((*it)->on && (*it)->state != State::Asking)) g_review.clear();
    }
    if (!g_open.empty() && find(g_open) == g_views.end()) g_open.clear();
}
GK_SUBSCRIBE(ev::frame, on_frame, ev::order::first);

// ---- shared bits ----------------------------------------------------------------------------

// What is wrong, in a sentence, or empty.
std::string trouble_of(const View& v) {
    switch (v.state) {
    case State::Invalid: return "Can't be read: " + v.error;
    case State::Failed: return "Didn't start: " + v.error;
    case State::Stopped: return "Stopped after 3 errors. The last: " + v.error;
    case State::Asking: return "Changed, and now also asks for " + new_names(v) + ". Off until you allow it.";
    default: return {};
    }
}

// Under its row (or on its page): what turning it on allows. Allow turns it
// on; the other answer closes this, or turns off one that is on and now asks
// for more.
void ask_for(const View& v) {
    std::vector<std::string> texts;
    std::vector<ui::AskLine> lines;
    texts.reserve(v.header.permissions.size());
    for (const script::Permission& p : v.header.permissions) texts.push_back(script::describe(p));
    for (size_t i = 0; i < v.header.permissions.size(); ++i) {
        const script::Permission& p = v.header.permissions[i];
        lines.push_back({look_of(p.kind).icon, texts[i].c_str(), is_new(v, p)});
    }
    const bool asking = v.state == State::Asking;
    const int answer = ui::ask(v.file.c_str(), asking ? "It now asks to:" : "Turning it on lets it:", lines.data(),
                               (int)lines.size(), "Allow", asking ? "Turn off" : "Cancel");
    if (answer == 0) script::turn_on(v.file);
    if (answer == 1 && asking) script::turn_off(v.file);
    if (answer >= 0) g_review.clear();
}

// ---- Scripts / Library ------------------------------------------------------------------------

// Under its row when clicked: its state and cost, what it may do, what it
// printed, and Reload, Take back and its page.
void details(const View& v) {
    ui::begin_inset(v.file.c_str());
    if (v.state == State::Running)
        ui::note("Running: %.2f ms a second on the scripts' thread, %zu KB.", v.cost_ms, (size_t)(v.memory >> 10));
    // The row's line is cut to one; the whole of it here, unless its output
    // below already has it.
    const bool console = v.on || !v.output.empty();
    if ((v.state == State::Failed || v.state == State::Stopped || v.state == State::Invalid) &&
        (!console || v.output.empty()))
        ui::callout(ui::Tone::Bad, "%s", trouble_of(v).c_str());

    const bool allowed = !v.header.permissions.empty() && v.unapproved.empty();
    if (v.header.permissions.empty()) ui::note("It asks for nothing: it can only show settings and print.");
    else {
        ui::note("%s", allowed ? "Allowed to:" : "Turning it on lets it:");
        for (const script::Permission& p : v.header.permissions)
            ui::fact(look_of(p.kind).icon, "%s", script::describe(p).c_str());
    }
    if (console) ui::console(v.output.data(), (int)v.output.size(), 6);

    // The buttons that apply to it now.
    struct Cmd { ui::Action a; int what; };
    Cmd cmds[3];
    int n = 0;
    const auto page = g_pages.find(v.file);
    if (page != g_pages.end())
        cmds[n++] = {{"Settings", ui::Icon::chevron_right, "Opens its page."}, 0};
    if (v.on) cmds[n++] = {{"Reload", ui::Icon::refresh, "Reads the file again and starts it over."}, 1};
    if (allowed)
        cmds[n++] = {{"Take back", ui::Icon::lock, "Turns it off and forgets what it was allowed: turning it on asks again."}, 2};
    int hit = -1;
    switch (n) {
    case 1: hit = ui::actions({cmds[0].a}); break;
    case 2: hit = ui::actions({cmds[0].a, cmds[1].a}); break;
    case 3: hit = ui::actions({cmds[0].a, cmds[1].a, cmds[2].a}); break;
    default: break;
    }
    if (hit >= 0) {
        const int what = cmds[hit].what;
        if (what == 0) {
            const std::string where = "Scripts/" + page->second->name;
            ui::open_page(where.c_str());
        }
        if (what == 1) script::reload(v.file);
        if (what == 2) script::forget(v.file);
    }
    ui::end_inset();
}

void script_row(const View& v) {
    // What it may use, by short name ("Web, Screen"); in full in the tooltip.
    std::string side, help;
    std::vector<Perm> kinds;
    for (const script::Permission& p : v.header.permissions) {
        help += (help.empty() ? "" : "\n") + script::describe(p);
        if (std::find(kinds.begin(), kinds.end(), p.kind) != kinds.end()) continue;
        kinds.push_back(p.kind);
        side += (side.empty() ? "" : ", ") + std::string(look_of(p.kind).name);
    }

    const std::string trouble = trouble_of(v);
    ui::Item it{v.file.c_str()};
    it.icon = own_icon(v);
    it.title = v.header.name.c_str();
    it.meta = v.header.version.empty() ? nullptr : v.header.version.c_str();
    it.line = v.header.about.empty() ? nullptr : v.header.about.c_str();
    it.trouble = trouble.empty() ? nullptr : trouble.c_str();
    it.trouble_tone = v.state == State::Asking ? ui::Tone::Warn : ui::Tone::Bad;
    it.side = side.empty() ? nullptr : side.c_str();
    it.side_help = help.empty() ? nullptr : help.c_str();
    it.on = v.on && v.state != State::Asking;
    it.openable = true;
    it.open = g_open == v.file;
    it.locked = v.state == State::Invalid;
    const ui::ItemResult r = ui::item(it);

    if (r.flipped) {
        if (it.on) {
            script::turn_off(v.file);
            if (g_review == v.file) g_review.clear();
        } else if (v.header.permissions.empty()) {
            script::turn_on(v.file);
        } else {
            g_review = g_review == v.file ? std::string() : v.file;
        }
    }
    if (r.opened) g_open = g_open == v.file ? std::string() : v.file;
    // What it asks for, when turning it on is waiting on that; else its
    // details, when its row was clicked.
    if (g_review == v.file || (g_open == v.file && v.state == State::Asking)) ask_for(v);
    else if (g_open == v.file) details(v);
}

constexpr ui::Action kOpenFolder{"Open folder", ui::Icon::folder, "Opens the scripts folder."};
constexpr ui::Action kRefresh{"Refresh", ui::Icon::refresh,
                              "Reads every file again: new ones show up, removed ones go, the ones that are on restart."};
constexpr ui::Action kRestore{"Restore examples", ui::Icon::book,
                              "Writes the example scripts back as they shipped, over your changes to them."};
constexpr ui::Action kAllOff{"Turn all off", ui::Icon::power, "Turns every script off. What each was allowed is kept."};

void library() {
    // As many as show their switch on (one waiting on what it asks for doesn't).
    int on = 0;
    for (const auto& v : g_views) on += v->on && v->state != State::Asking;
    char tag[16] = "";
    if (on) snprintf(tag, sizeof tag, "%d on", on);
    if (!ui::card("Scripts", tag)) return;
    if (g_views.empty()) {
        ui::note("No scripts in the folder.");
        const int a = ui::actions({kOpenFolder, kRestore});
        if (a == 0) script::open_folder();
        if (a == 1) script::restore_examples();
        return;
    }
    for (const auto& v : g_views) script_row(*v);
    const int a = on ? ui::actions({kOpenFolder, kRefresh, kRestore, kAllOff}) : ui::actions({kOpenFolder, kRefresh, kRestore});
    if (a == 0) script::open_folder();
    if (a == 1) script::reload_all();
    if (a == 2) script::restore_examples();
    if (a == 3) script::turn_all_off();
    ui::note("A script runs only while it is on. Saving its file reloads it. Writing one: docs/scripting.md.");
}
ui::Page p_library{"Scripts", "Library", "Scripts", library, ui::Icon::book, ui::Wide, 0};

// ---- a script's own page ------------------------------------------------------------------------

void declared(const View& view, int owner = -1);

// Only what the script declared: its settings and its panels. How it is
// doing, what it may do and what it printed are under its row in the
// Library.
void draw_script_page() {
    const char* name = ui::page_name();
    const ScriptPage* sp = nullptr;
    for (const auto& [file, p] : g_pages)
        if (p->name == name) sp = p.get();
    if (!sp || !sp->view) return;
    // Its page goes with the next change to the views once it stops.
    if (has_page(*sp->view)) declared(*sp->view);
}

// Its settings, as it laid them out (its own cards, or one "Settings" card),
// then the switches for its panels.
void windows(gfx::Renderer&) {
    for (const auto& v : g_views) {
        if (!v->box || v->state != State::Running) continue;
        const auto& widgets = v->box->widgets;
        for (size_t i = 0; i < widgets.size(); ++i) {
            auto& w = *widgets[i];
            if (w.window && w.window->open)
                ui::window(*w.window, v->header.name.c_str(), w.label.c_str(), [v, i] { declared(*v, (int)i); });
        }
    }
}
GK_SUBSCRIBE(ev::draw_hud, windows, 3);

void declared(const View& v, int owner) {
    script::Box& box = *v.box;
    bool open = false;
    auto ensure_card = [&] {
        if (!open) ui::card("Settings");
        open = true;
    };
    for (size_t i = 0; i < box.widgets.size(); ++i) {
        script::Widget& w = *box.widgets[i];
        if (w.owner != owner) continue;
        ui::push_id((int)i);
        switch (w.kind) {
        case script::Widget::Window: break;
        case script::Widget::Log: {
            if (!w.viewer) break;
            ensure_card();
            ui::LogLines lines;
            {
                std::lock_guard lock(box.mu);
                lines = w.lines;
            }
            ui::log_view(*w.viewer, lines, w.text.c_str());
            break;
        }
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
            if (w.var && w.var->type() == cfg::Type::Key
                    ? ui::button(w.label.c_str(), (cfg::Key&)*w.var, ui::Style::Secondary,
                                 w.help.empty() ? nullptr : w.help.c_str())
                    : ui::button(w.label.c_str(), ui::Style::Secondary, w.help.empty() ? nullptr : w.help.c_str()))
                script::click(v.box, (int)i);
            break;
        case script::Widget::Setting: {
            ensure_card();
            if (!w.var) break;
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

    if (owner < 0 && !box.panels.empty() && ui::card("On screen")) {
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

// A key a script's own key setting is set to: the script hears it (on_key);
// a button's key runs the button. Never consumed, and only keys the person
// chose for that script.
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
