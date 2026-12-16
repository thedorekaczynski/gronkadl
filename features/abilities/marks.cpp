// features/abilities/marks.cpp - the marks a hero's card draws over enemies,
// each behind its own switch on the card:
//   Sleep Dagger: "Dagger kills" on enemies in range a ready dagger kills;
//   Guided Owl: "Owl kills" / "Owl executes" (the T3 execute after the hit),
//     in range or map-wide, and a notice when one becomes lethal while the
//     ultimate is ready;
//   Killing Blow: "Execute" on enemies under its health threshold within
//     its leap;
//   Assassinate: the charge that kills them;
//   Stone Form: "In reach" on enemies it can land on from where you are.
// Spirit damage goes through combat/damage (your amplification, their
// resist, their barrier). Their resist is the client's figure, which is
// unproven for items: a mark built on it ends in "?". Killing Blow's needs
// only their health, so it doesn't.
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

const Color kKill = rgb(0xff5d5d);
const Color kExecute = rgb(0xff8a3d);
const Color kReach = rgb(0x5ad6c8);
const Color kCharge = rgb(0xffd166);
const Color kNoKill = rgb(0xb8c0cc, .8f);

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

void add(HeroMarks& m, Color c, const char* fmt, ...) {
    if (m.n >= 4) return;
    Tag& t = m.tag[m.n++];
    va_list a;
    va_start(a, fmt);
    vsnprintf(t.text, sizeof t.text, fmt, a);
    va_end(a);
    t.color = c;
}

float ground_distance(V3 a, V3 b) { return std::hypot(a.x - b.x, a.y - b.y); }

void build(const game::World& w) {
    MarksLive& L = marks_live.back();
    L = {};
    L.time = now();
    const bool any = dagger_esp || owl_esp || owl_notify || blow_esp || snipe_esp || stone_reach;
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
    const int s_dagger = values::slot_of(slots, "ability_sleep_dagger");
    const int s_owl = values::slot_of(slots, "ability_guided_arrow");
    const int s_blow = values::slot_of(slots, "citadel_ability_shiv_killing_blow");
    const int s_snipe = values::slot_of(slots, "citadel_ability_hornet_snipe");
    const int s_stone = values::slot_of(slots, "citadel_ability_tengu_stone_form");

    float dagger_dmg = 0, owl_dmg = 0, owl_pct = 0;
    const bool dagger = dagger_esp && s_dagger >= 0 && values::ready(slots[s_dagger], w.clock) &&
                        values::dagger(slots[s_dagger].entity, dagger_dmg);
    const bool owl_ready = s_owl >= 0 && values::ready(slots[s_owl], w.clock);
    const bool owl = (owl_esp || owl_notify) && s_owl >= 0 && !slots[s_owl].locked &&
                     values::owl(slots[s_owl].entity, owl_dmg, owl_pct);
    values::Blow blow;
    const bool blowing = blow_esp && s_blow >= 0 && values::ready(slots[s_blow], w.clock) &&
                         values::blow(slots[s_blow].entity, blow);
    values::Snipe snipe;
    const bool sniping = snipe_esp && s_snipe >= 0 && !slots[s_snipe].locked &&
                         values::snipe(slots[s_snipe].entity, w.clock, snipe);
    values::Stone stone;
    bool in_stone = false;
    if (s_stone >= 0 && game::fields::stone_form::in_stone.usable())
        in_stone = mem::rv<uint8_t>(slots[s_stone].entity + game::fields::stone_form::in_stone) == 1;
    const bool reaching = stone_reach && s_stone >= 0 && !in_stone && values::ready(slots[s_stone], w.clock) &&
                          values::stone(slots[s_stone].entity, stone);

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
            add(m, kExecute, "Execute");
        if (dagger && dist <= dagger_range.get() * kM) {
            if (!spirit_known) { add(m, kNoKill, "Dagger: unknown"); ++unknown; }
            else if (combat::kills(combat::spirit_hit(dagger_dmg, out_pct, resist, barrier), h.health,
                                   dagger_margin.get()))
                add(m, kKill, "Dagger kills?");
        }
        if (owl) {
            const bool near = owl_wide || dist <= owl_range.get() * kM;
            bool lethal = false;
            if (spirit_known) {
                const marks::Owl o = marks::owl(combat::spirit_hit(owl_dmg, out_pct, resist, barrier), h.health,
                                                h.max_health, owl_pct,
                                                !h.states.known() || h.states.has(game::states::invulnerable), 0);
                lethal = o.kills || o.executes;
                if (owl_esp && near && lethal) add(m, kKill, o.kills ? "Owl kills?" : "Owl executes?");
            } else if (owl_esp && near) {
                add(m, kNoKill, "Owl: unknown");
                ++unknown;
            }
            Seen& s = seen(h.handle);
            if (owl_notify && owl_ready && lethal && !s.lethal && L.time - s.said > 10) {
                notice::post(notice::Kind::Good, "Guided Owl is lethal on %s", h.name[0] ? h.name : "an enemy");
                s.said = L.time;
            }
            s.lethal = lethal;
        }
        if (sniping && dist <= std::min(snipe_range.get() * kM, snipe.range)) {
            if (!spirit_known) { add(m, kNoKill, "Kill: unknown"); ++unknown; }
            else {
                marks::Snipe s = snipe.s;
                s.damage = marks::snipe_damage(s.damage, snipe.low_bonus, snipe.low_pct, h.health, h.max_health);
                const float need = marks::charge_needed(s, false, out_pct, resist, barrier, h.health, snipe_margin.get());
                if (need <= s.min_charge) add(m, kKill, "Kills scoped?");
                else if (need <= 1) add(m, kCharge, "Kill at %.0f%%?", need * 100);
                else add(m, kNoKill, "No kill");
            }
        }
        if (reaching) {
            const float drop = w.local.origin.z - h.origin.z;
            const float r = marks::reach(stone.flight, drop) + stone.radius;
            if (ground_distance(h.origin, w.local.origin) <= r) add(m, kReach, "In reach");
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
        if (!game::to_screen(f, top, at)) continue;
        // Stacked upward from above the head, each a small pill.
        float y = std::round(at.y);
        for (int t = 0; t < m.n; ++t) {
            const Tag& tag = m.tag[t];
            const float w = r.text_width(tag.text, ui::F_Small) + 12, hgt = 17;
            const Rect pill{std::round(at.x - w * .5f), y - hgt, std::round(w), hgt};
            r.rect(pill, rgb(0x0b0e14, .78f), 8);
            r.rect(pill, alpha(tag.color, .55f), 8, 1);
            r.text({pill.x + 6, pill.y + 2}, tag.text, tag.color, ui::F_Small);
            y -= hgt + 3;
        }
    }
}

} // namespace gk::abilities
