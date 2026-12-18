#include "game/rules.h"
#include "core/clock.h"
#include "core/log.h"
#include "core/mem.h"
#include "game/entities.h"
#include "game/fields.h"
#include <atomic>
#include <cstring>

namespace gk::game::rules {
namespace {

std::atomic<uint32_t> g_proxy{0};
std::atomic<double> g_next_walk{0};

bool is_proxy(uintptr_t e) {
    const char* name = e ? ents::class_name(e) : nullptr;
    return name && !std::strcmp(name, "C_CitadelGameRulesProxy");
}

uintptr_t proxy() {
    if (const uint32_t h = g_proxy.load(std::memory_order_relaxed)) {
        const uintptr_t e = ents::from_handle(h);
        if (is_proxy(e)) return e;
        g_proxy.store(0, std::memory_order_relaxed);
    }
    const double t = now();
    if (t < g_next_walk.load(std::memory_order_relaxed)) return 0;
    g_next_walk.store(t + 1, std::memory_order_relaxed);
    uintptr_t found = 0;
    ents::each([&](uintptr_t e, int) {
        if (!is_proxy(e)) return true;
        found = e;
        return false;
    });
    if (found) g_proxy.store(ents::handle_of(found), std::memory_order_relaxed);
    return found;
}

} // namespace

Pause pause() {
    namespace f = fields::rules;
    Pause p;
    if (!f::of_proxy.usable() || !f::paused_ticks.usable() || !f::pause_start.usable() || !f::paused.usable()) return p;
    const uintptr_t px = proxy();
    if (!px) return p;
    const uintptr_t r = mem::rv<uintptr_t>(px + f::of_proxy);
    if (r < 0x10000) return p;
    int total = 0, start = 0;
    uint8_t paused = 0;
    if (!mem::read(r + f::paused_ticks, &total, sizeof total) || !mem::read(r + f::pause_start, &start, sizeof start) ||
        !mem::read(r + f::paused, &paused, sizeof paused) || total < 0 || paused > 1)
        return p;
    p = {true, total, start, paused != 0};
    return p;
}

} // namespace gk::game::rules
