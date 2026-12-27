#include "game/souls.h"
#include "core/log.h"
#include "core/mem.h"
#include "game/enums.h"
#include "game/fields.h"
#include "game/particles.h"
#include "game/souls.generated.h"
#include "platform/event.h"
#include "platform/probe.h"
#include <windows.h>
#include <cmath>

namespace gk::game::souls {
namespace {

inline enums::Value g_unsecured{"ECurrencyType::", "EDeathPenaltyGold", 3};
inline enums::Value g_currencies{"ECurrencyType::", "ECurrencyCount", 6};

// One pawn's carry particle: its slot while made, the last pile it showed.
struct Carry {
    int entity = -1;
    uint32_t index = 0;
    bool live = false;
    Pile pile;
    uint64_t made = 0;   // the order it was made in, for reusing the oldest record
};
constexpr int kCarries = 64;

SRWLOCK g_lock = SRWLOCK_INIT;
Carry g_carry[kCarries];
uint64_t g_made = 0;
bool g_told = false;

Probe p_souls{"Game", "Unsecured souls"};

uint64_t carry_hash() {
    static const uint64_t h = particles::hash(data::kCarryParticle);
    return h;
}

// Under the lock.
Carry* by_entity(int entity) {
    for (Carry& c : g_carry)
        if (c.entity == entity) return &c;
    return nullptr;
}
Carry* live_slot(uint32_t index) {
    for (Carry& c : g_carry)
        if (c.live && c.index == index) return &c;
    return nullptr;
}
void end(Carry& c) {
    c.live = false;
    c.pile = {};
}

void report() {
    const Counts n = counts();
    p_souls.set("%d heroes carry, %d known; %d made since loading", n.carried, n.known, n.made);
}

void on_update(const particles::Update& u) { apply(u); }
GK_SUBSCRIBE(particles::on_update, on_update, 0);

} // namespace

Pile from_point(float x) {
    using namespace data;
    if (!std::isfinite(x) || x < kPointLo - .001f || x > kPointHi + .001f) return {};
    if (x >= kPointHi) return {Known::AtLeast, (int)kPileHi};
    const float t = (x - kPointLo) / (kPointHi - kPointLo);
    return {Known::Exact, (int)std::lround(kPileLo + t * (kPileHi - kPileLo))};
}

int bag_minimum(int minutes) { return data::kDropMin + data::kDropPerMinute * (minutes > 0 ? minutes : 0); }

Pile drop(Pile pile, int balance, int minutes) {
    if (pile.known == Known::No || balance < 0 || minutes < 0) return {};
    Pile d = pile;
    if (balance <= pile.souls) d = {Known::Exact, balance};
    if (d.known == Known::Exact && d.souls <= bag_minimum(minutes)) d.souls = 0;
    return d;
}

float bag_radius(float scale) { return data::kBagRadius * scale; }

Pile carried(int entity) {
    if (entity < 0) return {};
    AcquireSRWLockShared(&g_lock);
    Pile p;
    for (const Carry& c : g_carry)
        if (c.entity == entity && c.live) { p = c.pile; break; }
    ReleaseSRWLockShared(&g_lock);
    return p;
}

Pile own(uintptr_t pawn) {
    const int slot = g_unsecured.get();
    if (!pawn || !fields::pawn::currencies.usable() || !g_unsecured.usable() || !g_currencies.usable() || slot < 0 ||
        slot >= g_currencies.get())
        return {};
    int32_t v = -1;
    if (!mem::read(pawn + fields::pawn::currencies + (uintptr_t)slot * 4, &v, sizeof v) || v < 0 || v > 1000000) return {};
    return {Known::Exact, v};
}

void apply(const particles::Update& u) {
    using particles::Kind;
    bool changed = false;
    AcquireSRWLockExclusive(&g_lock);
    switch (u.kind) {
    case Kind::Create: {
        // A slot made again ends whatever held it.
        if (Carry* old = live_slot(u.index)) {
            end(*old);
            changed = true;
        }
        const int entity = u.entity >= 0 ? u.entity : u.modifiers;
        if (u.name != carry_hash() || entity < 0) break;
        Carry* c = by_entity(entity);
        if (!c) {
            c = &g_carry[0];
            for (Carry& k : g_carry)
                if (k.made < c->made) c = &k;
        }
        *c = {entity, u.index, true, {}, ++g_made};
        changed = true;
        if (!g_told) {
            g_told = true;
            GK_INFO("[souls] the carry particle reaches this client (entity %d): unsecured souls are read from it", entity);
        }
        break;
    }
    case Kind::Position:
        if (u.point != 1) break;
        if (Carry* c = live_slot(u.index)) {
            changed = c->pile.known == Known::No;
            c->pile = from_point(u.position.x);
        }
        break;
    case Kind::Destroy:
    case Kind::Release:
        if (Carry* c = live_slot(u.index)) {
            end(*c);
            changed = true;
        }
        break;
    case Kind::Involving:
    case Kind::Named:
        if (u.entity < 0 || (u.kind == Kind::Named && u.name != carry_hash())) break;
        if (Carry* c = by_entity(u.entity); c && c->live) {
            end(*c);
            changed = true;
        }
        break;
    default: break;
    }
    ReleaseSRWLockExclusive(&g_lock);
    if (changed) report();
}

void clear() {
    AcquireSRWLockExclusive(&g_lock);
    for (Carry& c : g_carry) c = {};
    g_made = 0;
    ReleaseSRWLockExclusive(&g_lock);
}

Counts counts() {
    Counts n{};
    AcquireSRWLockShared(&g_lock);
    for (const Carry& c : g_carry) {
        n.carried += c.live;
        n.known += c.live && c.pile.known != Known::No;
    }
    n.made = (int)g_made;
    ReleaseSRWLockShared(&g_lock);
    return n;
}

} // namespace gk::game::souls
