#include "game/survival.h"
#include "game/items.h"
#include "game/kit.h"
#include "game/modifiers.h"
#include "game/server.h"
#include "game/states.h"
#include <atomic>
#include <cstring>

namespace gk::game {
namespace {

int8_t holds(const Hero& h, uint32_t token) {
    if (h.items < 0) return -1;
    for (int i = 0; i < h.items && i < Hero::kMaxItems; ++i)
        if (h.item[i] == token) return 1;
    return 0;
}

// Held and ready: the server's item. -1 when held and its readiness can't
// be read, or the items are unread. "Not held" is sure once the player
// data's item list was read (sent for every player, in any match), or with
// the match server in this process; else the client may simply lack the
// enemy's item entity.
int8_t ready_item(const Hero& h, const items::Item* it) {
    if (!it) return 0;   // not in this build's shop table
    const int8_t held = holds(h, it->id);
    if (held == 0 && !h.items_listed && !server::ready()) return -1;
    if (held <= 0) return held;
    return (int8_t)server::item_ready(h.handle, it->id);
}

int8_t has(uintptr_t pawn, const char* cls) { return pawn ? (int8_t)modifiers::has(pawn, cls) : int8_t(-1); }

constexpr const char* kRevive = "ability_frank_revive";

std::atomic<const Saves*> g_fake{nullptr};

} // namespace

void fake_saves(const Saves* s) { g_fake.store(s, std::memory_order_release); }

Saves saves(const Hero& h, uintptr_t pawn, float clock) {
    if (const Saves* f = g_fake.load(std::memory_order_acquire)) return *f;
    Saves s;
    s.cheat_death_immunity = has(pawn, "CModifier_CheatDeathImmunity");
    s.mistletoe = has(pawn, "CCitadel_Modifier_Mistletoe_Link");
    static const items::Item* const cheat_death = items::by_name("upgrade_cheat_death");
    static const items::Item* const miracle = items::by_name("upgrade_christmas_miracle");
    s.cheat_death = ready_item(h, cheat_death);
    s.miracle = ready_item(h, miracle);
    // Victor's ultimate is passive: ready is trained and off cooldown, read
    // from the player data like every ultimate.
    const abilities::Slot& ult = h.slot[3];
    const kit::Hero* k = kit::hero_named(h.name);
    const bool victor = (ult.kit && !std::strcmp(ult.kit->id, kRevive)) || (k && !std::strcmp(k->code, "frank"));
    if (!victor) s.revive = 0;
    else if (!ult.known) s.revive = -1;
    else s.revive = !ult.locked && ult.remaining(clock) <= 0 ? 1 : 0;
    return s;
}

bool bullet_immune(const Hero& h) {
    namespace st = states;
    const auto& s = h.states;
    return s.known() && (s.has(st::invulnerable) || s.has(st::bullet_invulnerable) || s.has(st::ignore_bullets) ||
                         s.has(st::out_of_game) || s.has(st::no_incoming_damage));
}

bool spirit_immune(const Hero& h) {
    namespace st = states;
    const auto& s = h.states;
    return s.known() && (s.has(st::invulnerable) || s.has(st::tech_invulnerable) ||
                         s.has(st::tech_damage_invulnerable) || s.has(st::untargetable) || s.has(st::out_of_game) ||
                         s.has(st::no_incoming_damage));
}

bool execute_immune(const Hero& h) {
    namespace st = states;
    const auto& s = h.states;
    return s.known() && (s.has(st::invulnerable) || s.has(st::tech_invulnerable) || s.has(st::no_incoming_damage) ||
                         s.has(st::out_of_game));
}

Survival survival(const Hero& h, HitKind kind, const Saves& s) {
    namespace st = states;
    const auto is = [](Fate f, const char* why) { return Survival{f, why}; };
    if (!h.states.known()) return is(Fate::Unknown, "their states are unreadable");
    if (!h.takes_damage) return is(Fate::CantDie, "nothing can hurt them now");
    const bool immune = kind == HitKind::Bullet ? bullet_immune(h)
                      : kind == HitKind::Spirit ? spirit_immune(h) : execute_immune(h);
    if (immune) return is(Fate::CantDie, kind == HitKind::Bullet ? "bullets can't hurt them now"
                                                                 : "abilities can't hurt them now");
    if (h.states.has(st::unkillable) || h.states.has(st::unkillable_hidden))
        return is(Fate::CantDie, "they can't be killed now");
    if (s.cheat_death_immunity == 1) return is(Fate::CantDie, "Cheat Death just saved them");
    if (s.cheat_death == 1) return is(Fate::Saved, "Cheat Death is ready");
    if (s.miracle == 1) return is(Fate::Saved, "Christmas Miracle is ready");
    if (s.revive == 1) return is(Fate::Saved, "Shocking Reanimation is ready");
    if (s.mistletoe == 1) return is(Fate::Unknown, "a Mistletoe link may save them");
    if (s.cheat_death_immunity < 0 || s.mistletoe < 0) return is(Fate::Unknown, "their modifiers are unreadable");
    if (s.cheat_death < 0) return is(Fate::Unknown, "whether their Cheat Death is ready is unknown");
    if (s.miracle < 0) return is(Fate::Unknown, "whether their Christmas Miracle is ready is unknown");
    if (s.revive < 0) return is(Fate::Unknown, "whether Shocking Reanimation is ready is unknown");
    return is(Fate::Dies, "");
}

const char* fate_name(Fate f) {
    switch (f) {
    case Fate::Dies: return "dies";
    case Fate::CantDie: return "cant_die";
    case Fate::Saved: return "saved";
    case Fate::Unknown: return "unknown";
    }
    return "unknown";
}

} // namespace gk::game
