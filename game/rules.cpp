#include "game/rules.h"
#include "core/clock.h"
#include "core/log.h"
#include "core/mem.h"
#include "game/enums.h"
#include "game/entities.h"
#include "game/fields.h"
#include <atomic>
#include <cmath>
#include <cstring>

namespace gk::game::rules {
namespace {

struct Phase {
    enums::Value value;
    const char* name;
};
Phase phases[] = {
    {{"EGameState_", "Init", 1}, "init"},
    {{"EGameState_", "WaitingForPlayersToJoin", 2}, "waiting"},
    {{"EGameState_", "HeroSelection", 3}, "hero_selection"},
    {{"EGameState_", "MatchIntro", 4}, "intro"},
    {{"EGameState_", "WaitForMapToLoad", 5}, "loading"},
    {{"EGameState_", "PreGameWait", 6}, "pregame"},
    {{"EGameState_", "GameInProgress", 7}, "playing"},
    {{"EGameState_", "PostGame", 8}, "postgame"},
    {{"EGameState_", "PostGame_PlayOfTheGame", 9}, "highlight"},
    {{"EGameState_", "Abandoned", 10}, "abandoned"},
    {{"EGameState_", "End", 11}, "end"},
};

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

Match match() {
    namespace f = fields::rules;
    if (!f::of_proxy.usable() || !f::game_state.usable()) return {};
    const uintptr_t px = proxy();
    const uintptr_t r = px ? mem::rv<uintptr_t>(px + f::of_proxy) : 0;
    int state = 0;
    if (r < 0x10000 || !mem::read(r + f::game_state, &state, sizeof state)) return {};
    Match m;
    for (const auto& phase : phases)
        if (phase.value.usable() && state == phase.value.get()) {
            m.phase = phase.name;
            break;
        }
    if (!m.phase) return {};
    uint8_t paused = 0;
    if (f::paused.usable() && mem::read(r + f::paused, &paused, sizeof paused) && paused <= 1) m.paused = paused;
    if (f::winning_team.usable()) {
        const int team = mem::rv<int>(r + f::winning_team);
        if (team == 2 || team == 3) m.winning_team = team;
    }
    return m;
}

int whole_minutes(int state, int pregame, float start, float clock) {
    if (state < pregame) return 0;
    if (!std::isfinite(start) || !std::isfinite(clock) || clock <= 0 || start < 0) return -1;
    const float seconds = clock - start;
    return seconds > 0 ? (int)(seconds / 60) : 0;
}

int minutes(float clock) {
    namespace f = fields::rules;
    const enums::Value* pregame = nullptr;
    for (const auto& phase : phases)
        if (!std::strcmp(phase.name, "pregame")) pregame = &phase.value;
    if (!f::of_proxy.usable() || !f::game_state.usable() || !f::game_start.usable() || !pregame || !pregame->usable())
        return -1;
    const uintptr_t px = proxy();
    const uintptr_t r = px ? mem::rv<uintptr_t>(px + f::of_proxy) : 0;
    int state = 0;
    float start = 0;
    if (r < 0x10000 || !mem::read(r + f::game_state, &state, sizeof state) ||
        !mem::read(r + f::game_start, &start, sizeof start))
        return -1;
    return whole_minutes(state, pregame->get(), start, clock);
}

float Pause::ability_time(float simulation, float interval) const {
    if (!known || paused || total_ticks < 0 || !std::isfinite(simulation) || simulation <= 0) return NAN;
    if (!total_ticks) return simulation;
    if (!(interval > 0 && interval < 1)) return NAN;
    const float time = simulation - total_ticks * interval;
    return time > 0 ? time : NAN;
}

float Pause::clock(float simulation, float interval, float held) const {
    if (!std::isfinite(simulation) || simulation <= 0) return 0;
    if (!known) return simulation;
    if (paused) return std::isfinite(held) && held > 0 ? held : 0;
    const float t = ability_time(simulation, interval);
    return std::isfinite(t) ? t : 0;
}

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
