// features/abilities/cast_aim.cpp - where an aimed ability's cast goes, and
// whether it surely lands (cast_aim.h).
#include "features/abilities/cast_aim.h"
#include "core/mem.h"
#include "features/abilities/cast_logic.h"
#include "game/los.h"
#include "features/combat/forecast.h"
#include "features/combat/lead.h"
#include "game/fields.h"
#include "game/properties.h"
#include "game/weapon.h"
#include <algorithm>
#include <cmath>

namespace gk::abilities::casting {

namespace f = game::fields;
namespace kit = game::kit;

Shot shot_of(uintptr_t ability) {
    Shot s;
    s.entity = ability;
    game::weapon::Bullet b;
    game::weapon::Projectile p;
    if (game::weapon::ability_bullet(ability, b, s.key)) {
        s.known = game::weapon::flight(b, s.flight, &s.why);
        s.bias = b.vertical_bias;
    } else if (game::weapon::projectile(ability, p, s.key)) {
        s.entity_projectile = true;
        s.known = game::weapon::flight(p, s.flight, &s.why);
        s.bias = p.vertical_bias + game::weapon::raise_of(p);
        s.speed_is_base = true;
    } else {
        s.why = "it has no projectile record";
    }
    return s;
}

const char* blocked(const game::World& w, V3 eye, const Aim& aim, uint32_t target, double delay) {
    const auto& f = aim.projectile.flight;
    const float dist = length(aim.point - eye);
    if (!aim.ok || !(dist > 1) || !(aim.flight > 0) || !f.valid()) return "No intercept";
    const V3 dir = (aim.point - eye) * (1 / dist);
    // Sample the falling arc, including the initial distance ahead of the eye.
    // Check moving troopers in their own frame at the projected passage time.
    const int parts = std::clamp((int)std::ceil(aim.flight * std::sqrt(f.gravity / 8.f)), 1, 6);
    V3 from = eye;
    // The muzzle offset is instantaneous. Counting it as travel moves
    // the trooper to a later position than it occupies at release.
    for (int i = f.ahead > 0 ? -1 : 0; i < parts; ++i) {
        const double t = aim.flight * (i + 1) / parts;
        const V3 to = game::ballistics::at(f, eye, dir, t);
        for (int j = 0; j < w.units; ++j) {
            const auto& u = w.unit[j];
            if (u.kind != game::UnitKind::Trooper || !u.enemy || u.health <= 0 || u.dormant) continue;
            if (crosses_unit(from, to, f.radius, u.origin, u.mins, u.maxs, u.velocity,
                             (float)(delay + aim.flight * std::max(i, 0) / parts), (float)(delay + t)))
                return "Trooper in the way";
        }
        // The last piece ends where the target will be: its body where it is
        // now proves that piece only near that end (game/los.h).
        const auto seen = game::los::segment(from, to, target, i == parts - 1 ? 48.f : -1.f);
        if (seen == game::los::Seen::Hidden) return "Path blocked";
        if (seen != game::los::Seen::Visible) return "Path unknown";
        from = to;
    }
    return nullptr;
}

Aim aim_for(const game::World& w, V3 eye, const kit::Ability& a, uintptr_t ability, const combat::Target& t,
            double delay) {
    Aim out;
    V3 at = t.point;
    if (a.aim == kit::Aim::Ground && t.kind == combat::Kind::Hero) at = w.hero[t.index].origin;
    combat::Target moved = t;
    moved.point = at;
    float bias = 0;
    const Shot s = a.aim == kit::Aim::Projectile ? shot_of(ability) : Shot{};
    out.projectile = s;
    combat::Lead ld;
    if (s.known && combat::lead(w, moved, eye, s.flight, ld, delay)) {
        out.point = ld.aim;
        out.meet = ld.meet;
        out.flight = ld.time;
        bias = s.bias;
    } else {
        if (a.aim == kit::Aim::Projectile) {
            out.why = s.known ? "no intercept" : s.why;
            return out;
        }
        // Where they will be when the cast goes out.
        static thread_local combat::Track track;
        const game::motion::Rules rules = combat::live_rules();
        if (delay > 0 && combat::forecast(w, moved, delay + rules.tick, rules, track)) at = track.at(delay);
        out.point = out.meet = at;
    }
    if (!game::angles_to(eye, out.point, out.angles)) {
        out.why = "no direction to them";
        return out;
    }
    // The game raises the launch by its vertical aim bias: aim that much lower.
    out.angles.pitch += bias;
    if (out.angles.pitch < -89 || out.angles.pitch > 89) {
        out.why = "outside the game's pitch range";
        return out;
    }
    out.ok = true;
    return out;
}

bool sure_of(const game::World& w, V3 eye, uintptr_t ability, const combat::Target& t, const Aim& aim, double delay,
             combat::Sure& out, const char*& why) {
    out = {};
    why = "";
    if (t.kind != combat::Kind::Hero || t.index < 0 || t.index >= w.heroes) {
        why = "not a hero";
        return false;
    }
    const Shot& s = aim.projectile;
    if (!s.known || s.entity != ability) {
        why = s.why;
        return false;
    }
    const game::Hero& h = w.hero[t.index];
    combat::Escape e;
    if (!combat::escape_of(h, e, &why)) return false;
    // The flight leaves along the line to the aimed point: the pitch written
    // is lowered by the game's raise, which puts it back.
    const V3 to = aim.point - eye;
    const float len = length(to);
    if (!(len > 1)) {
        why = "they are on top of you";
        return false;
    }
    if (!combat::sure_hit(h, combat::core_of(h), eye, to * (1 / len), s.flight, delay, e, combat::live_rules(), out)) {
        why = "their movement isn't known";
        return false;
    }
    return out.sure();
}

double delay_left(uintptr_t ability, const game::World& w, float& full, bool& live) {
    const game::properties::Value v = game::properties::get(ability, "AbilityCastDelay");
    full = v ? std::clamp(v.v, 0.f, 2.f) : 0;
    live = v.live();
    if (!f::ability::in_cast_delay.usable() || !mem::rv<uint8_t>(ability + f::ability::in_cast_delay)) return full;
    const float start = mem::rv<float>(ability + f::ability::cast_delay_start);
    if (!std::isfinite(start) || start <= 0 || w.ability_clock <= 0) return full;
    return std::clamp((double)(start + full - w.ability_clock), 0.0, (double)full);
}

} // namespace gk::abilities::casting
