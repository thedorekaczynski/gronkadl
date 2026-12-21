#pragma once
// features/chams/logic - how a hero is outlined, from what chams wants and
// what is known of the hero. Pure.
#include "core/base.h"
#include "game/scene.h"
#include "game/outline.h"

namespace gk::chams {

// The index alone can be reused by a different entity while a mesh is queued.
inline bool same_owner(uint32_t scene, uint32_t hero) {
    return scene && scene != 0xffffffffu && scene == hero;
}

// Reject neutral actors and inconsistent snapshots during a team change.
inline bool player_relation(int local, int other, bool enemy) {
    return (local == 2 || local == 3) && (other == 2 || other == 3) && enemy == (local != other);
}

struct Paint {
    uintptr_t visible = 0, hidden = 0;
};

// A separate compact pass for covered surfaces, plus one complete batch
// with the visible materials. The original engine batch is never edited.
struct Batch {
    alignas(16) game::scene::Mesh full[game::scene::kLimit];
    alignas(16) game::scene::Mesh behind[game::scene::kLimit];
    int count = 0;
    bool prepare(const game::scene::Mesh* meshes, int n, Paint (*select)(uintptr_t, const void*), const void* ctx);
};

void model_text(Color color, bool hidden, char* out, size_t size);

struct Wants {
    bool enemies = false;
    bool teammates = false;
    bool to_health = false;
    Color enemy{}, team{};
    bool behind = false;    // an enemy behind cover in its own colour
    Color hidden{};
};

struct Seen {
    bool found = false;     // the pawn is a hero the worker read this tick
    bool enemy = false;
    bool alive = false;
    bool dormant = false;   // not networked: where it is isn't known
    bool covered = false;   // line of sight says hidden (unknown is not covered)
};

// Changes `look` (the game's own answer) when chams covers the hero; false
// when it leaves the game's answer as it is.
bool choose(const Wants& w, const Seen& s, game::outline::Look& look);

} // namespace gk::chams
