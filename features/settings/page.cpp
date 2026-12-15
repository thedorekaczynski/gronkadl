// The Settings category: the menu itself, config profiles, key binds.
#include "core/build.h"
#include "core/log.h"
#include "platform/binds.h"
#include "platform/config.h"
#include "platform/notice.h"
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

    ui::card("About");
    ui::stat("Build", "%s%s%s", build::hash(), build::dirty()[0] ? "+" : "", build::dirty());
    ui::stat("Built", "%s", build::time());
    if (log::path()[0]) ui::stat("Log", "%s", log::path());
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
    ui::stat("Live config", "%s", config::status());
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

void bind_list() {
    ui::card("Key binds");
    const auto all = binds::all();
    if (all.empty()) {
        ui::note("Right-click any switch to give it a key: Hold keeps it on while the key is down, Toggle flips it on each press.");
        return;
    }
    // The switches themselves: their chips show the key; right-click edits.
    for (const binds::Bind& b : all) {
        ui::push_id(b.target->path());
        ui::toggle(*b.target);
        ui::tooltip("%s  \xC2\xB7  %s, %s\nRight-click to change.", b.target->path(), cfg::key_name(b.vk), binds::mode_name(b.mode));
        ui::pop_id();
    }
    if (ui::button("Remove all binds", ui::Style::Danger, nullptr, ui::Icon::trash)) binds::clear();
}

ui::Page p_menu{"Settings", "Menu", "General", menu, ui::Icon::sliders, 0, 0};
ui::Page p_config{"Settings", "Config", "General", profiles, ui::Icon::folder, ui::Wide, 10};
ui::Page p_binds{"Settings", "Binds", "General", bind_list, ui::Icon::keyboard, 0, 20};

} // namespace
} // namespace gk::settings
