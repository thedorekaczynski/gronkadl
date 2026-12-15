// features/esp/units.cpp - troopers and soul orbs. Finding them costs the
// worker a walk over every entity (game/roster.h), so ESP asks for them only
// while their switch is on, and the roster stops looking a second after.
// Orbs are soul orbs only (CItemXP); a spent one is already out of the world.
#include "features/esp/marks.h"
#include "features/esp/settings.h"
#include "game/roster.h"
#include "game/screen.h"
#include "platform/events.h"

namespace gk::esp {
namespace {

void interest(const ev::Tick&) {
    if (troopers) game::roster::want(game::roster::Kind::Trooper);
    if (orbs) game::roster::want(game::roster::Kind::Orb);
}
// The roster walks in game::tick, before this; an ask holds for a second, so
// the walk after next includes the kind.
GK_SUBSCRIBE(ev::tick, interest, ev::order::world);

void trooper(gfx::Renderer& r, const game::Unit& u, Rect b) {
    mark::box(r, b, trooper_color, mark::Full);
    if (u.max_health > 0 && b.h >= 12) mark::health(r, b, (float)u.health / (float)u.max_health, 2);
}

void draw(gfx::Renderer& r) {
    live.troopers = live.orbs = 0;
    if (!troopers && !orbs) return;
    const game::Frame& f = game::frame();
    if (!f.view) return;
    const game::World& w = *f.world;
    for (int i = 0; i < w.units; ++i) {
        const game::Unit& u = w.unit[i];
        Rect b;
        if (u.kind == game::UnitKind::Trooper) {
            // Friendly troopers are on the minimap anyway; on screen they are noise.
            if (!troopers || !u.enemy || u.health <= 0) continue;
            if (!game::unit_rect(f, u, b)) continue;
            trooper(r, u, b);
            ++live.troopers;
        } else if (u.kind == game::UnitKind::Orb) {
            if (!orbs) continue;
            const float range = game::range_to(w, u.origin);
            if (range > orb_range) continue;
            if (!game::unit_rect(f, u, b)) continue;
            // Still rising out of the body: shown, so it is seen arriving,
            // but faint, since a shot can't take it yet.
            const bool rising = game::rising(u, w.clock);
            mark::orb(r, b, rising ? alpha(orb_color, .4f) : (Color)orb_color, orb_style);
            ++live.orbs;
        }
    }
}
GK_SUBSCRIBE(ev::draw_world, draw, ev::order::combat);

} // namespace
} // namespace gk::esp
