// features/developer/values.cpp - your abilities' numbers as the game's own
// evaluator gives them (game/properties), next to the VData's base: where
// spirit power, items and upgrades show.
//
// Once a second on the game's thread: each signature slot's property views,
// live and base. A probe per slot (Abilities / 1..4) and one for the views
// themselves. Routine changes stay in the probes.
//
// The formula check: the same values computed the way another hero's are
// (game/properties' formula, with no ability entity) on your own hero, next
// to the evaluator's. Where they agree, the formula gives other heroes what
// their own client would; where they don't, the log names the value.
#include "core/clock.h"
#include "core/log.h"
#include "core/mem.h"
#include "game/abilities.h"
#include "game/command.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/kit.h"
#include "game/local.h"
#include "game/modifier_values.h"
#include "game/orders.h"
#include "game/properties.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gk::developer {
namespace {

namespace pr = game::properties;

Probe p_views{"Abilities", "Property views"};
Probe p_slot[4] = {{"Abilities", "Slot 1"}, {"Abilities", "Slot 2"}, {"Abilities", "Slot 3"}, {"Abilities", "Slot 4"}};
Probe p_formula{"Abilities", "Formula check"};
Probe p_cast[4] = {{"Abilities", "Can cast, slot 1"}, {"Abilities", "Can cast, slot 2"},
                   {"Abilities", "Can cast, slot 3"}, {"Abilities", "Can cast, slot 4"}};
Probe p_terms{"Abilities", "Damage terms"};

// One term as read, or why not.
template <size_t N> void term(char (&to)[N], game::modifier_values::Read r, float v) {
    using game::modifier_values::Read;
    switch (r) {
    case Read::Ok: snprintf(to, N, "%.3f", v); return;
    case Read::NotFound: snprintf(to, N, "not found"); return;
    case Read::Filtered: snprintf(to, N, "filtered for prediction"); return;
    case Read::Unreadable: break;
    }
    snprintf(to, N, "unreadable");
}

// Your own two damage terms as the game sums them (game/modifier_values):
// your ALL_DAMAGE_MULTIPLIER for a hit of no ability on no one, and what
// your ALL_DAMAGE_TAKEN_REDUCTION leaves past your barrier of such a hit on
// you. No damage in either: the hit is only named.
void damage_terms(uintptr_t pawn) {
    namespace mv = game::modifier_values;
    if (!mv::searched()) return;
    if (!mv::ready()) {
        p_terms.set("not used: %s", mv::status());
        return;
    }
    mv::Hit hit;
    hit.attacker = pawn;
    float multiplier = 0, left = 0;
    char a[32], b[32];
    term(a, mv::damage_multiplier(hit, 0, multiplier), multiplier);
    hit.target = pawn;
    term(b, mv::damage_left(hit, 0, left), left);
    p_terms.set("your damage x %s; damage you take past the barrier x %s", a, b);
}

// Each slot as the game's own cast check answers it (game/orders), next to
// the cooldown and charges as read: where they disagree, the check knows a
// requirement the fields don't show.
void can_cast(const game::abilities::Slot (&slots)[4]) {
    if (!game::orders::usable()) {
        p_cast[0].set("not used: %s", game::orders::status());
        for (int s = 1; s < 4; ++s) p_cast[s].clear();
        return;
    }
    const float clock = game::world::for_command().ability_clock;
    for (int s = 0; s < 4; ++s) {
        const game::abilities::Slot& sl = slots[s];
        const int o = sl.entity ? game::orders::check(sl.entity) : game::orders::kUnknown;
        char words[48];
        game::orders::words(o, words, sizeof words);
        // The trained bit two ways: the entity's m_nUpgradeInfo (what the
        // check reads) and the controller's player data (the HUD's).
        const uint16_t own = sl.entity ? mem::rv<uint16_t>(sl.entity + game::fields::ability::upgrade_info.get() + 2) : 0;
        const uintptr_t controller = game::ents::from_handle(
            mem::rv<uint32_t>(game::local::get().pawn + game::fields::pawn::controller.get()));
        const uint32_t player = sl.kit && controller ? pr::upgrade_info(controller, pr::ability_id(sl.kit->id)) >> 16 : 0;
        p_cast[s].set("%.16s: %s (%d); cd %.1f s, charges %d, bits %X/%X%s", sl.kit ? sl.kit->name : "?", words, o,
                      sl.known ? sl.remaining(clock) : -1.f, sl.charges, own, player, sl.locked ? ", locked" : "");
    }
}
double g_next = 0;
bool g_mismatch = false;
double g_next_warning = 0;

bool same(float a, float b) { return std::fabs(a - b) <= 1e-3f * std::fmax(1.f, std::fabs(b)); }

// Your abilities' views, each computed again by the formula.
void formula_check(uintptr_t pawn, const game::abilities::Slot (&slots)[4]) {
    if (!pr::formula_ready()) {
        p_formula.set("not used: %s", pr::formula_status());
        return;
    }
    const uintptr_t controller = game::ents::from_handle(mem::rv<uint32_t>(pawn + game::fields::pawn::controller));
    int compared = 0, agree = 0;
    char miss[256] = "";
    for (const game::abilities::Slot& sl : slots) {
        if (!sl.entity || !sl.kit) continue;
        const uint32_t id = pr::ability_id(sl.kit->id);
        pr::Entry e[32];
        const int n = pr::list(sl.entity, e, 32);
        for (int i = 0; i < n; ++i) {
            if (!e[i].value.live()) continue;
            const pr::Value f = pr::formula(pawn, controller, id, e[i].name);
            if (f.source != pr::Source::Formula) continue;
            ++compared;
            if (same(f.v, e[i].value.v)) ++agree;
            else if (!miss[0])
                snprintf(miss, sizeof miss, "%s %s: evaluator %g, formula %g", sl.kit->name, e[i].name, e[i].value.v, f.v);
        }
    }
    if (!compared) {
        p_formula.set("nothing to compare yet");
        return;
    }
    p_formula.set("%d of %d values agree%s%s", agree, compared, miss[0] ? ". First apart: " : "", miss);
    // Probes carry changing values. Log only the onset of disagreement.
    if (miss[0] && !g_mismatch && now() >= g_next_warning) {
        GK_WARN("[ability values] formula apart: %s", miss);
        g_next_warning = now() + 60;
    }
    g_mismatch = miss[0] != 0;
}

void on_command(game::Command&) {
    const double t = gk::now();
    if (t < g_next) return;
    g_next = t + 1;
    if (!pr::searched()) return;
    const int views = pr::view_count();
    if (views < 0) {
        p_views.set("not used: %s", pr::status());
        return;
    }
    p_views.set("%d views", views);
    const uintptr_t pawn = game::local::get().pawn;
    game::abilities::Slot slots[4];
    if (!pawn || !game::abilities::signature(pawn, slots)) {
        for (Probe& p : p_slot) p.clear();
        p_formula.clear();
        p_terms.clear();
        return;
    }
    damage_terms(pawn);
    formula_check(pawn, slots);
    can_cast(slots);
    for (int s = 0; s < 4; ++s) {
        const game::abilities::Slot& sl = slots[s];
        if (!sl.entity) { p_slot[s].set("no ability entity"); continue; }
        pr::Entry e[32];
        const int n = pr::list(sl.entity, e, 32);
        char text[512];
        int at = snprintf(text, sizeof text, "%s:", sl.kit ? sl.kit->name : "?");
        int live = 0, above = 0;
        for (int i = 0; i < n && at < (int)sizeof text - 1; ++i) {
            float b = 0;
            const bool has_base = pr::base(sl.entity, e[i].name, b);
            live += e[i].value.live();
            if (!e[i].value) {
                at += snprintf(text + at, sizeof text - at, " %s ?", e[i].name);
                continue;
            }
            const bool differs = has_base && std::fabs(e[i].value.v - b) > 1e-3f * std::fmax(1.f, std::fabs(b));
            above += differs;
            if (differs) at += snprintf(text + at, sizeof text - at, " %s %g (base %g)", e[i].name, e[i].value.v, b);
            else at += snprintf(text + at, sizeof text - at, " %s %g", e[i].name, e[i].value.v);
        }
        if (!n) snprintf(text + at, sizeof text - at, " no views");
        p_slot[s].set("%d views, %d live, %d off base. %s", n, live, above, text);
    }
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::late);

} // namespace
} // namespace gk::developer
