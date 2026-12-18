#include "features/combat/targets.h"
#include "game/roster.h"
#include "game/states.h"
#include <cmath>

namespace gk::combat {

using game::Angles;
using game::Hero;
using game::Unit;
using game::UnitKind;
using game::World;

V3 point_on(const Hero& h, Point p, V3 eye, Angles view, bool deny_head, bool* head) {
    if (head) *head = false;
    // A hexed hero (Sinclair's rabbit, Baba's pigeon) is a small creature:
    // the middle of its body, from the form's own bones (the hull's when it
    // has no rig), whatever the point setting or the headshot limit says.
    if (h.form) return (h.chest + h.pelvis) * .5f;
    if (p == Head && deny_head) p = Chest;
    switch (p) {
    case Head: if (head) *head = true; return h.head;
    case Chest: return h.chest;
    case Pelvis: return h.pelvis;
    case Nearest: break;
    }
    const V3 points[] = {h.head, h.chest, h.pelvis};
    int best = deny_head ? 1 : 0;
    float best_off = game::off_axis(eye, view, points[best]);
    for (int i = best + 1; i < 3; ++i) {
        const float off = game::off_axis(eye, view, points[i]);
        if (off < best_off) { best = i; best_off = off; }
    }
    if (head) *head = best == 0;
    return points[best];
}

bool bullet_immune(const Hero& h) {
    namespace st = game::states;
    const auto& s = h.states;
    return s.known() && (s.has(st::invulnerable) || s.has(st::bullet_invulnerable) || s.has(st::ignore_bullets) ||
                         s.has(st::out_of_game) || s.has(st::no_incoming_damage));
}

bool spirit_immune(const Hero& h) {
    namespace st = game::states;
    const auto& s = h.states;
    return s.known() && (s.has(st::invulnerable) || s.has(st::tech_invulnerable) ||
                         s.has(st::tech_damage_invulnerable) || s.has(st::untargetable) || s.has(st::out_of_game) ||
                         s.has(st::no_incoming_damage));
}

bool invisible(const Hero& h) { return h.states.known() && h.states.has(game::states::invisible); }

int gather(const World& w, V3 eye, Angles view, const Filter& f, Target* out, int max) {
    int n = 0;
    const auto add = [&](Target t) {
        t.off = game::off_axis(eye, view, t.point);
        if (n < max && std::isfinite(t.off) && t.off <= f.half_fov) out[n++] = t;
    };
    if (f.heroes)
        for (int i = 0; i < w.heroes; ++i) {
            const Hero& h = w.hero[i];
            if (!h.alive || h.dormant || (f.enemies_only && !h.enemy) || h.handle == w.local.pawn) continue;
            if (f.allies_only && (!h.handle || h.enemy || h.team != w.local.team ||
                                  h.states.has(game::states::out_of_game))) continue;
            if (f.skip_invisible && invisible(h)) continue;
            if (f.skip_immune == Immune::Bullets && bullet_immune(h)) continue;
            if (f.skip_immune == Immune::Spirit && spirit_immune(h)) continue;
            Target t;
            t.handle = h.handle;
            t.kind = Kind::Hero;
            t.index = i;
            t.point = point_on(h, f.point, eye, view, f.deny_head, &t.head);
            t.lo = h.origin + h.mins;
            t.hi = h.origin + h.maxs;
            t.health = h.health;
            t.name = h.name[0] ? h.name : "Hero";
            add(t);
        }
    for (int i = 0; i < w.units; ++i) {
        const Unit& u = w.unit[i];
        if (u.kind != UnitKind::Trooper && u.kind != UnitKind::Orb) continue;   // crates, Sinner's Sacrifices
        const bool trooper = u.kind == UnitKind::Trooper;
        if (trooper ? !f.troopers || (f.enemies_only && !u.enemy) || u.health <= 0
                    : !f.orbs || game::rising(u, w.clock)) continue;
        Target t;
        t.handle = u.handle;
        t.kind = trooper ? Kind::Trooper : Kind::Orb;
        t.index = i;
        t.lo = u.origin + u.mins;
        t.hi = u.origin + u.maxs;
        // Both are aimed at their box's centre: a trooper's origin is inside
        // its hitbox (the carrier's bottle bone is no better), and an
        // orb's box is symmetric about it.
        t.point = (t.lo + t.hi) * .5f;
        t.health = u.health;
        t.name = trooper ? "Trooper" : "Soul orb";
        add(t);
    }
    return n;
}

void want(const Filter& f) {
    if (f.troopers) game::roster::want(game::roster::Kind::Trooper);
    if (f.orbs) game::roster::want(game::roster::Kind::Orb);
}

} // namespace gk::combat
