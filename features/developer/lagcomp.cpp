// features/developer/lagcomp.cpp - what the server's rewind would use for
// this command: the command's client tick against the server's tick, your
// own and the nearest enemy's simulation ticks, and the lerp and lag
// compensation switch the server keeps for you. Developer / Probes / Game.
//
// Rewind history: the nearest enemy's positions as the client holds them,
// keyed by their simulation tick, against the server's own position for the
// same simulation tick, at offsets -3..3 ticks: which client value and
// which offset is where the server puts them.
#include "core/mem.h"
#include "game/command.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/lagcomp.h"
#include "game/local.h"
#include "game/server.h"
#include "game/world.h"
#include "gfx/renderer.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <cmath>
#include <cstdio>

namespace gk::developer {
namespace {

namespace F = game::fields;
Probe p_ticks{"Game", "Rewind ticks"};
Probe p_lerp{"Game", "Rewind settings"};
Probe p_history{"Game", "Rewind history"};
double g_next = 0, g_next_history = 0;

float sim_tick(uintptr_t entity, float interval) {
    const float t = entity ? mem::rv<float>(entity + F::entity::sim_time.get()) : NAN;
    return std::isfinite(t) && interval > 0 ? t / interval : NAN;
}

// The nearest live enemy hero's handle, or 0.
uint32_t nearest_enemy(const game::World& w) {
    uint32_t best_handle = 0;
    float best = 1e30f;
    for (int i = 0; i < w.heroes; ++i) {
        const game::Hero& h = w.hero[i];
        if (!h.enemy || !h.alive || h.dormant) continue;
        const float d = distance(h.origin, w.local.origin);
        if (d < best) { best = d; best_handle = h.handle; }
    }
    return best_handle;
}

void record_command(int tick);

void watch(game::Command& c) {
    record_command(c.tick);
    const double t = now();
    if (t < g_next) return;
    g_next = t + .25;
    if (!game::server::ready()) {
        // The rules rebuilt from the client (game/lagcomp).
        const game::lagcomp::Rules r = game::lagcomp::rules(c.tick);
        if (!r.known) p_ticks.set("from the client: unknown, %s", r.why);
        else
            p_ticks.set("from the client: command %d runs %d ticks later; up to %d ticks back", c.tick, r.behind,
                        game::lagcomp::deepest(r));
        p_lerp.set("from the client: lerp %.4f s (%.1f ticks), window %.3f s, sv_maxunlag %.2f s", r.lerp,
                   r.interval > 0 ? r.lerp / r.interval : NAN, r.window, r.max_unlag);
        return;
    }
    const float interval = game::server::interval();
    const float server_tick = interval > 0 ? game::server::time() / interval : NAN;
    const game::local::State& me = game::local::get();
    const float mine = sim_tick(me.pawn, interval);
    const uint32_t enemy = nearest_enemy(game::world::for_command());
    const float nearest = enemy ? sim_tick(game::ents::from_handle(enemy), interval) : NAN;
    p_ticks.set("command %d; server %.1f (command %+.1f); you %.1f; nearest enemy %.1f", c.tick, server_tick,
                c.tick - server_tick, mine, nearest);
    const uintptr_t controller = game::server::from_handle(me.controller_handle);
    if (!controller) { p_lerp.set("your controller isn't on the server"); return; }
    const float lerp = mem::rv<float>(controller + F::server::lerp_time.get());
    p_lerp.set("lerp %.4f s (%.1f ticks); lag compensation %s; tick %.4f s", lerp, interval > 0 ? lerp / interval : NAN,
               mem::rv<uint8_t>(controller + F::server::lag_compensation.get()) ? "on" : "off", interval);
}

// ---- history against the server ----

constexpr int kRing = 128;   // ticks
struct Sample {
    int tick = -1;
    V3 at{};
};
struct Ring {
    Sample s[kRing];
    void put(int tick, V3 at) { s[tick & (kRing - 1)] = {tick, at}; }
    const Sample* get(int tick) const {
        const Sample& x = s[tick & (kRing - 1)];
        return x.tick == tick ? &x : nullptr;
    }
    void clear() { for (Sample& x : s) x = {}; }
};
Ring g_server, g_abs, g_net, g_cmd;
uint32_t g_enemy = 0;
char g_name[24] = "";
int g_last_client = -1, g_last_server = -1, g_last_cmd = -1;

// What the client shows of the followed enemy as it builds command `tick`.
void record_command(int tick) {
    const uintptr_t e = g_enemy ? game::ents::from_handle(g_enemy) : 0;
    const uintptr_t node = e ? mem::rv<uintptr_t>(e + F::entity::scene_node.get()) : 0;
    if (!node) return;
    g_cmd.put(tick, mem::rv<V3>(node + F::node::abs_origin.get()));
    g_last_cmd = tick;
}

// The fastest-moving live enemy hero (a still one tells nothing), or 0.
uint32_t moving_enemy(const game::World& w) {
    uint32_t best_handle = 0;
    float best = 50;   // units/s
    for (int i = 0; i < w.heroes; ++i) {
        const game::Hero& h = w.hero[i];
        if (!h.enemy || !h.alive || h.dormant) continue;
        const float v = length(h.velocity);
        if (v > best) { best = v; best_handle = h.handle; }
    }
    return best_handle;
}

void sample(gfx::Renderer&) {
    if (!game::server::ready()) return;
    const float interval = game::server::interval();
    if (!(interval > 0)) return;
    // Keep the one being followed while it lives; else the fastest.
    const game::World& w = game::world::for_render();
    uint32_t enemy = g_enemy;
    bool alive = false;
    for (int i = 0; i < w.heroes; ++i)
        if (w.hero[i].handle == enemy) alive = w.hero[i].alive && !w.hero[i].dormant;
    if (!alive) enemy = moving_enemy(w);
    for (int i = 0; i < w.heroes; ++i)
        if (w.hero[i].handle == enemy) snprintf(g_name, sizeof g_name, "%s", w.hero[i].name);
    if (enemy != g_enemy) {
        g_enemy = enemy;
        g_server.clear(), g_abs.clear(), g_net.clear(), g_cmd.clear();
        g_last_client = g_last_server = g_last_cmd = -1;
    }
    if (!enemy) return;
    // The client: when its simulation tick moves, what it holds then.
    const uintptr_t e = game::ents::from_handle(enemy);
    const float ct = sim_tick(e, interval);
    const uintptr_t node = e ? mem::rv<uintptr_t>(e + F::entity::scene_node.get()) : 0;
    if (std::isfinite(ct) && node) {
        const int tick = (int)std::lround(ct);
        if (tick != g_last_client) {
            g_last_client = tick;
            g_abs.put(tick, mem::rv<V3>(node + F::node::abs_origin.get()));
            const uintptr_t q = node + 0x80;   // m_vecOrigin, a CNetworkOriginCellCoordQuantizedVector
            g_net.put(tick, {mem::rv<float>(q + 0x18), mem::rv<float>(q + 0x20), mem::rv<float>(q + 0x28)});
        }
    }
    // The server: its own entity's position at its own simulation tick.
    const uintptr_t se = game::server::from_handle(enemy);
    V3 at{};
    if (se && game::server::origin(se, at)) {
        const float st = mem::rv<float>(se + F::server::sim_time.get());
        if (std::isfinite(st)) {
            const int tick = (int)std::lround(st / interval);
            if (tick != g_last_server) {
                g_last_server = tick;
                g_server.put(tick, at);
            }
        }
    }

    const double t = now();
    if (t < g_next_history) return;
    g_next_history = t + .5;
    if (g_last_client < 0 || g_last_server < 0) { p_history.set("no samples yet"); return; }
    // Mean distance from the server's position at tick + d, over the last 48 client ticks.
    char line[256];
    int n = snprintf(line, sizeof line, "%s: server %d, client %d;", g_name, g_last_server, g_last_client);
    // Only ticks where the server moved it (a still one matches every offset).
    const auto moving = [](int k) {
        const Sample *a = nullptr, *b = nullptr;
        for (int j = 1; j <= 3 && !a; ++j) a = g_server.get(k - j);
        for (int j = 1; j <= 3 && !b; ++j) b = g_server.get(k + j);
        return a && b && distance(a->at, b->at) > 2;
    };
    for (const Ring* r : {&g_abs, &g_cmd}) {
        const int last = r == &g_cmd ? g_last_cmd : g_last_client;
        n += snprintf(line + n, sizeof line - n, " %s:", r == &g_abs ? "tick" : "cmd");
        for (int d = -4; d <= 1 && n < (int)sizeof line; ++d) {
            float sum = 0;
            int count = 0;
            for (int k = last - 64; k <= last; ++k) {
                const Sample* c = r->get(k);
                const Sample* s = g_server.get(k + d);
                if (!c || !s || !moving(k + d)) continue;
                sum += distance(c->at, s->at);
                ++count;
            }
            n += snprintf(line + n, sizeof line - n, count ? " %+d %.1f" : " %+d -", d, count ? sum / count : 0.f);
        }
        if (n >= (int)sizeof line) break;
    }
    p_history.set("%s", line);
}

GK_SUBSCRIBE(game::on_command, watch, ev::order::late);
GK_SUBSCRIBE(ev::draw_hud, sample, ev::order::late);

} // namespace
} // namespace gk::developer
