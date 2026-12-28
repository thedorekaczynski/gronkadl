#include "features/combat/timed.h"
#include "game/entities.h"
#include "game/modifiers.h"
#include "game/net.h"
#include "game/rules.h"
#include "game/server.h"
#include <cmath>
#include <cstring>

namespace gk::combat::timed {
namespace T = game::threats;
using P = T::Prediction;

float longest(const T::Threat& t, float tick) {
    return t.prediction == P::Timer && t.has(T::Flag::Channelled) ? kChannelStretch * t.after : t.after + tick;
}

bool predict(const T::Threat& t, const Event& e, const threats::Victim& v,
             float now, float tick, float age, threats::Danger& out) {
    out = {};
    const float left = e.end - now;
    const float most = longest(t, tick);
    if (!t.timed() || !e.caster || e.caster == v.handle || !e.source || e.source == UINT32_MAX ||
        !v.handle || v.path.n < 2 || v.path.n > Track::kMax ||
        !(now > 0 && tick > 0 && tick < .1f && left >= tick && left <= most &&
          left <= threats::kAhead && left <= v.path.span())) return false;
    if (t.prediction != P::Daggers) {
        const float duration = e.end - e.start;
        if (!(e.start > 0 && e.start <= now && duration > 0 && duration <= most)) return false;
        if (t.prediction != P::Venom && duration < t.after - tick) return false;
    }
    const bool self = e.carrier == v.handle;
    const bool escape = t.prediction == P::Escape;
    if ((escape || t.on_victim()) && !self) return false;
    if (t.attached() && !e.carrier) return false;
    if (t.prediction == P::Combustion && e.carrier != e.caster) return false;
    if (t.prediction == P::Daggers && e.carrier) return false;

    // A carrier cannot outrun an attached charge or bomb. Venom and a
    // proc's timer land on their victim wherever they are. Binding Word
    // instead tests travel from the mark.
    const bool area = !self || escape;
    V3 center = e.center;
    if (area) {
        if (!(e.radius > 0 && e.radius < 8192) || !std::isfinite(length(center))) return false;
        if (escape) {
            auto inside = [&](V3 p) { return std::hypot(p.x - center.x, p.y - center.y) <= e.radius; };
            if (!inside(v.path.p[0]) || !inside(v.path.at(left))) return false;
        } else {
            if (e.carrier) {
                // Re-evaluate on every command. Avoid long extrapolations.
                if (!(age >= 0 && age < .5f && left <= 1.f) || !std::isfinite(length(e.velocity))) return false;
                center = center + e.velocity * (left + age);
            }
            if (!threats::touches(center, e.radius, v.path.at(left), v.body)) return false;
        }
    }
    out.attacker = e.caster;
    out.source = e.source;
    out.victim = v.handle;
    out.threat = &t;
    out.kit = game::kit::ability(t.id);
    out.stage = threats::Stage::Impact;
    out.earliest = out.latest = left;
    out.stoppable = !t.through_invulnerable();
    out.selected = self;
    out.sure = true;
    out.area = area;
    out.center = center;
    out.radius = area ? e.radius : 0;
    out.distance = area ? length(center - v.path.p[0]) : 0;
    return true;
}

// Array indices change when an earlier explosion is removed. Keep the
// identity of the same pending point and deadline across commands.
static uint32_t event_id(uint32_t handle, float end, V3 point = {}) {
    uint32_t id = handle;
    for (float f : {end, point.x, point.y, point.z}) {
        uint32_t bits;
        std::memcpy(&bits, &f, sizeof bits);
        id = (id ^ bits) * 16777619u;
    }
    return id;
}

void scan(const game::World& w, const threats::Victim& me, int command_tick,
          const std::function<void(const threats::Danger&)>& add) {
    const auto net = game::net::clock();
    const auto pause = game::rules::pause();
    const bool hosted = game::server::ready();
    if (pause.paused || (!hosted && (!pause.known || !net.known || net.tick != command_tick))) return;
    const float tick = hosted ? game::server::interval() : net.interval;
    const float now = hosted ? game::server::time() : (net.runs_at() - pause.total_ticks) * tick;
    if (!(tick > 0 && tick < .1f && now > 0) || !std::isfinite(now)) return;
    const float age = net.known ? net.lead_s() + net.interval : -1.f;
    auto submit = [&](const T::Threat& t, const Event& e) {
        threats::Danger d;
        if (predict(t, e, me, now, tick, age, d)) add(d);
    };

    bool attachments = false;
    for (int i = 0; i < w.heroes; ++i) {
        const auto& h = w.hero[i];
        if (!h.enemy || !h.handle) continue;
        for (const auto& sl : h.slot) {
            const auto* t = sl.kit ? T::by_id(sl.kit->id) : nullptr;
            if (!t || !t->timed()) continue;
            attachments |= t->attached();
            if (!hosted || !h.alive || h.dormant ||
                (t->prediction != P::Combustion && t->prediction != P::Daggers)) continue;
            const auto ability = game::server::held_ability(h.handle, sl.handle, t->token);
            if (!ability) continue;
            Event e;
            e.caster = h.handle;
            if (t->prediction == P::Combustion) {
                if (!game::server::combustion(ability, t->token, e.start, e.end) ||
                    !(e.end > now && e.end <= now + 1.f)) continue;
                e.carrier = h.handle;
                e.center = h.origin;
                e.velocity = h.velocity;
                e.radius = threats::radius_of(h.handle, *t);
                e.source = event_id(ability, e.end);
                submit(*t, e);
            } else if (t->prediction == P::Daggers) {
                game::server::Explosions pending;
                if (!game::server::daggers(ability, t->token, pending)) continue;
                e.radius = threats::radius_of(h.handle, *t);
                for (int k = 0; k < pending.count; ++k) {
                    e.end = pending.time[k];
                    e.center = pending.point[k];
                    e.source = event_id(ability, e.end, e.center);
                    submit(*t, e);
                }
            }
        }
    }
    // Your own timers every command: Venom, Binding Word's mark, a proc's
    // (Lightning Scroll), which any enemy's items can carry, and a channel's
    // (Still Life). Others' only while an enemy has something that attaches.
    auto inspect = [&](uint32_t carrier, V3 origin, V3 velocity) {
        game::modifiers::TimedEffect effects[16];
        const int n = game::modifiers::timed_effects(game::ents::from_handle(carrier), effects, 16);
        for (int j = 0; j < n; ++j) {
            const auto& s = effects[j];
            const auto* t = T::by_token(s.ability);
            if (!t || (!t->attached() && carrier != me.handle)) continue;
            // A Timer on you is an enemy's, whoever reads as its caster: the
            // item's proc and Still Life reach only enemy heroes, and its
            // class names it.
            const bool proc = t->prediction == P::Timer && carrier == me.handle;
            bool hostile = proc;
            for (int i = 0; i < w.heroes; ++i) {
                const auto& h = w.hero[i];
                if (!h.enemy || h.handle != s.caster) continue;
                for (const auto& sl : h.slot)
                    if (sl.kit && !std::strcmp(sl.kit->id, t->id)) hostile = true;
            }
            if (!hostile || (!proc && !game::ents::from_handle(s.caster))) continue;
            const uint32_t caster = proc && !s.caster ? UINT32_MAX : s.caster;
            Event e{caster, carrier, s.serial, s.applied, s.applied + s.duration};
            if (t->prediction == P::Escape) {
                e.center = s.mark;
                e.radius = threats::radius_of(s.caster, *t);
            } else if (carrier != me.handle) {
                e.center = origin;
                e.velocity = velocity;
                e.radius = t->prediction == P::Charge ? s.radius : threats::radius_of(s.caster, *t);
            }
            submit(*t, e);
        }
    };
    inspect(me.handle, w.local.origin, w.local.velocity);
    for (int i = 0; attachments && i < w.heroes; ++i) {
        const auto& h = w.hero[i];
        if (h.alive && !h.dormant && h.handle && h.handle != me.handle) inspect(h.handle, h.origin, h.velocity);
    }
}

} // namespace gk::combat::timed
