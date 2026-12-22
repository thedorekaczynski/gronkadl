#include "features/combat/cues.h"
#include "game/kit.h"
#include <cstring>

namespace gk::combat::cues {
namespace P = game::particles;

namespace {

// A pawn handle's entity index, as the particle messages carry it.
int index_of(uint32_t handle) { return handle ? (int)(handle & 0x3FFF) : -1; }

bool holds(const game::Hero& h, const P::Named& r) {
    if (!r.token) return false;
    for (const auto& s : h.slot)
        if (s.kit && s.kit->id && !std::strcmp(s.kit->id, r.ability)) return true;
    return false;
}

} // namespace

bool read(const P::Particle& p, const game::Hero* heroes, int n, uint32_t me, Cue& out) {
    out = {};
    if (!p.first || p.named <= 0) return false;
    // The heroes it involves.
    const game::Hero* involved[8];
    int k = 0;
    bool has_me = me && p.involves(index_of(me));
    for (int i = 0; i < n; ++i) {
        const auto h = heroes[i].handle;
        if (!h || h == me || !p.involves(index_of(h))) continue;
        if (k == 8) return false;
        involved[k++] = &heroes[i];
    }
    // The caster: an involved enemy hero holding a row's ability.
    const game::Hero* caster = nullptr;
    const P::Named* row = nullptr;
    for (int r = 0; r < p.named; ++r)
        for (int i = 0; i < k; ++i)
            if (involved[i]->enemy && holds(*involved[i], p.first[r])) {
                if (caster && (caster != involved[i] || row->token != p.first[r].token)) return false;
                caster = involved[i];
                row = &p.first[r];
            }
    if (!caster) return false;
    // The one other hero.
    uint32_t target = has_me ? me : 0;
    int others = has_me ? 1 : 0;
    for (int i = 0; i < k; ++i)
        if (involved[i] != caster) {
            target = involved[i]->handle;
            ++others;
        }
    if (others > 1) return false;
    out.time = p.time;
    out.name = p.name;
    out.row = row;
    out.caster = caster->handle;
    out.target = target;
    out.you = has_me && target == me;
    out.ended = p.ended > 0;
    return true;
}

const char* slam_phase(const P::Particle& p, const Cue& c) {
    if (!c.row || c.name != p.name || std::strcmp(c.row->ability, "citadel_ability_lash_ultimate")) return nullptr;
    static const auto cast = P::hash("particles/abilities/lash/lash_final_strike_cast_enemy.vpcf");
    static const auto locking = P::hash("particles/abilities/lash/lash_ultimate_lock_on_cable.vpcf");
    static const auto locked = P::hash("particles/abilities/lash/lash_ultimate_locked_cable_taut.vpcf");
    static const auto grab = P::hash("particles/abilities/lash/lash_ultimate_throw_target_cable.vpcf");
    if (p.name == cast && !c.target && p.entity == index_of(c.caster)) return "cast";
    if (!c.target || p.point_entity(0) != index_of(c.caster) || p.point_entity(1) != index_of(c.target)) return nullptr;
    if (p.name == locking) return "locking";
    if (p.name == locked) return "locked";
    if (p.name == grab) return "grab";
    return nullptr;
}

int recent(const game::World& w, Cue* out, int max, double now, double within) {
    static thread_local P::Particle ps[128];
    const int n = P::recent(ps, 128, now, within);
    const uint32_t me = w.local.valid ? w.local.pawn : 0;
    int k = 0;
    for (int i = 0; i < n && k < max; ++i)
        if (read(ps[i], w.hero, w.heroes, me, out[k])) ++k;
    return k;
}

bool aimed_at_you(const game::World& w, uint32_t caster, uint32_t token, double now, double within, Cue& out) {
    out = {};
    Cue cs[32];
    const int n = recent(w, cs, 32, now, within);
    for (int i = 0; i < n; ++i)
        if (!cs[i].ended && cs[i].you && cs[i].caster == caster && cs[i].row && cs[i].row->token == token) {
            out = cs[i];
            return true;
        }
    return false;
}

} // namespace gk::combat::cues
