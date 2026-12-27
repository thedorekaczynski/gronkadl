// app/los.cpp - line of sight, wired in: the trace chain resolved on the
// worker once client.dll is in, a watchdog over its code, and the per-command
// begin / refresh around the features on the game's thread (game/los.h).
//
// Probes (Developer / Probes, "LOS"):
//   Chain      where the trace was found and on which proof
//   State      checking / ready / failed, and why
//   Counts     traces, clear, blocked, bad, cache hits, over budget
//   Crosshair  a ray along the view four times a second: how far, and what
//              it hit. The first-run check: look at a wall, then at the sky,
//              then at a hero.
#include "app/app.h"
#include "core/clock.h"
#include "core/log.h"
#include "game/angles.h"
#include "game/command.h"
#include "game/engine.h"
#include "game/entities.h"
#include "game/layout.h"
#include "game/los.h"
#include "game/trace.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <atomic>

namespace gk::app {
namespace {

game::trace::Chain g_chain;           // written once on the worker, before attach
std::atomic<bool> g_attached{false};
bool g_tried = false;
double g_next_watch = 0;
Probe p_chain{"LOS", "Chain"};
Probe p_state{"LOS", "State"};
Probe p_counts{"LOS", "Counts"};
Probe p_cross{"LOS", "Crosshair"};
Probe p_veils{"LOS", "Veils"};

game::trace::Hit real_trace(V3 from, V3 to, uintptr_t skip, game::los::Layer layer) {
    namespace L = game::layout;
    using game::los::Layer;
    const uint64_t mask = layer == Layer::World   ? L::kWorldMask
                          : layer == Layer::Veils ? L::kVeilMask
                          : layer == Layer::Sight ? L::kTraceMask | L::kVeilMask
                                                  : L::kTraceMask;
    return game::trace::run(g_chain, from, to, skip, mask);
}
uintptr_t real_entity(uint32_t handle) { return game::ents::from_handle(handle); }

// ---- game thread ----
game::Angles g_view{};
double g_next_probe = 0;

void begin(game::Command& c) {
    if (!g_attached.load()) return;
    const game::World& w = game::world::for_command();
    g_view = {c.pitch, c.yaw};
    game::los::begin(c.has_eye ? c.eye : w.local.eye, w.local.pawn, now());
}
GK_SUBSCRIBE(game::on_command, begin, ev::order::first);

void finish(game::Command&) {
    if (!g_attached.load()) return;
    const double t = now();
    if (t >= g_next_probe) {
        g_next_probe = t + .25;
        const game::los::Probe p = game::los::probe(game::forward(g_view), 8000);
        if (!p.ran) p_cross.set("%s", game::los::ready() ? "no answer this time" : "LOS isn't ready");
        else if (p.distance >= 7999) p_cross.set("clear for 8000 units");
        else {
            const char* what = p.entity ? game::ents::class_name(p.entity) : nullptr;
            p_cross.set("stops at %.0f units: %s", p.distance, what ? what : p.entity ? "an entity" : "nothing named");
        }
    }
    game::los::refresh(game::world::for_command(), t);
}
GK_SUBSCRIBE(game::on_command, finish, ev::order::last);

} // namespace

bool los_install() {
    if (g_attached.load()) return true;
    if (g_tried) return false;   // a full scan of client.dll: once
    const mem::Module client = game::engine::client();
    if (!client) return false;
    g_tried = true;
    g_chain = game::trace::resolve(client);
    if (!g_chain) {
        p_chain.set("not found: %s", g_chain.why);
        p_state.set("off: no trace");
        GK_WARN("[los] no engine trace: %s. Visible-only and trigger fall back to what the server sends.", g_chain.why);
        return false;
    }
    const auto rel = [&](uintptr_t a) { return (unsigned long long)(a - client.base); };
    p_chain.set("%s: caller client+0x%llX, trace client+0x%llX", game::trace::proof_name(g_chain.proof),
                rel(g_chain.site), rel(g_chain.entity));
    GK_INFO("[los] engine trace on proof %s (%s): caller client+0x%llX, manager client+0x%llX, entity trace "
            "client+0x%llX",
            game::trace::proof_name(g_chain.proof), g_chain.why, rel(g_chain.site), rel(g_chain.manager),
            rel(g_chain.entity));
    game::los::attach(&real_trace, &real_entity, game::trace::proof_name(g_chain.proof));
    g_attached = true;
    return true;
}

void los_tick(double t) {
    if (!g_attached.load()) return;
    const game::los::Status s = game::los::status();
    p_state.set("%s: %s", game::los::state_name(s.state), s.why);
    p_counts.set("%ld traces: %ld clear, %ld blocked, %ld bad; %ld cached, %ld over budget; %d last command", s.traces,
                 s.clear, s.blocked, s.bad, s.cached, s.over_budget, s.used);
    p_veils.set("%s", game::los::veils_name(s.veils));
    if (t < g_next_watch || s.state == game::los::State::Failed) return;
    g_next_watch = t + 1;
    const char* why = "";
    if (!game::trace::intact(game::engine::client(), g_chain, &why)) {
        GK_ERROR("[los] %s: LOS is off until the DLL is reloaded", why);
        game::los::detach(why);
    }
}

void los_shutdown() {
    if (g_attached.load()) game::los::detach("unloading");
}

} // namespace gk::app
