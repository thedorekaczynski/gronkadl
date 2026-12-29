#include "features/combat/targets.h"
#include "game/roster.h"
#include "game/states.h"
#include <algorithm>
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
        Kind kind = Kind::Trooper;
        bool asked = false, sided = true;   // sided: enemies_only applies
        const char* name = "";
        switch (u.kind) {
        case UnitKind::Trooper: kind = Kind::Trooper; asked = f.troopers; name = "Trooper"; break;
        case UnitKind::Orb: kind = Kind::Orb; asked = f.orbs; sided = false; name = "Soul orb"; break;
        case UnitKind::Deadhead: kind = Kind::Deadhead; asked = f.deadheads; name = "Deadhead"; break;
        case UnitKind::Ghoul: kind = Kind::Ghoul; asked = f.ghouls; name = "Ghoul"; break;
        default: continue;   // crates, Sinner's Sacrifices, pickups, projectiles
        }
        if (!asked || (sided && f.enemies_only && !u.enemy)) continue;
        if (kind == Kind::Orb ? game::rising(u, game::entity_clock(w)) : u.health <= 0) continue;
        Target t;
        t.handle = u.handle;
        t.kind = kind;
        t.index = i;
        t.lo = u.origin + u.mins;
        t.hi = u.origin + u.maxs;
        // The carrier's box includes the rig above the hanging bottle.
        // A Deadhead's one hitbox is a sphere at its origin.
        if (kind == Kind::Trooper && u.has_bottle) t.point = u.bottle;
        else if (kind == Kind::Deadhead) {
            t.point = u.origin;
            // That sphere (22 u, necro_skull.vmdl's one hitbox) is what a
            // shot hits, so the box holds it: a planned miss clears it.
            constexpr float kSkull = 22;
            const V3 r{kSkull, kSkull, kSkull};
            const V3 lo = u.origin - r, hi = u.origin + r;
            t.lo = {std::min(t.lo.x, lo.x), std::min(t.lo.y, lo.y), std::min(t.lo.z, lo.z)};
            t.hi = {std::max(t.hi.x, hi.x), std::max(t.hi.y, hi.y), std::max(t.hi.z, hi.z)};
        } else t.point = (t.lo + t.hi) * .5f;
        t.health = u.health;
        t.name = name;
        add(t);
    }
    return n;
}

void want(const Filter& f) {
    if (f.troopers) game::roster::want(game::roster::Kind::Trooper);
    if (f.orbs) game::roster::want(game::roster::Kind::Orb);
    if (f.deadheads) game::roster::want(game::roster::Kind::Deadhead);
    if (f.ghouls) game::roster::want(game::roster::Kind::Ghoul);
}

} // namespace gk::combat
