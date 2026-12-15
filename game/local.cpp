#include "game/local.h"
#include "game/entities.h"
#include "game/fields.h"
#include "core/clock.h"
#include "core/log.h"
#include "core/mem.h"
#include "platform/probe.h"
#include <cmath>

namespace gk::game::local {
namespace f = fields;
namespace {
State g;
Search g_search{};
int g_same = 0;
double g_next_search = 0;
Probe p_local{"Game", "Local player"};

bool is_local_controller(uintptr_t c) {
    return c && mem::rv<uint8_t>(c + f::controller::is_local) == 1 && mem::rv<uint8_t>(c + f::controller::is_hltv) == 0;
}

// One walk over every entity. Class first, flags second: a shifted flag offset
// then reads as "N controllers, 0 local" instead of hiding the controllers.
uintptr_t search() {
    Search s{};
    uintptr_t found = 0;
    ents::each([&](uintptr_t e, int) {
        ++s.slots;
        if (!ents::is_class(e, "PlayerController")) return true;
        ++s.controllers;
        if (!is_local_controller(e)) return true;
        ++s.local;
        if (!plausible_pawn(pawn_of(e))) { ++s.rejected; return true; }
        found = e;
        return false;
    });
    g_search = s;
    return found;
}
} // namespace

bool plausible_pawn(uintptr_t e) {
    if (e < 0x10000 || mem::rv<uintptr_t>(e) < 0x10000) return false;
    const int mx = mem::rv<int>(e + f::entity::max_health), hp = mem::rv<int>(e + f::entity::health);
    if (mx > 0 && mx < 50000 && hp >= 0 && hp <= mx + 1) return true;
    // A hero's own max health can be zero or base-only (the real one is in
    // PlayerDataGlobal_t), so a settled, finite, non-origin scene node counts too.
    const uintptr_t sn = mem::rv<uintptr_t>(e + f::entity::scene_node);
    if (sn < 0x10000) return false;
    const V3 o = mem::rv<V3>(sn + f::node::abs_origin);
    if (!std::isfinite(o.x) || !std::isfinite(o.y) || !std::isfinite(o.z)) return false;
    if (std::fabs(o.x) > 1e6f || std::fabs(o.y) > 1e6f || std::fabs(o.z) > 1e6f) return false;
    return std::fabs(o.x) > 1 || std::fabs(o.y) > 1 || std::fabs(o.z) > 1;
}

uintptr_t pawn_of(uintptr_t c) {
    if (c < 0x10000) return 0;
    if (const uintptr_t p = ents::from_handle(mem::rv<uint32_t>(c + f::controller::hero_pawn))) return p;
    return ents::from_handle(mem::rv<uint32_t>(c + f::controller::pawn));
}

bool tick() {
    const uintptr_t was = g.pawn;
    uintptr_t c = g.controller_handle ? ents::from_handle(g.controller_handle) : 0;
    if (c && !is_local_controller(c)) c = 0;
    if (!c && now() >= g_next_search) {
        g_next_search = now() + .25;   // a full walk is 32k slots: four a second at most
        c = search();
        g.controller_handle = c ? ents::handle_of(c) : 0;
        if (c) GK_INFO("[local] controller %p (handle %08X)", (void*)c, g.controller_handle);
    }
    g.controller = c;
    uintptr_t p = pawn_of(c);
    if (!plausible_pawn(p)) p = 0;
    g.pawn = p;
    g.pawn_handle = p ? ents::handle_of(p) : 0;
    if (p && p == was) { if (g_same < kStableTicks) ++g_same; }
    else g_same = p ? 1 : 0;
    g.stable = p && g_same >= kStableTicks;
    if (p != was) {
        if (p) p_local.set("pawn %p, controller %p", (void*)p, (void*)c);
        else p_local.set("no pawn (%d controllers, %d local, %d rejected)", g_search.controllers, g_search.local, g_search.rejected);
    }
    return p != was;
}

const State& get() { return g; }
Search last_search() { return g_search; }

void forget() {
    g = {};
    g_same = 0;
    g_next_search = 0;
    p_local.set("searching");
}

} // namespace gk::game::local
