// features/abilities/marks.cpp - the kill marks a hero's card draws over
// enemies: the ultimate's own icon above their head when it would kill them,
// each behind its own switch on the card; green when you can do it now,
// yellow when it would but not yet:
//   Guided Owl: enemies the hit kills, or its T3 execute after the hit
//     finishes, in range or map-wide; yellow while the ultimate cools down;
//     and a notice when one becomes lethal while it is ready;
//   Killing Blow: while ready, enemies under its health threshold within its
//     leap;
//   Assassinate: the charge that kills them under the icon ("62%"); yellow
//     until you are scoped with the ultimate ready and charged that far (the
//     charge Trigger fires at); none when a full charge doesn't kill.
// An enemy that can't be hurt now gets none. A grey icon with "?" is a mark
// whose numbers didn't read.
// Spirit damage goes through combat/damage (your amplification, their
// resist, their barrier). Their resist is the client's figure; whether it
// holds an enemy's item resist is unproven (CLAUDE.md, Enemy resist).
// Killing Blow's needs only their health.
//
// Built on the game's thread ten times a second (the evaluator and the stat
// calculator are calls into the game); drawn on the render thread.
#include "core/clock.h"
#include "core/mem.h"
#include "features/abilities/hero_values.h"
#include "features/abilities/marks_live.h"
#include "features/abilities/settings.h"
#include "features/combat/damage.h"
#include "features/esp/marks.h"
#include "game/command.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/frame.h"
#include "game/properties.h"
#include "game/states.h"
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
constexpr float kM = game::properties::kUnitsPerMetre;

// One meaning each: green, do it now; yellow, it would but not yet (still
// charging, or on cooldown); grey, its numbers didn't read.
const Color kReady = rgb(0x5ee07a);
const Color kNotYet = rgb(0xffd166);
const Color kUnknown = rgb(0xb8c0cc, .8f);

Probe p_marks{"Abilities", "Marks"};

// Owl notices: who was lethal last time, and when each was last announced.
struct Seen { uint32_t handle; bool lethal; double said; };
Seen g_seen[game::kMaxHeroes];
int g_seen_n = 0;

Seen& seen(uint32_t handle) {
    for (int i = 0; i < g_seen_n; ++i) if (g_seen[i].handle == handle) return g_seen[i];
    if (g_seen_n < game::kMaxHeroes) {
        g_seen[g_seen_n] = {handle, false, -1e9};
        return g_seen[g_seen_n++];
    }
    static Seen spare;
    spare = {handle, false, -1e9};
    return spare;
}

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

