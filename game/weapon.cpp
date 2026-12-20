#include "game/weapon.h"
#include "core/mem.h"
#include "game/abilities.h"
#include "game/bullet_speed.h"
#include "game/convars.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/vdata.h"
#include <cmath>
#include <cstring>

namespace gk::game::weapon {
namespace f = fields;
namespace {

uintptr_t vdata_of(uintptr_t entity) { return vdata::of(entity); }
uintptr_t node_of(uintptr_t vd, const schema::Offset& map_at, const schema::Offset& size, const char* key,
                  char* found = nullptr) {
    return vdata::find(vd, map_at, size, key, found);
}
uintptr_t info_of(uintptr_t vd, const char* key) { return node_of(vd, f::weapon::infos, f::weapon::info_size, key); }

bool sane(float v, float lo, float hi) { return std::isfinite(v) && v >= lo && v <= hi; }

constexpr const char* kNeedles = "CCitadel_Ability_Nurse_HealingNeedles";

Clip read_clip(uintptr_t pawn, uintptr_t ability) {
    if (!pawn || !f::nurse::equipped.usable() || !f::entity::owner.usable()) return Clip::Unknown;
    if (!ability || ents::from_handle(mem::rv<uint32_t>(ability + f::entity::owner)) != pawn)
        return Clip::Unknown;
    uint8_t out = 0;
    const bool read = mem::read(ability + f::nurse::equipped, &out, sizeof out);
    return needle_state(read, out);
}

} // namespace

Clip nurse_clip(uintptr_t pawn) {
    return pawn ? read_clip(pawn, abilities::find(pawn, kNeedles)) : Clip::Unknown;
}

uintptr_t active(uintptr_t pawn) {
    if (pawn < 0x10000) return 0;
    // A hero's gun is one of its abilities (CCitadel_Ability_PrimaryWeapon_*):
    // the pawn's weapon services stay empty.
    abilities::Held held[abilities::kMax];
    const int n = abilities::list(pawn, held, abilities::kMax);
    for (int i = 0; i < n; ++i) {
        if (strcmp(held[i].cls, kNeedles)) continue;
        const Clip mode = read_clip(pawn, held[i].entity);
        if (mode == Clip::Unknown) return 0;
        if (mode != Clip::Needles) break;
        // m_NewWeaponAbility replaces the gun while the syringes are out.
        for (int j = 0; j < n; ++j)
            if ((!strcmp(held[j].name, "citadel_weapon_nurse_healing_needles") ||
                 !strcmp(held[j].cls, "CCitadel_Ability_Nurse_HealingNeedleWeapon")) &&
                ents::from_handle(mem::rv<uint32_t>(held[j].entity + f::entity::owner)) == pawn)
                return held[j].entity;
        return 0;
    }
    for (int i = 0; i < n; ++i)
        if (std::strstr(held[i].cls, "PrimaryWeapon") && !std::strstr(held[i].cls, "VData")) return held[i].entity;
    return 0;
}

bool bullet(uintptr_t entity, const char* key, Bullet& out) {
    return bullet_from_data(vdata_of(entity), key, out);
}

bool bullet_from_data(uintptr_t vd, const char* key, Bullet& out) {
    out = {};
    const uintptr_t wi = vd ? info_of(vd, key) : 0;
    if (!wi) return false;
    namespace w = f::weapon_info;
    Bullet b;
    b.speed = mem::rv<float>(wi + w::speed);
    b.speed_random = mem::rv<float>(wi + w::speed_random);
    b.gravity_scale = mem::rv<float>(wi + w::gravity_scale);
    b.radius = mem::rv<float>(wi + w::radius);
    b.radius_world = mem::rv<float>(wi + w::radius_world);
    b.lifetime = mem::rv<float>(wi + w::lifetime);
    b.range = mem::rv<float>(wi + w::range);
    b.vertical_bias = mem::rv<float>(wi + w::vertical_bias);
    b.inherit = mem::rv<float>(wi + w::inherit);
    b.bullets = mem::rv<int>(wi + w::bullets);
    b.handler = mem::rv<int>(wi + w::handler);
    b.charges = mem::rv<uint8_t>(wi + w::charges_up) != 0;
    b.curves = mem::rv<uint8_t>(wi + w::gravity_curve) != 0 || mem::rv<uint8_t>(wi + w::speed_curve) != 0;
    if (!sane(b.speed, 1, 1e6f) || !sane(b.speed_random, 0, 1) || !sane(b.gravity_scale, 0, 100) ||
        !sane(b.radius, 0, 1000) || !sane(b.radius_world, 0, 1000) || !sane(b.lifetime, 0, 1000) ||
        !sane(b.range, 0, 1e6f) || !sane(b.vertical_bias, -90, 90) || !sane(b.inherit, 0, 10) || b.bullets < 0 ||
        b.bullets > 256)
        return false;
    out = b;
    return true;
}

bool with_items(uint32_t shooter, Bullet& b) {
    float high = 0, low = 0;
    if (!bullet_speed::resolve(shooter, b.speed, high)) return false;
    // The range's low end the same way: an override replaces both ends.
    if (b.speed_random > 0) {
        if (!bullet_speed::resolve(shooter, b.speed * (1 - b.speed_random), low)) return false;
    } else low = high;
    if (low > high) return false;
    b.speed = high;
    b.speed_random = 1 - low / high;
    b.speed_is_base = false;
    return true;
}

bool ability_bullet(uintptr_t ability, Bullet& out, char* key) {
    out = {};
    const uintptr_t vd = vdata_of(ability);
    if (!vd) return false;
    char found[32]{};
    // "primary" is what an ability's fire reads (Sleep Dagger's slot 321
    // fires "primary"); a map with one record has only that one to fire.
    if (!node_of(vd, f::weapon::infos, f::weapon::info_size, "primary", found) &&
        !node_of(vd, f::weapon::infos, f::weapon::info_size, nullptr, found))
        return false;
    if (key) memcpy(key, found, sizeof found);
    return bullet(ability, found, out);
}

bool projectile(uintptr_t ability, Projectile& out, char* key) {
    out = {};
    const uintptr_t vd = vdata_of(ability);
    char found[32]{};
    const uintptr_t pi = vd ? node_of(vd, f::weapon::projectiles, f::weapon::projectile_size, nullptr, found) : 0;
    if (!pi) return false;
    namespace p = f::projectile_info;
    Projectile r;
    r.speed = mem::rv<float>(pi + p::speed);
    r.up_speed = mem::rv<float>(pi + p::up_speed);
    r.gravity_scale = mem::rv<float>(pi + p::gravity_scale);
    r.range = mem::rv<float>(pi + p::range);
    r.vertical_bias = mem::rv<float>(pi + p::vertical_bias);
    r.radius = mem::rv<float>(pi + p::trigger_radius);
    r.tracking = mem::rv<float>(pi + p::tracking);
    if (!sane(r.speed, 0, 1e5f) || !sane(r.up_speed, -1e5f, 1e5f) || !sane(r.gravity_scale, 0, 100) ||
        !sane(r.range, 0, 1e6f) || !sane(r.vertical_bias, -90, 90) || !sane(r.radius, 0, 5000) ||
        !sane(r.tracking, 0, 1000))
        return false;
    if (key) memcpy(key, found, sizeof found);
    out = r;
    return true;
}

bool flight(const Projectile& p, ballistics::Flight& out, const char** why) {
    out = {};
    const char* no = nullptr;
    if (p.speed <= 0) no = "it doesn't fly (no speed)";
    else if (p.tracking > 0) no = "it homes on its target";
    if (no) {
        if (why) *why = no;
        return false;
    }
    float g = 0;
    if (p.gravity_scale != 0 && !convars::get("sv_gravity", g)) {
        if (why) *why = "sv_gravity unreadable";
        return false;
    }
    // Launched along the aim at m_flSpeed plus the view's up at m_flUpSpeed:
    // one speed along the aim raised by atan(up / speed), which the caller
    // adds to the vertical bias (Flight has no up speed of its own).
    const float cap = convars::get_or("sv_maxvelocity", 3500);
    out.speed = std::fmin(std::hypot(p.speed, p.up_speed), cap);
    out.gravity = g * p.gravity_scale;
    out.tick = 0;   // moved by physics, not the bullet step: its integration isn't known, the closed form is used
    out.radius = p.radius;
    out.range = p.range;
    if (why) *why = "";
    return out.valid();
}

float raise_of(const Projectile& p) {
    return p.speed > 0 ? (float)(std::atan2(p.up_speed, p.speed) * 57.29577951308232) : 0;
}

bool flight(const Bullet& b, ballistics::Flight& out, const char** why) {
    out = {};
    const char* no = nullptr;
    if (b.curves) no = "its speed or gravity changes over distance";
    else if (b.charges) no = "a charged shot";
    else if (b.handler != 0) no = "not a standard bullet";
    else if (b.inherit > 0) no = "it takes the shooter's velocity";
    if (no) {
        if (why) *why = no;
        return false;
    }
    float g = 0;
    if (b.gravity_scale != 0 && !convars::get("sv_gravity", g)) {
        if (why) *why = "sv_gravity unreadable";
        return false;
    }
    // A random speed is drawn from [speed x (1 - f), speed]: aim for the middle.
    out.speed = b.speed * (1 - b.speed_random * .5f);
    out.spread = b.speed * b.speed_random * .5f;
    out.gravity = g * b.gravity_scale;
    out.tick = 1 / 64.f;
    out.radius = b.radius;
    out.lifetime = b.lifetime;
    out.range = b.range;
    // It starts this far along the aim: the game moves its origin past the
    // camera's hard trace (citadel_camera_hard_trace_radius).
    const float hard = convars::get_or("citadel_camera_hard_trace_radius", 16);
    out.ahead = std::fmax(0.f, std::fmax(b.radius, b.radius_world) - hard);
    if (why) *why = "";
    return out.valid();
}

} // namespace gk::game::weapon
