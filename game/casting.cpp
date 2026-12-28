#include "game/casting.h"
#include "core/mem.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/properties.h"
#include "game/server.h"
#include "game/threats.h"
#include <algorithm>
#include <cmath>

namespace gk::game::casting {
namespace {
namespace F = fields::server;
namespace C = fields::server::cast;

bool fine(float v) { return std::isfinite(v); }

// When it goes off, for ordering: the delay's end, else now for one under way.
float soonest(const Cast& c) {
    const float end = c.delay_end();
    return end >= 0 ? end : c.now;
}
} // namespace

bool read(uint32_t pawn, uint32_t ability, int slot, const kit::Ability* kit, Cast& out) {
    out = {};
    if (!ability || !server::ready()) return false;
    const schema::Offset* need[] = {&C::channelling, &C::in_delay, &C::completed, &C::channel_start, &C::delay_start,
                            &C::delay_scale};
    for (const schema::Offset* o : need)
        if (!o->usable()) return false;
    const uintptr_t e = server::from_handle(ability);
    if (!e) return false;
    out.pawn = pawn;
    out.handle = ability;
    out.slot = slot;
    out.kit = kit;
    out.id = kit ? properties::ability_id(kit->id) : 0;
    out.now = server::time();
    out.in_delay = mem::rv<uint8_t>(e + C::in_delay) != 0;
    out.channelling = mem::rv<uint8_t>(e + C::channelling) != 0;
    out.delay_start = mem::rv<float>(e + C::delay_start);
    out.channel_start = mem::rv<float>(e + C::channel_start);
    out.completed = mem::rv<float>(e + C::completed);
    if (!fine(out.now) || !fine(out.delay_start) || !fine(out.channel_start) || !fine(out.completed)) return false;
    // A hit that lands a while after the cast keeps it under way until then.
    const threats::Threat* t = out.id ? threats::by_token(out.id) : nullptr;
    if (t && t->spot()) out.recent = std::max(out.recent, t->after + .25f);
    // Its delay and channel only matter to a cast under way.
    if (!out.under_way()) return true;
    if (t && t->spot()) out.has_target = server::cast_point(ability, out.target);
    if (const uintptr_t vd = server::vdata(e)) {
        float d = 0, ch = 0;
        if (server::property(vd, "AbilityCastDelay", d) && d >= 0) {
            const float scale = mem::rv<float>(e + C::delay_scale);
            out.delay = scale > 0 && fine(scale) ? d / scale : d;
        }
        if (server::property(vd, "AbilityChannelTime", ch) && ch >= 0) out.channel = ch;
    }
    if (const uintptr_t caster = server::from_handle(pawn)) {
        out.has_place = server::origin(caster, out.origin);
        if (F::eye_angles.usable()) out.facing = mem::rv<V3>(caster + F::eye_angles);
    }
    return true;
}

int scan(const World& w, Cast* out, int max) {
    if (!out || max <= 0 || !server::ready()) return 0;
    int n = 0;
    for (int i = 0; i < w.heroes; ++i) {
        const Hero& h = w.hero[i];
        if (!h.alive) continue;
        for (int s = 0; s < 4; ++s) {
            const abilities::Slot& sl = h.slot[s];
            if (!sl.handle) continue;
            Cast c;
            if (!read(h.handle, sl.handle, s, sl.kit, c) || !c.under_way()) continue;
            c.enemy = h.enemy;
            if (n < max) out[n++] = c;
        }
        // Their active items: an item's entity is a generic one whose
        // subclass id is the token of the item's name. The server has every
        // one, the client maybe not an enemy's.
        if (!F::subclass.usable()) continue;
        const uintptr_t pawn = ents::from_handle(h.handle);
        uint32_t all[64];
        const int k = pawn ? abilities::handles(pawn, all) : 0;
        for (int j = 0; j < k; ++j) {
            const uintptr_t e = server::from_handle(all[j]);
            const threats::Threat* t = e ? threats::by_token(mem::rv<uint32_t>(e + F::subclass)) : nullptr;
            if (!t || !t->has(threats::Flag::Item)) continue;
            Cast c;
            if (!read(h.handle, all[j], -1, kit::ability(t->id), c) || !c.under_way()) continue;
            c.enemy = h.enemy;
            if (n < max) out[n++] = c;
        }
    }
    std::sort(out, out + n, [](const Cast& a, const Cast& b) { return soonest(a) < soonest(b); });
    return n;
}

} // namespace gk::game::casting
