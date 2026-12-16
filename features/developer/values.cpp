// features/developer/values.cpp - your abilities' numbers as the game's own
// evaluator gives them (game/properties), next to the VData's base: where
// spirit power, items and upgrades show.
//
// Once a second on the game's thread: each signature slot's property views,
// live and base. A probe per slot (Abilities / 1..4) and one for the views
// themselves; the log gets the whole list each time a slot's numbers change.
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
Probe p_cast{"Abilities", "Can cast (the game's check)"};

// Each slot as the game's own cast check answers it (game/orders), next to
// the cooldown and charges as read: where they disagree, the check knows a
// requirement the fields don't show.
void can_cast(const game::abilities::Slot (&slots)[4]) {
    if (!game::orders::usable()) {
        p_cast.set("not used: %s", game::orders::status());
        return;
    }
    const float clock = game::world::for_command().clock;
    char text[320];
    int at = 0;
    text[0] = 0;
    for (int s = 0; s < 4 && at >= 0 && at < (int)sizeof text; ++s) {
        const game::abilities::Slot& sl = slots[s];
        const char* name = sl.kit ? sl.kit->name : "?";
        const int o = sl.entity ? game::orders::check(sl.entity) : game::orders::kUnknown;
        char words[48];
        game::orders::words(o, words, sizeof words);
        at += snprintf(text + at, sizeof text - at, "%s%.12s: %s (%d), cooldown %.1f s, charges %d", s ? "; " : "", name,
                       words, o, sl.known ? sl.remaining(clock) : -1.f, sl.charges);
    }
    p_cast.set("%s", text);
}
double g_next = 0;
char g_last[4][512];
char g_last_miss[256];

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
    if (miss[0] && std::strcmp(miss, g_last_miss) != 0) GK_WARN("[ability values] formula apart: %s", miss);
    std::memcpy(g_last_miss, miss, sizeof miss);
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
        return;
    }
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
        if (std::strcmp(text, g_last[s]) != 0) {
            GK_INFO("[ability values] slot %d %s", s + 1, text);
            std::memcpy(g_last[s], text, sizeof text);
        }
    }
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::late);

} // namespace
} // namespace gk::developer
