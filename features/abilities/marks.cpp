// features/abilities/marks.cpp - the kill marks a hero's card draws over
// enemies: the ultimate's own icon above their head when it would kill them,
// each behind its own switch on the card.
//   Guided Owl: red for a lethal hit or execute, orange within the HP
//     buffer. Both require a ready owl. Distance and alerts are optional.
//   Killing Blow: while ready, enemies under its health threshold within its
//     leap;
//   Assassinate: the charge that kills them under the icon ("62%"); yellow
//     until you are scoped with the ultimate ready and charged that far (the
//     charge Trigger fires at); none when a full charge doesn't kill;
//   an aimed ability's Ready mark: green while casting it now would land
//     (ready, in its range and in sight, sure with Sure hits only, and with
//     Only when it kills, its Damage takes their health), aimed the way its
//     cast assist would aim it (cast_aim.h), with the assist off too.
// An enemy that can't be hurt now gets none, and no kill mark goes on one
// that can't die (unkillable, or a ready save: game/survival.h).
// A grey icon with "?" is a mark whose numbers didn't read, or whose kill
// depends on a save that couldn't be read.
// Spirit damage goes through combat/damage (your amplification, their
// resist, their barrier). Their resist is what your own recent spirit hits
// on them measured (game/hits) when those agree, else the client's stat
// figure, which may not hold an enemy's item resist.
// Killing Blow's needs only their health.
//
// Built on the game's thread ten times a second (the evaluator and the stat
// calculator are calls into the game); drawn on the render thread.
#include "core/clock.h"
#include "core/mem.h"
#include "features/abilities/cast_aim.h"
#include "features/abilities/hero_values.h"
#include "features/abilities/marks_live.h"
#include "features/abilities/settings.h"
#include "features/combat/damage.h"
#include "features/combat/sight.h"
#include "features/combat/targets.h"
#include "features/esp/marks.h"
#include "game/command.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/frame.h"
#include "game/properties.h"
#include "game/states.h"
#include "game/survival.h"
#include "platform/events.h"
#include "platform/notice.h"
#include "platform/probe.h"
#include "ui/art.h"
#include "ui/theme.h"
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace gk::abilities {
namespace {

namespace ab = game::abilities;
namespace kit = game::kit;
constexpr float kM = game::properties::kUnitsPerMetre;

// One meaning each: green, do it now; yellow, it would but not yet (still
// charging, or on cooldown); grey, its numbers didn't read.
const Color kReady = rgb(0x5ee07a);
const Color kNotYet = rgb(0xffd166);
const Color kUnknown = rgb(0xb8c0cc, .8f);

Probe p_marks{"Abilities", "Marks"};
Probe p_spirit{"Abilities", "Nearest enemy spirit defense"};

// Alert on entry into the buffer and immediately on crossing into lethal.
marks::OwlHistory g_seen;

// A mark: `kit`'s icon in `c`, and the value under it (null for none).
void add(HeroMarks& m, const game::kit::Ability* kit, Color c, const char* fmt = nullptr, ...) {
    if (m.n >= (int)(sizeof m.tag / sizeof m.tag[0])) return;
    Tag& t = m.tag[m.n++];
    t = {};
    t.kit = kit;
    t.color = c;
    if (!fmt) return;
    va_list a;
    va_start(a, fmt);
    vsnprintf(t.value, sizeof t.value, fmt, a);
    va_end(a);
}

// ---- ready marks: an aimed ability that would land now ----

// One of your aimed abilities with its ready mark on, and ready to cast; the
// enemies in its sight, each with the point its card aims at.
struct Ready {
    int slot = -1;
    const Aimed* m = nullptr;
    float delay = 0;              // AbilityCastDelay, seconds
    float range = 0;              // AbilityCastRange, units; 0 when it doesn't read
    float damage = 0;             // its Damage now
    bool damage_known = false;
    combat::Target seen[32];
    int n = 0;
};

int ready_slots(const game::World& w, const game::Command& c, const ab::Slot (&slots)[4], Ready (&out)[4]) {
    int n = 0;
    if (!c.has_eye) return 0;
    for (int i = 0; i < 4; ++i) {
        const ab::Slot& sl = slots[i];
        const kit::Ability* a = sl.kit;
        const Assist* as = a ? assist_of(*a) : nullptr;
        if (!a || !as || !as->aimed || !a->aimed() || !sl.entity || !as->aimed->ready) continue;
        if (!values::ready(sl, w.ability_clock)) continue;
        Ready& r = out[n++];
        r = {};
        r.slot = i;
        r.m = as->aimed;
        bool live = false;
        casting::delay_left(sl.entity, w, r.delay, live);
        if (const game::properties::Value v = game::properties::get(sl.entity, "AbilityCastRange"); v && v.v > 0)
            r.range = v.v;
        if (r.m->ready_kills)
            if (const game::properties::Value v = game::properties::get(sl.entity, "Damage"); v && v.v > 0) {
                r.damage = v.v;
                r.damage_known = true;
            }
        combat::Filter flt;
        flt.heroes = true;
        flt.enemies_only = true;
        const int p = r.m->point.get();
        flt.point = p == AimHead ? combat::Point::Head : p == AimPelvis ? combat::Point::Pelvis : combat::Point::Chest;
        combat::want(flt);
        const game::Angles view{c.pitch, c.yaw};
        r.n = combat::sight::filter(w, r.seen, combat::gather(w, c.eye, view, flt, r.seen, 32), flt.point,
                                    {(bool)r.m->visible_only, combat::sight::Without::Refuse});
    }
    return n;
}

// Whether `r`'s cast from `eye` lands on the hero at `index` now: 1 yes, 0
// no, -1 can't tell (its damage or their resist didn't read).
int lands(const game::World& w, V3 eye, const ab::Slot& sl, const Ready& r, int index, bool spirit_known,
          float out_pct, float resist, float barrier, const game::Survival& fate) {
    const combat::Target* t = nullptr;
    for (int k = 0; k < r.n && !t; ++k)
        if (r.seen[k].index == index) t = &r.seen[k];
    if (!t) return 0;   // out of sight
    const casting::Aim aim = casting::aim_for(w, eye, *sl.kit, sl.entity, *t, r.delay);
    if (!aim.ok) return 0;   // out of its projectile's reach, or no direction to them
    if (r.range > 0 && distance(eye, aim.meet) > r.range) return 0;
    if (sl.kit->aim == kit::Aim::Projectile && r.m->visible_only &&
        casting::blocked(w, eye, aim, t->handle, r.delay)) return 0;
    int verdict = 1;
    if (r.m->ready_kills) {
        // Unkillable or a ready save: no hit kills them, whatever it deals.
        if (fate.spared()) return 0;
        if (!r.damage_known || !spirit_known) verdict = -1;
        else if (!combat::kills(combat::spirit_hit(r.damage, out_pct, resist, barrier), w.hero[index].health, 0))
            return 0;
        else if (fate.fate == game::Fate::Unknown) verdict = -1;
    }
    // The costliest last: every way they could move.
    if (r.m->sure && sl.kit->aim == kit::Aim::Projectile) {
        combat::Sure s;
        const char* why = "";
        if (!casting::sure_of(w, eye, sl.entity, *t, aim, r.delay, s, why)) return 0;
    }
    return verdict;
}

void build(const game::World& w, const game::Command& c) {
    MarksLive& L = marks_live.back();
    L = {};
    L.time = now();
    p_spirit.clear();
    if (!w.in_match || !w.local.valid || !w.local.entity || w.local.health <= 0) {
        g_seen = {};
        marks_live.publish();
        return;
    }
    if (!(L.time - w.time >= 0 && L.time - w.time <= .1)) {
        marks_live.publish();
        return;
    }
    ab::Slot slots[4];
    if (!ab::signature(w.local.entity, slots)) {
        p_marks.set("your abilities are unreadable");
        marks_live.publish();
        return;
    }
    static Ready armed[4];
    const int n_ready = ready_slots(w, c, slots, armed);
    const bool any = owl_esp || owl_notify || blow_esp || snipe_esp || n_ready > 0;
    if (!any) {
        g_seen = {};
        p_marks.set("none on");
        marks_live.publish();
        return;
    }
    // What each of yours can do now; -1 / false when you don't hold it.
    const int s_owl = values::slot_of(slots, "ability_guided_arrow");
    if (!owl_notify || s_owl < 0) g_seen = {};
    const int s_blow = values::slot_of(slots, "citadel_ability_shiv_killing_blow");
    const int s_snipe = values::slot_of(slots, "citadel_ability_hornet_snipe");

    float owl_dmg = 0, owl_pct = 0;
    const bool owl_ready = s_owl >= 0 && values::ready(slots[s_owl], w.ability_clock);
    const bool owl = (owl_esp || owl_notify) && s_owl >= 0 && !slots[s_owl].locked &&
                     values::owl(slots[s_owl].entity, owl_dmg, owl_pct);
    values::Blow blow;
    const bool blowing = blow_esp && s_blow >= 0 && values::ready(slots[s_blow], w.ability_clock) &&
                         values::blow(slots[s_blow].entity, blow);
    values::Snipe snipe;
    const bool sniping = snipe_esp && s_snipe >= 0 && !slots[s_snipe].locked &&
                         values::snipe(slots[s_snipe].entity, w, snipe);
    const bool snipe_ready = sniping && !snipe.no_clock && values::ready(slots[s_snipe], snipe.clock);

    float out_pct = 0;
    const bool out_known = combat::outgoing(w.local.entity, out_pct);
    int marked = 0, unknown = 0;
    // The first reason something is unknown, for the probe.
    const char* unknown_why = nullptr;
    const auto note = [&](const char* why) {
        ++unknown;
        if (!unknown_why) unknown_why = why;
    };
    const auto unknown_on = [&](HeroMarks& m, const kit::Ability* kit, const char* why) {
        add(m, kit, kUnknown, "?");
        note(why);
    };
    float closest = INFINITY;
    for (int i = 0; i < w.heroes; ++i) {
        const game::Hero& h = w.hero[i];
        if (!h.enemy || !h.alive || !h.takes_damage || h.dormant || h.health <= 0 || h.max_health <= 0) continue;
        HeroMarks& m = L.hero[L.n];
        m = {};
        m.handle = h.handle;
        const float dist = length(h.origin - w.local.origin);
        const uintptr_t pawn = game::ents::from_handle(h.handle);
        float resist = 0, barrier = 0;
        const bool defense_known = pawn && combat::resist_and_barrier(pawn, resist, barrier);
        const float stat_resist = resist;
        // Your own recent spirit hits on them, when they agree, over the stat.
        if (float taken = 0; defense_known && combat::measured_resist(h, w.local.pawn, now(), taken)) resist = taken;
        const bool spirit_known = out_known && defense_known;
        if (dist < closest) {
            closest = dist;
            if (defense_known)
                p_spirit.set("%s, %.1f m, %.2f%% resist, %.1f barrier, %d HP", h.name, dist / kM, resist, barrier, h.health);
            else p_spirit.set("%s, defense unknown", h.name);
        }
        // Whether a hit can kill them at all (game/survival.h): immune,
        // unkillable, or a ready save leaves them standing.
        const game::Saves saves = game::saves(h, pawn, w.ability_clock);
        const game::Survival spirit = game::survival(h, game::HitKind::Spirit, saves);
        const game::Survival exec = game::survival(h, game::HitKind::Execute, saves);
        const bool spared = spirit.spared();

        if (blowing && dist <= blow.reach && !exec.spared() &&
            marks::executable(h.health, h.max_health, blow.pct, false)) {
            if (exec.dies()) add(m, slots[s_blow].kit, kReady);
            else unknown_on(m, slots[s_blow].kit, exec.why);
        }
        if (owl) {
            const bool near = owl_wide || dist <= owl_range.get() * kM;
            const bool known = spirit_known && h.states.known();
            const int gap = known ? marks::owl_gap(combat::spirit_hit(owl_dmg, out_pct, resist, barrier),
                                                   h.health, h.max_health, owl_pct) : -1;
            int level = marks::owl_level(gap, owl_buffer.get(), owl_ready, known, spared, near);
            // Lethal only when nothing unread could keep them alive.
            if (level == 2 && !spirit.dies()) {
                level = 0;
                if (owl_esp) unknown_on(m, slots[s_owl].kit, spirit.why);
            }
            const bool alert = owl_notify && g_seen.update(h.handle, level, L.time);
            if (level) {
                owl_status(m, slots[s_owl].kit, h.name[0] ? h.name : "Enemy", level, gap,
                           dist / kM, owl_distance, owl_esp, alert);
            } else if (owl_esp && near && (!spirit_known || !h.states.known()))
                note(!spirit_known ? "your amplification or their spirit resist or barrier is unreadable"
                                   : "their states are unreadable");
        }
        if (sniping && !spared && h.states.known() && dist <= std::min(snipe_range.get() * kM, snipe.range)) {
            if (!spirit_known)
                unknown_on(m, slots[s_snipe].kit, "your amplification or their spirit resist or barrier is unreadable");
            else {
                // The same charge the trigger fires at (snipe.cpp): body
                // damage, your margin on top of their health.
                const auto shot = values::estimate(snipe, h, pawn, w.local.pawn, out_pct, stat_resist, barrier,
                                                   snipe_margin.get(), now());
                const bool ready = snipe_ready && shot.lethal &&
                                   marks::scope_ready(snipe.s, snipe.scope_start, snipe.clock, now() - w.time);
                if (!shot.known) unknown_on(m, slots[s_snipe].kit, shot.why);
                // Past a full charge it can't kill: no mark.
                else if (shot.need <= 1)
                    add(m, slots[s_snipe].kit, ready ? kReady : kNotYet, "%.0f%%", shot.need * 100);
            }
        }
        const bool hittable = h.states.known() && !combat::spirit_immune(h);
        for (int k = 0; k < n_ready && hittable; ++k) {
            const ab::Slot& sl = slots[armed[k].slot];
            const int v = lands(w, c.eye, sl, armed[k], i, spirit_known, out_pct, resist, barrier, spirit);
            if (v > 0) add(m, sl.kit, kReady);
            else if (v < 0)
                unknown_on(m, sl.kit, armed[k].m->ready_kills && spirit.fate == game::Fate::Unknown
                                          ? spirit.why
                                          : "a damage value, your amplification or their spirit resist or barrier is unreadable");
        }
        if (m.n) {
            ++L.n;
            ++marked;
        }
    }
    if (unknown) p_marks.set("%d marked; %d unknown, first: %s", marked, unknown, unknown_why);
    else p_marks.set("%d marked", marked);
    marks_live.publish();
}

void on_command(game::Command& c) {
    static double next = 0;
    const double t = now();
    if (t < next) return;
    next = t + .1;
    build(game::world::for_command(), c);
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::combat + 20);

void draw(gfx::Renderer& r) {
    const game::Frame& f = game::frame();
    if (!f.view || !f.world->in_match) return;
    const MarksLive& L = marks_live.acquire();
    if (now() - L.time > .5 || !L.n) return;
    draw_marks(r, f, L);
}
GK_SUBSCRIBE(ev::draw_world, draw, ev::order::last);

} // namespace

void owl_status(HeroMarks& m, const game::kit::Ability* kit, const char* name, int level, int gap,
                float metres, bool distance, bool icon, bool alert) {
    if (!level) return;
    if (icon)
        add(m, kit, level == 2 ? rgb(0xff4848) : rgb(0xffa32c), distance ? "%.0fm" : nullptr, metres);
    if (!alert) return;
    char suffix[24]{};
    if (distance) snprintf(suffix, sizeof suffix, " (%.0f m)", metres);
    if (level == 2) notice::post(notice::Kind::Good, "Owl lethal on %s%s", name, suffix);
    else notice::post(notice::Kind::Info, "Owl on %s%s needs %d more damage", name, suffix, gap);
}

void draw_marks(gfx::Renderer& r, const game::Frame& f, const MarksLive& L) {
    for (int i = 0; i < L.n; ++i) {
        const HeroMarks& m = L.hero[i];
        const game::Hero* h = nullptr;
        for (int k = 0; k < f.world->heroes; ++k)
            if (f.world->hero[k].handle == m.handle) h = &f.world->hero[k];
        if (!h || !h->enemy || !h->alive || !h->takes_damage || h->dormant || combat::spirit_immune(*h)) continue;
        const V3 top = h->has_head ? h->head + V3{0, 0, 26} : h->origin + V3{0, 0, h->maxs.z + 18};
        Point at;
        if (!game::to_screen(f, top, at) || !m.n) continue;
        // One row of tiles centred above the head, each the ability's icon
        // in the mark's colour on the ESP's dark tile; a value under its
        // tile when it has one.
        constexpr float kTile = 22, kGap = 4, kValue = 16;
        bool values = false;
        for (int t = 0; t < m.n; ++t) values |= m.tag[t].value[0] != 0;
        const float row = m.n * kTile + (m.n - 1) * kGap;
        const float x0 = std::round(at.x - row * .5f);
        const float y0 = std::round(at.y - kTile - (values ? kValue : 0));
        for (int t = 0; t < m.n; ++t) {
            const Tag& tag = m.tag[t];
            const Rect tile{x0 + t * (kTile + kGap), y0, kTile, kTile};
            r.rect(expand(tile, 1), rgb(0x000000, .55f), 6);
            r.rect(tile, rgb(0x16181d, .88f), 5);
            r.rect(tile, alpha(tag.color, .7f), 5, 1);
            const Rect glyph{tile.x + 3, tile.y + 3, kTile - 6, kTile - 6};
            bool drawn = false;
            if (tag.kit) {
                const ui::Icon g =
                    ui::art::icon(tag.kit->icon.x, tag.kit->icon.y, tag.kit->icon.w, tag.kit->icon.h, ui::art::Look::Glyph);
                drawn = ui::art::draw(r, glyph, g, tag.color);
            }
            if (!drawn) r.text_centered(tile, "?", tag.color, ui::F_Caption);
            if (tag.value[0]) {
                const Rect under{tile.x - 8, tile.b() + 1, kTile + 16, kValue};
                r.text_centered({under.x + 1, under.y + 1, under.w, under.h}, tag.value, rgb(0x000000, .85f),
                                ui::F_Small);
                r.text_centered(under, tag.value, tag.color, ui::F_Small);
            }
        }
    }
}

} // namespace gk::abilities
