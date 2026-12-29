// features/esp/units.cpp - troopers, soul orbs and Grey Talon's owl (as the
// Guided Owl icon).
// Finding them costs the worker a walk over every entity (game/roster.h), so
// ESP asks for them only while their switch is on, and the roster stops
// looking a second after. Air orbs (CItemXP) are the ones a shot takes, a
// spent one already out of the world; ground orbs are the souls a trooper
// leaves on the ground, gone from the world once taken.
#include "core/clock.h"
#include "features/esp/marks.h"
#include "features/esp/settings.h"
#include "game/kit.h"
#include "game/roster.h"
#include "game/screen.h"
#include "platform/events.h"
#include "platform/probe.h"
#include "ui/art.h"
#include "ui/theme.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace gk::esp {
namespace {

void interest(const ev::Tick&) {
    if (troopers) game::roster::want(game::roster::Kind::Trooper);
    if (orbs) game::roster::want(game::roster::Kind::Orb);
    if (soul_drops) game::roster::want(game::roster::Kind::SoulDrop);
    if (ground_orbs) game::roster::want(game::roster::Kind::GroundOrb);
    if (owl) game::roster::want(game::roster::Kind::Owl);
}
// The roster walks in game::tick, before this; an ask holds for a second, so
// the walk after next includes the kind.
GK_SUBSCRIBE(ev::tick, interest, ev::order::world);

void trooper(gfx::Renderer& r, const game::Unit& u, Rect b) {
    mark::box(r, b, trooper_color, mark::Full);
    if (u.max_health > 0 && b.h >= 12) mark::health(r, b, (float)u.health / (float)u.max_health, 2);
}

// An ability in flight: its icon on a dark tile where it is, how far under
// it; a ring when the icon doesn't draw.
void ability_mark(gfx::Renderer& r, Rect b, const game::kit::Ability* kit, float range, Color c) {
    const Point at = b.center();
    constexpr float kTile = 24;
    const Rect tile{std::round(at.x - kTile / 2), std::round(at.y - kTile / 2), kTile, kTile};
    bool drawn = false;
    if (kit) {
        r.rect(expand(tile, 1), rgb(0x000000, .55f), 7);
        r.rect(tile, rgb(0x16181d, .88f), 6);
        r.rect(tile, alpha(c, .75f), 6, 1.5f);
        const ui::Icon g = ui::art::icon(kit->icon.x, kit->icon.y, kit->icon.w, kit->icon.h, ui::art::Look::Glyph);
        drawn = ui::art::draw(r, {tile.x + 3, tile.y + 3, kTile - 6, kTile - 6}, g, c);
    }
    if (!drawn) {
        r.circle(at, 9, rgb(0x000000, .7f), 3.5f);
        r.circle(at, 8, c, 2);
    }
    if (range > 0) {
        char text[16];
        snprintf(text, sizeof text, "%.0f m", range / 39.37f);
        mark::label(r, at.x, tile.b() + 2, text, c, ui::F_Caption);
    }
}

struct Counts { int troopers = 0, orbs = 0, ground_orbs = 0, drops = 0, owls = 0; };

void draw_units(gfx::Renderer& r, const game::Frame& f, Counts& n) {
    const game::World& w = *f.world;
    for (int i = 0; i < w.units; ++i) {
        const game::Unit& u = w.unit[i];
        Rect b;
        switch (u.kind) {
        case game::UnitKind::Trooper:
            // Friendly troopers are on the minimap anyway; on screen they are noise.
            if (!troopers || !u.enemy || u.health <= 0) continue;
            if (!game::unit_rect(f, u, b)) continue;
            trooper(r, u, b);
            ++n.troopers;
            break;
        case game::UnitKind::Orb: {
            if (!orbs || game::range_to(w, u.origin) > orb_range || !game::unit_rect(f, u, b)) continue;
            // Still rising out of the body: shown, so it is seen arriving,
            // but faint, since a shot can't take it yet.
            const bool rising = game::rising(u, game::entity_clock(w));
            // An orb carries the team of the side that didn't make the kill,
            // which can only deny it (docs/architecture.md, Air orbs).
            const bool deny = w.local.valid && w.local.team > 0 && u.team == w.local.team;
            const Color c = deny ? (Color)orb_deny_color : (Color)orb_color;
            mark::orb(r, b, rising ? alpha(c, .4f) : c, orb_style);
            ++n.orbs;
            break;
        }
        case game::UnitKind::SoulDrop: {
            if (!soul_drops || !game::available_soul_drop(u) || game::range_to(w, u.origin) > orb_range) continue;
            // Around the bag, as big as the sphere a punch takes it by; the
            // unit's box when its scale didn't read.
            Point at;
            float radius = 0;
            if (u.drop_radius > 0) {
                if (!mark::sphere(f, u.origin, u.drop_radius, at, radius)) continue;
            } else {
                if (!game::unit_rect(f, u, b)) continue;
                at = b.center();
                radius = std::min(b.w, b.h) * .5f;
            }
            radius = std::max(radius, 4.f);
            char label[32];
            snprintf(label, sizeof label, "%d soul%s", u.drop_value, u.drop_value == 1 ? "" : "s");
            mark::ring(r, at, radius, drop_color);
            mark::label(r, at.x, at.y + radius + 3, label, drop_color, ui::F_Caption);
            ++n.drops;
            break;
        }
        case game::UnitKind::GroundOrb:
            if (own_ground && !game::own_ground_orb(u, w.local)) continue;
            if (!ground_orbs || game::range_to(w, u.origin) > orb_range || !game::unit_rect(f, u, b)) continue;
            mark::orb(r, b, ground_orb_color, orb_style);
            ++n.ground_orbs;
            break;
        case game::UnitKind::Owl: {
            // Only an enemy Grey Talon's: your own you are flying.
            if (!owl || !u.enemy || !game::unit_rect(f, u, b)) continue;
            static const game::kit::Ability* guided = game::kit::ability("ability_guided_arrow");
            ability_mark(r, b, guided, game::range_to(w, u.origin), owl_color);
            ++n.owls;
            break;
        }
        default: break;
        }
    }
}

// Developer / Probes: how many of each ESP drew, four times a second.
Probe p_troopers{"ESP", "Troopers"};
Probe p_orbs{"ESP", "Air orbs"};
Probe p_drops{"ESP", "Dropped souls"};
Probe p_ground_orbs{"ESP", "Ground orbs"};
Probe p_owls{"ESP", "Guided Owl"};
double g_next_probe = 0;

void count(Probe& p, bool on, bool view, const char* fmt, int n) {
    if (!on) p.set("off");
    else if (!view) p.set("no view matrix");
    else p.set(fmt, n);
}

void counted(bool view, const Counts& n) {
    const double t = now();
    if (t < g_next_probe) return;
    g_next_probe = t + .25;
    count(p_troopers, troopers, view, "%d enemy troopers drawn", n.troopers);
    count(p_orbs, orbs, view, "%d in range drawn", n.orbs);
    count(p_drops, soul_drops, view, "%d bags drawn", n.drops);
    count(p_ground_orbs, ground_orbs, view, "%d in range drawn", n.ground_orbs);
    count(p_owls, owl, view, "%d enemy owls drawn", n.owls);
}

void draw(gfx::Renderer& r) {
    const game::Frame& f = game::frame();
    Counts n;
    if ((troopers || orbs || ground_orbs || soul_drops || owl) && f.view) draw_units(r, f, n);
    counted(f.view, n);
}
GK_SUBSCRIBE(ev::draw_world, draw, ev::order::combat);

} // namespace
} // namespace gk::esp
