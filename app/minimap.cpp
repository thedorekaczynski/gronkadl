// app/minimap.cpp - the game's minimap update, on the game's main thread.
//
// The update (game/minimap.h finds it) copies every team's map rows into the
// minimap's icons. The detour reads the rows into a Pass, lets features edit
// them (game::minimap::on_update), runs the game's update on the edited
// rows, and puts every edit back right after, even when the game's code
// throws. While nothing wants the minimap, it only passes the call on.
#include "app/app.h"
#include "app/hooks.h"
#include "core/clock.h"
#include "core/log.h"
#include "game/engine.h"
#include "game/fields.h"
#include "game/minimap.h"
#include "game/schema.h"
#include "platform/probe.h"
#include <atomic>

namespace gk::app {
namespace {
namespace mm = game::minimap;

using UpdateFn = uintptr_t(__fastcall*)(void*);

UpdateFn o_update = nullptr;
std::atomic<bool> g_installed{false};
bool g_tried = false;
Probe p_hook{"Minimap", "Update"};
Probe p_counts{"Minimap", "Counts"};

// The game's main thread only.
mm::Pass g_pass;
thread_local bool g_inside = false;
long g_calls = 0, g_passes = 0, g_edits = 0, g_restored = 0;
double g_next_probe = 0;

// The game's update, with the rows put back however it leaves. No objects
// here: __try can't share a function with one.
uintptr_t run(void* panel, mm::Pass* pass) {
    __try { return o_update(panel); }
    __finally { pass->restore(); }
}

uintptr_t __fastcall update_hook(void* panel) {
    hooks::InFlight in;
    ++g_calls;
    if (g_inside || !mm::wanted() || mm::on_update.subscribers().empty()) return o_update(panel);
    g_inside = true;
    uintptr_t result = 0;
    if (g_pass.begin()) {
        ++g_passes;
        mm::on_update.emit(g_pass);
        g_edits += g_pass.edits();
        result = run(panel, &g_pass);
        g_restored += g_pass.restored();
    } else {
        result = o_update(panel);
    }
    const double t = now();
    if (t >= g_next_probe) {
        g_next_probe = t + .25;
        p_counts.set("%ld updates, %ld read, %ld edits, %ld put back; %d rows now%s", g_calls, g_passes, g_edits,
                     g_restored, (int)g_pass.rows().size(), g_pass.truncated() ? " (more not read)" : "");
    }
    g_inside = false;
    return result;
}

} // namespace

bool minimap_install() {
    if (g_installed.load()) return true;
    if (g_tried) return false;   // a scan of client.dll: once
    const mem::Module client = game::engine::client();
    if (!client) return false;
    // The check reads the schema's m_vecFOWEntities: wait for its verdict.
    if (game::schema::summary().status == game::schema::Status::NotYet) return false;
    g_tried = true;
    const mm::Found f = mm::locate(client, game::fields::team::fow.get());
    if (!f) {
        p_hook.set("not hooked: %s", f.why);
        GK_WARN("[minimap] no minimap update: %s", f.why);
        return false;
    }
    if (!hooks::create((void*)f.update, (void*)&update_hook, (void**)&o_update, "minimap update")) {
        p_hook.set("not hooked: MinHook refused (the log has why)");
        return false;
    }
    g_installed = true;
    p_hook.set("%s", f.why);
    GK_INFO("[minimap] hooked the minimap update at %s", f.why);
    return true;
}

bool minimap_installed() { return g_installed.load(); }

} // namespace gk::app
