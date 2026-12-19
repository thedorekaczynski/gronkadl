#include "features/chams/model.h"
#include "features/chams/settings.h"
#include "core/clock.h"
#include "core/log.h"
#include "game/entities.h"
#include "game/material.h"
#include "game/world.h"
#include "platform/probe.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace gk::chams::model {
namespace {

// Engine bindings outlive queued draws. Cache each colour once, and wait
// for picker input to settle before allocating another one.
struct Material {
    unsigned rgb = 0;
    bool hidden = false;
    uintptr_t binding = 0;
    std::atomic<uintptr_t> compiled{};
};
Material cache[96];
int used = 0;
game::material::Api api;
char reason[160]{};
Probe status{"Chams", "Models"};
Probe passes{"Chams", "Draws"};

Material* make(unsigned tint, bool hidden) {
    for (int i = 0; i < used; ++i)
        if (cache[i].rgb == tint && cache[i].hidden == hidden) return &cache[i];
    if (used == (int)std::size(cache)) {
        snprintf(reason, sizeof reason, "Colour cache full. Reload to add more colours.");
        return nullptr;
    }
    if (!api) api = game::material::locate();
    if (!api) {
        snprintf(reason, sizeof reason, "%s", api.why);
        return nullptr;
    }
    char text[1536], name[80];
    model_text(rgb(tint), hidden, text, sizeof text);
    snprintf(name, sizeof name, "gk_model_%p_%d_%06x", (void*)&cache[used], hidden, tint);
    auto& m = cache[used];
    m.binding = game::material::make(api, name, text, reason, sizeof reason);
    if (!m.binding) {
        GK_WARN("[chams] no %s model colour %06x: %s", hidden ? "covered" : "visible", tint, reason);
        return nullptr;
    }
    GK_INFO("[chams] made the %s model colour %06x", hidden ? "covered" : "visible", tint);
    m.rgb = tint;
    m.hidden = hidden;
    ++used;
    return &m;
}

struct Palette {
    Material* front = nullptr;
    Material* back = nullptr;
    Material* ally = nullptr;
};
struct Selection {
    unsigned front, back, ally;
    bool covered, team;
    bool operator==(const Selection&) const = default;
};
struct Owner { uint32_t handle; bool enemy; };
struct State {
    double time = 0;
    Palette palette;
    int n = 0;
    Owner owners[game::kMaxHeroes];
};
SRWLOCK lock = SRWLOCK_INIT;
State published{};

uintptr_t resolve(Material* m) {
    if (!m) return 0;
    const uintptr_t ptr = mem::rv<uintptr_t>(m->binding);
    if (ptr && m->compiled.load() != ptr) {
        if (!game::scene::ready(ptr)) return 0;
        m->compiled.store(ptr);
    }
    return ptr;
}

Paint select(uintptr_t scene, const void* context) {
    const auto& s = *static_cast<const State*>(context);
    const auto handle = mem::rv<uint32_t>(scene + game::scene::kOwner);
    for (int i = 0; i < s.n; ++i) {
        const auto& owner = s.owners[i];
        if (!same_owner(handle, owner.handle)) continue;
        const auto pawn = game::ents::from_handle(handle);
        const char* cls = pawn ? game::ents::class_name(pawn) : nullptr;
        if (!cls || std::strcmp(cls, "C_CitadelPlayerPawn")) return {};
        ++matched;
        if (!owner.enemy) return {resolve(s.palette.ally), 0};
        const auto front = resolve(s.palette.front);
        const auto back = resolve(s.palette.back);
        if (!front) {
            ++unready;
            return {};
        }
        // A covered colour still compiling leaves the visible one drawn.
        if (s.palette.back && !back) ++unready;
        return {front, back};
    }
    return {};
}
} // namespace

bool prepare(Batch& batch, const game::scene::Mesh* meshes, int count) {
    if (!requested.load() || !TryAcquireSRWLockShared(&lock)) return false;
    const State s = published;
    ReleaseSRWLockShared(&lock);
    return s.n && now() - s.time < .5 && batch.prepare(meshes, count, select, &s);
}

void update(double time, bool on) {
    static Palette palette;
    static Selection last{};
    static double due = 0;
    static bool dirty = false;
    if (!on) {
        if (requested.exchange(false)) {
            AcquireSRWLockExclusive(&lock);
            published = {};
            ReleaseSRWLockExclusive(&lock);
        }
        status.set("off");
        return;
    }
    const Selection want{to_rgb(enemy_color.get()), to_rgb(hidden_color.get()), to_rgb(team_color.get()),
                         behind.get(), teammates.get()};
    if (!requested.load() || !(want == last)) {
        due = time + (requested.load() ? .3 : 0);
        last = want;
        dirty = true;
    }
    requested = true;
    if (!bound.load()) {
        feature.set(Health::Degraded, "Waiting for model drawing");
        status.set("waiting for scene draw");
        return;
    }
    if (dirty && time >= due) {
        Palette p;
        p.front = make(want.front, false);
        if (p.front && want.covered) p.back = make(want.back, true);
        if (p.front && (!want.covered || p.back) && want.team) p.ally = make(want.ally, false);
        dirty = !p.front || (want.covered && !p.back) || (want.team && !p.ally);
        if (!dirty) palette = p;
        due = time + 5;
    }
    State s{};
    s.time = time;
    s.palette = palette;
    if (!want.covered) s.palette.back = nullptr;
    const auto& w = game::world::for_worker();
    if (w.in_match && w.local.valid && w.local.team && palette.front) {
        for (int i = 0; i < w.heroes && s.n < game::kMaxHeroes; ++i) {
            const auto& h = w.hero[i];
            if (!h.handle || h.handle == w.local.pawn || !h.team || h.dormant || !h.alive) continue;
            if (!player_relation(w.local.team, h.team, h.enemy)) continue;
            if (h.enemy || want.team) s.owners[s.n++] = {h.handle, h.enemy};
        }
    }
    AcquireSRWLockExclusive(&lock);
    published = s;
    ReleaseSRWLockExclusive(&lock);
    passes.set("%u visible, %u covered, %u faults", visible_calls.load(), hidden_calls.load(), failures.load());
    // One log line each time what the draws see changes, at most every 2 s.
    static char last_line[160];
    static double next_line = 0;
    if (time >= next_line) {
        next_line = time + 2;
        char line[160];
        snprintf(line, sizeof line, "%d heroes published, %s batches matched, %s colour not ready, %s drawn", s.n,
                 matched.exchange(0) ? "some" : "no", unready.exchange(0) ? "a" : "no",
                 visible_calls.load() ? "some" : "none");
        if (strcmp(line, last_line)) {
            GK_INFO("[chams] models: %s", line);
            strcpy_s(last_line, line);
        }
    }
    status.set("%d heroes, %d materials, %s", s.n, used, dirty ? reason : "ready");
    if (dirty) feature.set(Health::Degraded, "Updating model colours");
    else feature.set(Health::Ok);
}

} // namespace gk::chams::model
