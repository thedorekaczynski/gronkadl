// app/screen_fx.cpp - two updates on the game's main thread that draw enemy
// effects over your view (game/screen_fx.h finds them and says what each
// does).
//
// The whiteout panel's update runs with SCREEN_WHITEOUT cleared on your hero
// and set back right after, even when the game's code throws. Before the
// post-process controller's update, Eternal Night's Blinded entries for your
// hero end. While neither is wanted, both detours only pass the call on.
#include "app/app.h"
#include "app/hooks.h"
#include "core/clock.h"
#include "core/log.h"
#include "game/engine.h"
#include "game/schema.h"
#include "game/screen_fx.h"
#include "platform/probe.h"
#include <atomic>

namespace gk::app {
namespace {
namespace fx = game::screen_fx;

using UpdateFn = uintptr_t(__fastcall*)(void*);

UpdateFn o_panel = nullptr, o_post = nullptr;
std::atomic<bool> g_panel{false}, g_post{false};
bool g_tried = false;
fx::Controller g_controller;   // set before the hook goes in, read only after
Probe p_panel{"Screen effects", "Whiteout panel"};
Probe p_post{"Screen effects", "Post-process"};

// The game's update, with the state put back however it leaves. No objects
// here: __try can't share a function with one.
uintptr_t run_panel(void* panel, const fx::Masked* m) {
    __try { return o_panel(panel); }
    __finally { fx::restore(*m); }
}

uintptr_t __fastcall panel_hook(void* panel) {
    hooks::InFlight in;
    if (!fx::wants_whiteout()) {
        fx::count_panel(false);
        return o_panel(panel);
    }
    const fx::Masked m = fx::hide_whiteout();
    fx::count_panel(m.active());
    if (!m.active()) return o_panel(panel);
    return run_panel(panel, &m);
}

uintptr_t __fastcall post_hook(void* controller) {
    hooks::InFlight in;
    fx::count_post_process(fx::wants_darkness() ? fx::before_post_process((uintptr_t)controller, g_controller) : 0);
    return o_post(controller);
}

} // namespace

bool screen_fx_install() {
    if (g_panel.load() && g_post.load()) return true;
    if (g_tried) return false;   // a scan of client.dll: once
    const mem::Module client = game::engine::client();
    if (!client) return false;
    // Both read fields through the schema: wait for its verdict.
    if (game::schema::summary().status == game::schema::Status::NotYet) return false;
    g_tried = true;
    const fx::Panel panel = fx::locate_whiteout(client);
    if (!panel) {
        p_panel.set("not hooked: %s", panel.why);
        GK_WARN("[screen] no whiteout panel update: %s", panel.why);
    } else if (!hooks::create((void*)panel.update, (void*)&panel_hook, (void**)&o_panel, "whiteout panel update")) {
        p_panel.set("not hooked: MinHook refused (the log has why)");
    } else {
        g_panel = true;
        p_panel.set("%s", panel.why);
        GK_INFO("[screen] hooked the whiteout panel's update at %s", panel.why);
    }
    const fx::Controller c = fx::locate_post_process(client);
    if (!c) {
        p_post.set("not hooked: %s", c.why);
        GK_WARN("[screen] no post-process update: %s", c.why);
    } else {
        g_controller = c;
        if (!hooks::create((void*)c.update, (void*)&post_hook, (void**)&o_post, "post-process update")) {
            p_post.set("not hooked: MinHook refused (the log has why)");
        } else {
            g_post = true;
            p_post.set("%s", c.why);
            GK_INFO("[screen] hooked the post-process controller's update at %s", c.why);
        }
    }
    fx::set_hooked(g_panel.load(), g_post.load());
    return g_panel.load() && g_post.load();
}

bool screen_fx_tried() { return g_tried; }

} // namespace gk::app
