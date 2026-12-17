// features/crosshair/crosshair.cpp - our own crosshair, and the spread of
// the next shot as a ring around it.
//
// The game thread asks the client for the spread of the gun in hand each
// command (game/spread: degrees, the cone's edge) and reads its pellets a
// shot from the gun's record; the render thread draws from the newest of
// those it got. The ring's radius is the cone's edge through the live view:
// tan(spread) x the focal length (game/projection), so zoom and FOV are in.
#include "features/crosshair/crosshair.h"
#include "core/clock.h"
#include "features/crosshair/settings.h"
#include "game/command.h"
#include "game/frame.h"
#include "game/spread.h"
#include "game/weapon.h"
#include "game/world.h"
#include "gfx/renderer.h"
#include "platform/events.h"
#include "platform/probe.h"
#include "platform/snapshot.h"
#include <algorithm>
#include <cmath>

namespace gk::crosshair {
namespace {

constexpr double kStale = .5;           // seconds without a command: no gun known
constexpr double kRecordEvery = 1;      // the gun's record (pellets): once a second, and on a new gun
constexpr Color kEdge = rgb(0x000000, .78f);

Triple<Shot> g_shot;            // writer: the game thread; reader: render
const Shot* g_fake = nullptr;   // render thread

// ---- the game thread ----------------------------------------------------------------------------

uintptr_t g_weapon = 0;
int g_pellets = 1;
double g_record_at = -1e9;

void on_command(game::Command&) {
    if (!enabled.get() || (!ring.get() && !shotgun.get())) return;
    const game::World& w = game::world::for_command();
    Shot& s = g_shot.back();
    s = {};
    s.time = now();
    const uintptr_t weapon = w.local.entity ? game::weapon::active(w.local.entity) : 0;
    if (weapon) {
        if (weapon != g_weapon || s.time >= g_record_at + kRecordEvery) {
            g_weapon = weapon;
            g_record_at = s.time;
            game::weapon::Bullet b;
            g_pellets = game::weapon::bullet(weapon, "primary", b) ? std::max(1, b.bullets) : 1;
        }
        s.pellets = g_pellets;
        s.gun = game::spread::next_shot(weapon, s.cone);
    }
    g_shot.publish();
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::late);

// ---- the render thread --------------------------------------------------------------------------

// A line with its dark edge one pixel past each end.
void stroke(gfx::Renderer& r, Point a, Point b, Color c, float t) {
    if (outline.get()) {
        const float dx = b.x - a.x, dy = b.y - a.y, len = std::sqrt(dx * dx + dy * dy);
        const float ux = len > 0 ? dx / len : 0, uy = len > 0 ? dy / len : 0;
        r.line({a.x - ux, a.y - uy}, {b.x + ux, b.y + uy}, kEdge, t + 2);
    }
    r.line(a, b, c, t);
}

void ring_at(gfx::Renderer& r, Point c, float radius, Color col, float t) {
    if (outline.get()) r.circle(c, radius, kEdge, t + 2);
    r.circle(c, radius, col, t);
}

void disc(gfx::Renderer& r, Point c, float radius, Color col) {
    if (outline.get()) r.circle(c, radius + 1, kEdge);
    r.circle(c, radius, col);
}

void mark(gfx::Renderer& r, Point c, int kind) {
    const Color col = color.get();
    const float t = thickness.get(), s = size.get(), g = kind == Cross ? 0 : gap.get();
    switch (kind) {
    case Dot: disc(r, c, std::max(1.f, s / 2), col); break;
    case Circle: ring_at(r, c, s, col, t); break;
    case T:
        stroke(r, {c.x - s, c.y}, {c.x - g, c.y}, col, t);
        stroke(r, {c.x + g, c.y}, {c.x + s, c.y}, col, t);
        stroke(r, {c.x, c.y + g}, {c.x, c.y + s}, col, t);
        break;
    case Cross:
    case Classic:
        if (s <= g) break;
        stroke(r, {c.x - s, c.y}, {c.x - g, c.y}, col, t);
        stroke(r, {c.x + g, c.y}, {c.x + s, c.y}, col, t);
        stroke(r, {c.x, c.y - s}, {c.x, c.y - g}, col, t);
        stroke(r, {c.x, c.y + g}, {c.x, c.y + s}, col, t);
        break;
    }
    if (dot.get() && kind != Dot) disc(r, c, std::max(1.f, t), col);
}

// Developer / Probes: what the crosshair reads, four times a second.
Probe p_shot{"Crosshair", "Next shot"};
double g_next_probe = 0;

void report(const Shot& s, bool fresh, float ring_px) {
    const double t = now();
    if (t < g_next_probe) return;
    g_next_probe = t + .25;
    if (!enabled.get()) p_shot.set("off");
    else if (!game::spread::usable()) p_shot.set("no spread: %s", game::spread::status());
    else if (!fresh) p_shot.set("no gun in hand");
    else
        p_shot.set("%.3f\xC2\xB0 spread, %d pellet%s, ring %.1f px", s.cone, s.pellets, s.pellets == 1 ? "" : "s",
                   ring_px > 0 ? ring_px : 0.f);
}

void health(bool fresh) {
    if (!enabled.get()) feature.set(Health::Off);
    else if (!game::spread::searched()) feature.set(Health::Waiting, "looking for the game's spread");
    else if (!game::spread::usable()) feature.set(Health::Degraded, "the game's spread wasn't found: no spread ring");
    else if (!fresh) feature.set(Health::Waiting, "no gun in hand");
    else feature.set(Health::Ok);
}

void draw(gfx::Renderer& r) {
    const Shot& s = g_fake ? *g_fake : g_shot.acquire();
    const game::Frame& f = game::frame();
    const bool fresh = s.gun && (g_fake || now() - s.time < kStale);
    float ring_px = -1;
    if (fresh && f.view) ring_px = game::cone_radius(f.matrix, f.screen, s.cone);
    report(s, fresh, ring_px);
    health(fresh);
    if (!enabled.get() || f.screen.w <= 0 || f.screen.h <= 0) return;

    const Point c{std::floor(f.screen.w / 2), std::floor(f.screen.h / 2)};
    const bool edge = ring_px >= 1 && ring_px < std::max(f.screen.w, f.screen.h);
    // Shotgun mode: the cone's edge is the crosshair.
    if (shotgun.get() && s.pellets > 1 && edge) {
        ring_at(r, c, ring_px, color.get(), thickness.get());
        if (dot.get()) disc(r, c, std::max(1.f, thickness.get()), color.get());
        return;
    }
    mark(r, c, style.get());
    if (!ring.get() || !edge) return;
    const Color rc = ring_color.get();
    ring_at(r, c, ring_px, rc, 1.5f);
    if (ring_ticks.get())
        for (const Point d : {Point{1, 0}, Point{0, 1}, Point{-1, 0}, Point{0, -1}})
            disc(r, {c.x + d.x * ring_px, c.y + d.y * ring_px}, 1.6f, rc);
}
GK_SUBSCRIBE(ev::draw_world, draw, ev::order::late);

} // namespace

void fake_shot(const Shot* shot) { g_fake = shot; }

} // namespace gk::crosshair
