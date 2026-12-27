// features/mapdraw/mapdraw.cpp - enemies drawn on the game's own map, for
// the whole team (game/mapline).
//
// Each worker tick: the enemies this client can place now. A networked one
// at its position with its eye angles' heading; one the client doesn't
// network but the game's minimap shows (the server's row for our team says
// it is visible: a zip line rider across the map, a reveal) at the row's
// position, heading from where the row went (features/mapdraw/logic). A dead
// enemy, or one neither networked nor shown, gets nothing. Of the enemies
// due a new arrow, the one waiting longest gets it, at most one arrow every
// kArrowGap seconds. Lines can't be taken back: an arrow drawn before a
// death fades on its own.
//
// The rows are read on the game's main thread in the minimap's update
// (game::minimap::on_update) and handed to the worker through a Triple. The
// server sends every point back to its team, ours included: counting our
// own (game::netmsg) shows the lines arrived.
#include "core/clock.h"
#include "features/mapdraw/logic.h"
#include "features/mapdraw/settings.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/local.h"
#include "game/mapline.h"
#include "game/minimap.h"
#include "game/netmsg.h"
#include "game/netsend.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/probe.h"
#include "platform/snapshot.h"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace gk::mapdraw {
namespace {
namespace mm = game::minimap;

// ---- the game's main thread: our team's rows for enemy heroes ----
struct Rows {
    double time = -1e9;
    int n = 0;
    Row row[game::kMaxHeroes * 2];
};
Triple<Rows> g_rows;   // writer: the minimap update; reader: the worker

void rows(mm::Pass& pass) {
    if (!enabled.get() || !mm::hero_class.usable()) return;
    Rows& r = g_rows.back();
    r.time = now();
    r.n = 0;
    // CLASS_PLAYER: a hero the record's team has as an enemy, so a row from
    // our team's record for an enemy hero (the enemy's own record lists it as
    // an ally).
    for (const mm::Row& row : pass.rows()) {
        if (row.cls != mm::hero_class.get() || r.n >= (int)std::size(r.row)) continue;
        r.row[r.n++] = {row.index, row.visible, row.health, row.x, row.y};
    }
    g_rows.publish();
}
GK_SUBSCRIBE(mm::on_update, rows, 1);

// ---- our own points coming back ----
std::atomic<int> g_own_slot{-1};
std::atomic<long> g_echoed{0}, g_heard{0};

void heard(const game::netmsg::Message& m) {
    if (m.known != game::netmsg::Known::MapLine) return;
    game::mapline::Point p;
    if (!game::mapline::received(m.data, m.size, p)) return;
    ++g_heard;
    if (p.slot >= 0 && p.slot == g_own_slot.load(std::memory_order_relaxed)) ++g_echoed;
}
GK_SUBSCRIBE(game::netmsg::on_message, heard, 0);

// ---- the worker ----
Drawn g_drawn[game::kMaxHeroes];
int g_ndrawn = 0;
struct Tracked {
    int index = 0;
    Track track;
};
Tracked g_tracks[game::kMaxHeroes];
int g_ntracks = 0;
double g_last_arrow = -1e9;
long g_arrows = 0, g_refused = 0;
Probe p_status{"Map drawing", "Status"};
Probe p_enemies{"Map drawing", "Enemies"};
double g_next_probe = 0;

Drawn* drawn(int index) {
    for (int i = 0; i < g_ndrawn; ++i)
        if (g_drawn[i].index == index) return &g_drawn[i];
    return nullptr;
}
void forget(int index) {
    for (int i = 0; i < g_ndrawn; ++i)
        if (g_drawn[i].index == index) {
            g_drawn[i] = g_drawn[--g_ndrawn];
            break;
        }
    for (int i = 0; i < g_ntracks; ++i)
        if (g_tracks[i].index == index) {
            g_tracks[i] = g_tracks[--g_ntracks];
            break;
        }
}
Track* track(int index) {
    for (int i = 0; i < g_ntracks; ++i)
        if (g_tracks[i].index == index) return &g_tracks[i].track;
    if (g_ntracks >= (int)std::size(g_tracks)) return nullptr;
    g_tracks[g_ntracks] = {index, {}};
    return &g_tracks[g_ntracks++].track;
}
void reset() {
    g_ndrawn = 0;
    g_ntracks = 0;
}

// Where a networked enemy looks: its pawn's eye angles' yaw.
bool yaw_of(const game::Hero& h, float& yaw) {
    if (!game::fields::pawn::eye_angles.usable()) return false;
    const uintptr_t pawn = game::ents::from_handle(h.handle);
    V3 ang{};
    if (!pawn || !mem::read(pawn + game::fields::pawn::eye_angles, &ang, sizeof ang) || !std::isfinite(ang.y)) return false;
    yaw = ang.y;
    return true;
}

void tick(const ev::Tick& t) {
    if (!enabled.get()) {
        feature.set(Health::Off);
        reset();
        return;
    }
    mm::want();
    mm::refresh(t.time);
    const game::local::State& me = game::local::get();
    g_own_slot = me.controller_handle ? (int)(me.controller_handle & 0x7FFF) - 1 : -1;
    if (!t.in_match) {
        reset();
        return feature.set(Health::Waiting, "waiting for a match");
    }
    if (!game::mapline::usable()) {
        if (game::netsend::searched()) feature.set(Health::Degraded, "the game's map drawing can't be sent from here");
        else feature.set(Health::Waiting, "looking for the game's map drawing");
        p_status.set("%s", game::mapline::status());
        return;
    }
    mm::Bounds b;
    if (!mm::bounds(b)) return feature.set(Health::Waiting, "the map's size isn't known yet");
    const float side = std::max(b.max_x - b.min_x, b.max_y - b.min_y);
    const float length = side * size.get() / 100.f;
    const float step = side / 255.f;   // a minimap row's resolution
    const Rows& rows = g_rows.acquire();
    const bool rows_fresh = t.time - rows.time < .5;
    const bool skip = skip_shown.get();

    Target targets[game::kMaxHeroes];
    int n = 0, networked = 0, shown = 0, skipped = 0, unknown = 0;
    const game::World& w = game::world::for_worker();
    for (int i = 0; i < w.heroes && n < game::kMaxHeroes; ++i) {
        const game::Hero& h = w.hero[i];
        if (!h.enemy || !h.handle) continue;
        const int index = (int)(h.handle & 0x7FFF);
        if (h.living == 0 || (!h.dormant && !h.alive)) {   // dead
            forget(index);
            continue;
        }
        const Row* r = nullptr;
        if ((skip || h.dormant) && rows_fresh)
            for (int k = 0; k < rows.n && !r; ++k)
                if (rows.row[k].index == index) r = &rows.row[k];
        const Source from = source(h.dormant, r, skip);
        if (from == Source::None) {
            if (skip && !r) ++unknown;
            if (skip && r && r->visible) ++skipped;
            continue;
        }
        Target tg;
        tg.index = index;
        if (from == Source::Pawn) {
            tg.at = h.origin;
            tg.facing = yaw_of(h, tg.yaw);
            ++networked;
        } else {
            if (!mm::decode(b, r->x, r->y, tg.at)) continue;
            Track* tr = track(index);
            tg.facing = tr && heading(*tr, tg.at, t.time, std::max(64.f, 1.5f * step), tg.yaw);
            ++shown;
        }
        targets[n++] = tg;
    }

    // the enemy due longest, at most one arrow per kArrowGap
    if (t.time - g_last_arrow >= kArrowGap) {
        const Target* pick = nullptr;
        double oldest = 1e18;
        for (int i = 0; i < n; ++i) {
            const Drawn* d = drawn(targets[i].index);
            if (!due(d, targets[i], t.time, every.get(), length)) continue;
            const double at = d ? d->at : -1e18;
            if (at < oldest) {
                oldest = at;
                pick = &targets[i];
            }
        }
        if (pick) {
            V3 pts[kPoints];
            if (pick->facing) arrow(pick->at, pick->yaw, length, pts);
            else diamond(pick->at, length, pts);
            g_last_arrow = t.time;
            if (game::mapline::stroke(pts, kPoints)) {
                ++g_arrows;
                Drawn* d = drawn(pick->index);
                if (!d && g_ndrawn < (int)std::size(g_drawn)) d = &g_drawn[g_ndrawn++];
                if (d) *d = {pick->index, t.time, pick->at, pick->facing, pick->yaw};
            } else ++g_refused;
        }
    }

    feature.set(Health::Ok);
    if (t.time >= g_next_probe) {
        g_next_probe = t.time + .25;
        p_status.set("%s", game::mapline::status());
        p_enemies.set("%d placed (%d networked, %d from the map), %d already shown, %d waiting for a row; "
                      "%ld arrows sent, %ld refused; %ld of our points came "
                      "back, %ld map points heard",
                      n, networked, shown, skipped, unknown, g_arrows, g_refused, g_echoed.load(), g_heard.load());
    }
}
GK_SUBSCRIBE(ev::tick, tick, ev::order::late);

} // namespace
} // namespace gk::mapdraw
