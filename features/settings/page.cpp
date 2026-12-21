// The Settings category: the menu itself, config profiles, key binds.
#include "core/build.h"
#include "core/log.h"
#include "platform/binds.h"
#include "platform/config.h"
#include "platform/notice.h"
#include "script/host.h"
#include "ui/prefs.h"
#include "ui/ui.h"
#include <cstdio>
#include <string>
#include <vector>

namespace gk::settings {
namespace {

void menu() {
    using namespace ui::prefs;
    ui::card("Appearance");
    ui::select(accent, ui::Icon::palette);
    ui::choice(density, ui::Icon::bars);
    ui::slider(scale, ui::Icon::expand);
    ui::slider(opacity, ui::Icon::droplet);

    ui::card("Behaviour");
    ui::keybind(key, ui::Icon::keyboard);
    ui::toggle(take_input, ui::Icon::mouse);
    ui::toggle(developer, ui::Icon::code);
}

// A profile action's result, on screen: "Saved profile ranked", or why not.
void outcome(bool ok, const char* done, const char* name) {
    if (ok) notice::post(notice::Kind::Good, "%s profile %s", done, name);
    else notice::post(notice::Kind::Bad, "Couldn't %s profile %s: %s",
                      done[0] == 'L' ? "load" : done[0] == 'S' ? "save" : "delete", name, config::status());
}

char g_new_name[48]{};
std::string g_confirm;   // a delete waiting for its second click
double g_confirm_at = 0;
bool g_reset_armed = false;

void profiles() {
    ui::card("Profiles");
    const std::vector<std::string> names = config::profiles();
    if (names.empty()) ui::note("No saved profiles yet. Name one below to keep the current settings.");
    for (const std::string& n : names) {
        ui::push_id(n.c_str());
        const bool confirming = g_confirm == n;
        const int hit = ui::buttons(n.c_str(), {"Load", "Save", confirming ? "Sure?" : "Delete"});
        if (hit == 0) outcome(config::load(n.c_str()), "Loaded", n.c_str());
        if (hit == 1) outcome(config::save(n.c_str()), "Saved", n.c_str());
        if (hit == 2) {
            if (confirming) { outcome(config::remove(n.c_str()), "Deleted", n.c_str()); g_confirm.clear(); }
            else g_confirm = n;
        }
        ui::pop_id();
    }

    ui::card("New profile");
    ui::input("Name", g_new_name, sizeof g_new_name, "my-config");
    ui::begin_disabled(!g_new_name[0]);
    if (ui::button("Save current settings", ui::Style::Primary, nullptr, ui::Icon::save)) {
        outcome(config::save(g_new_name), "Saved", g_new_name);
        g_new_name[0] = 0;
    }
    ui::end_disabled();

    ui::card("Everything");
    if (ui::button("Reload the live config", ui::Style::Secondary, "Back to what is saved on disk.", ui::Icon::refresh)) config::load();
    if (ui::button(g_reset_armed ? "Click again to reset every setting" : "Reset every setting", ui::Style::Danger,
                   "Back to defaults, binds included. The live config is overwritten on the next autosave.", ui::Icon::trash)) {
        if (g_reset_armed) {
            for (cfg::Var* v = cfg::Var::first(); v; v = v->next())
                if (!(v->flags() & cfg::NoSave)) v->reset();
            binds::clear();
            g_reset_armed = false;
        } else g_reset_armed = true;
    }
    (void)g_confirm_at;
}

// Every key in use, in one place: switches with a key, the key settings, and
// the keys given to scripts' settings and buttons.
void bind_list() {
    ui::card("Settings");
    // A copy: a row that removes its bind changes the table.
    std::vector<cfg::Var*> targets;
    for (const binds::Bind& b : binds::all()) targets.push_back(b.target);
    if (targets.empty())
        ui::note("Right-click a switch, slider or choice to give it a key. A switch is on while the key is down (Hold) "
                 "or flips on each press (Toggle); a slider or choice takes the value you give the key.");
    for (cfg::Var* t : targets) {
        ui::push_id(t->path());
        ui::bind_row(*t, ui::Icon::keyboard);
        ui::pop_id();
    }
    if (!targets.empty() && ui::button("Remove every setting's key", ui::Style::Danger, nullptr, ui::Icon::trash))
        binds::clear();

    ui::card("Keys");
    for (cfg::Var* v = cfg::Var::first(); v; v = v->next())
        if (v->type() == cfg::Type::Key) ui::keybind(*static_cast<cfg::Key*>(v), ui::Icon::keyboard);

    // A card per script with a key set: its key settings and its buttons'.
    std::vector<std::shared_ptr<const script::View>> list;
    script::views(list);
    for (const auto& view : list) {
        if (!view->box) continue;
        bool any = false;
        for (const auto& w : view->box->widgets)
            any |= w->var && w->var->type() == cfg::Type::Key && static_cast<const cfg::Key&>(*w->var).get() != 0;
        if (!any) continue;
        ui::push_id(view->file.c_str());
        ui::card(view->header.name.empty() ? view->file.c_str() : view->header.name.c_str());
        for (const auto& w : view->box->widgets) {
            if (!w->var || w->var->type() != cfg::Type::Key) continue;
            auto& k = static_cast<cfg::Key&>(*w->var);
            if (k.get() != 0) ui::keybind(k, w->kind == script::Widget::Button ? ui::Icon::bolt : ui::Icon::keyboard);
        }
        ui::pop_id();
    }
}

ui::Page p_menu{"Settings", "Menu", "General", menu, ui::Icon::sliders, 0, 0};
ui::Page p_config{"Settings", "Config", "General", profiles, ui::Icon::folder, ui::Wide, 10};
ui::Page p_binds{"Settings", "Binds", "General", bind_list, ui::Icon::keyboard, 0, 20};

} // namespace
} // namespace gk::settings