void build(const game::World& w) {
    MarksLive& L = marks_live.back();
    L = {};
    L.time = now();
    const bool any = owl_esp || owl_notify || blow_esp || snipe_esp;
    if (!any || !w.in_match || !w.local.valid || !w.local.entity) {
        marks_live.publish();
        return;
    }
    ab::Slot slots[4];
    if (!ab::signature(w.local.entity, slots)) {
        p_marks.set("your abilities are unreadable");
        marks_live.publish();
        return;
    }
    // What each of yours can do now; -1 / false when you don't hold it.
    const int s_owl = values::slot_of(slots, "ability_guided_arrow");
    const int s_blow = values::slot_of(slots, "citadel_ability_shiv_killing_blow");
    const int s_snipe = values::slot_of(slots, "citadel_ability_hornet_snipe");

    float owl_dmg = 0, owl_pct = 0;
    const bool owl_ready = s_owl >= 0 && values::ready(slots[s_owl], w.clock);
    const bool owl = (owl_esp || owl_notify) && s_owl >= 0 && !slots[s_owl].locked &&
                     values::owl(slots[s_owl].entity, owl_dmg, owl_pct);
    values::Blow blow;
    const bool blowing = blow_esp && s_blow >= 0 && values::ready(slots[s_blow], w.clock) &&
                         values::blow(slots[s_blow].entity, blow);
    values::Snipe snipe;
    const bool sniping = snipe_esp && s_snipe >= 0 && !slots[s_snipe].locked &&
                         values::snipe(slots[s_snipe].entity, w.clock, snipe);
    const bool snipe_ready = sniping && values::ready(slots[s_snipe], w.clock);

    float out_pct = 0;
    const bool out_known = combat::outgoing(w.local.entity, out_pct);
    int marked = 0, unknown = 0;
    for (int i = 0; i < w.heroes; ++i) {
        const game::Hero& h = w.hero[i];
        if (!h.enemy || !h.alive || h.dormant || h.health <= 0 || h.max_health <= 0) continue;
        HeroMarks& m = L.hero[L.n];
        m = {};
        m.handle = h.handle;
        const float dist = length(h.origin - w.local.origin);
        const uintptr_t pawn = game::ents::from_handle(h.handle);
        float resist = 0, barrier = 0;
        const bool spirit_known = out_known && pawn && combat::resist_and_barrier(pawn, resist, barrier);
        const bool immune = !h.states.known() || h.states.has(game::states::invulnerable) ||
                            h.states.has(game::states::tech_invulnerable) ||
                            h.states.has(game::states::no_incoming_damage);

        if (blowing && dist <= blow.reach && marks::executable(h.health, h.max_health, blow.pct, immune))
            add(m, slots[s_blow].kit, kReady);
        if (owl) {
            const bool near = owl_wide || dist <= owl_range.get() * kM;
            bool lethal = false;
            if (spirit_known) {
                const marks::Owl o = marks::owl(combat::spirit_hit(owl_dmg, out_pct, resist, barrier), h.health,
                                                h.max_health, owl_pct,
                                                !h.states.known() || h.states.has(game::states::invulnerable), 0);
                lethal = o.kills || o.executes;
                if (owl_esp && near && lethal) add(m, slots[s_owl].kit, owl_ready ? kReady : kNotYet);
            } else if (owl_esp && near) {
                add(m, slots[s_owl].kit, kUnknown, "?");
                ++unknown;
            }
            Seen& s = seen(h.handle);
            if (owl_notify && owl_ready && lethal && !s.lethal && L.time - s.said > 10) {
                notice::post(notice::Kind::Good, "Guided Owl is lethal on %s", h.name[0] ? h.name : "an enemy");
                s.said = L.time;
            }
            s.lethal = lethal;
        }
        if (sniping && !immune && dist <= std::min(snipe_range.get() * kM, snipe.range)) {
            if (!spirit_known) { add(m, slots[s_snipe].kit, kUnknown, "?"); ++unknown; }
            else {
                // The same charge the trigger fires at (snipe.cpp): body
                // damage, your margin on top of their health.
                marks::Snipe s = snipe.s;
                s.damage = marks::snipe_damage(s.damage, snipe.low_bonus, snipe.low_pct, h.health, h.max_health);
                const float need = std::max(
                    marks::charge_needed(s, false, out_pct, resist, barrier, h.health, snipe_margin.get()),
                    s.min_charge);
                const bool ready = snipe_ready && snipe.scope_start != 0 && snipe.charge >= need;
                // Past a full charge it can't kill: no mark.
                if (need <= 1) add(m, slots[s_snipe].kit, ready ? kReady : kNotYet, "%.0f%%", need * 100);
            }
        }
        if (m.n) {
            ++L.n;
            ++marked;
        }
    }
    p_marks.set("%d marked%s%s", marked, unknown ? "; spirit resist or barrier unreadable on " : "",
                unknown ? "some" : "");
    marks_live.publish();
}

void on_command(game::Command&) {
    static double next = 0;
    const double t = now();
    if (t < next) return;
    next = t + .1;
    build(game::world::for_command());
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

void draw_marks(gfx::Renderer& r, const game::Frame& f, const MarksLive& L) {
    for (int i = 0; i < L.n; ++i) {
        const HeroMarks& m = L.hero[i];
        const game::Hero* h = nullptr;
        for (int k = 0; k < f.world->heroes; ++k)
            if (f.world->hero[k].handle == m.handle) h = &f.world->hero[k];
        if (!h || !h->alive || h->dormant) continue;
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
