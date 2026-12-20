#pragma once
// game/weapon - a gun's or an ability's bullet as the game flies it: the
// CCitadelWeaponInfo under a key ("primary") of its VData's m_mapWeaponInfos.
//
// The client fires a bullet from that record (CCitadel_Bullet_Standard): its
// speed along the aim, gravity sv_gravity x m_flBulletGravityScale added each
// tick before the move, dead after min(m_flRange, speed x lifetime) units.
// An ability's bullet (Sleep Dagger) always flies at the record's speed. A
// gun's speed is then changed by the shooter's bullet speed override and
// EBulletSpeedIncrease: `bullet` gives the record's, with `speed_is_base`
// set, and `with_items` puts the shooter's in (game/bullet_speed).
//
// Any thread but with_items; entities can go between calls.
#include "core/base.h"
#include "game/ballistics.h"
#include <cstdint>

namespace gk::game::weapon {

enum class Clip : uint8_t { Normal, Needles, Unknown };
constexpr Clip needle_state(bool read, uint8_t out) {
    return !read || out > 1 ? Clip::Unknown : out ? Clip::Needles : Clip::Normal;
}
Clip nurse_clip(uintptr_t pawn);

struct Bullet {
    float speed = 0;            // u/s: the record's m_flBulletSpeed
    float speed_random = 0;     // the speed is drawn from [speed x (1 - this), speed]
    float gravity_scale = 0;
    float radius = 0, radius_world = 0;
    float lifetime = 0, range = 0;
    float vertical_bias = 0;    // degrees the shot is raised
    float inherit = 0;          // of the shooter's velocity
    int bullets = 1;            // pellets a shot
    int handler = 0;            // 0 = the standard bullet
    bool charges = false;       // charged shots fly by other numbers
    bool curves = false;        // its speed or gravity follow a curve over distance
    bool speed_is_base = true;  // the shooter's bullet speed modifiers aren't in `speed`
};

// The pawn's current gun, including the replacement for Healing Needles.
// An unresolved weapon swap returns zero.
uintptr_t active(uintptr_t pawn);

// The record under `key` of `entity`'s VData (a weapon or an ability).
bool bullet(uintptr_t entity, const char* key, Bullet& out);
bool bullet_from_data(uintptr_t vd, const char* key, Bullet& out);

// A gun's bullet as `shooter` (an entity handle) fires it: both ends of its
// speed range through the game's resolver, so the override and the bullet
// speed stat are in; `speed_is_base` cleared. Game thread. False, with `b`
// untouched, when the resolver can't answer.
bool with_items(uint32_t shooter, Bullet& b);

// An ability's bullet (Sleep Dagger flies as one): its "primary" record, or
// the one record it has. `key` (32 chars, may be null) gets the record's name.
bool ability_bullet(uintptr_t ability, Bullet& out, char* key = nullptr);

// An ability's entity projectile (C_CitadelProjectile: Bebop's hook, bombs),
// from its m_mapProjectileInfos: the one record it has.
struct Projectile {
    float speed = 0;            // m_flSpeed, before the projectile speed modifiers
    float up_speed = 0;         // added along the view's up
    float gravity_scale = 0;
    float range = 0;            // m_flMaxLinearRange
    float vertical_bias = 0;    // degrees the aim is raised
    float radius = 0;           // m_flTriggerRadius: what it hits with
    float tracking = 0;         // seconds it homes; its flight then isn't a fixed path
};
bool projectile(uintptr_t ability, Projectile& out, char* key = nullptr);

// An entity projectile's flight: speed along the aim with the up speed
// folded in (raised by raise_of() degrees), sv_gravity x its scale.
// False for one that homes or doesn't move.
bool flight(const Projectile& p, ballistics::Flight& out, const char** why = nullptr);
float raise_of(const Projectile& p);

// The flight the game gives `b`: sv_gravity read live, at the game's tick.
// A random speed flies at the middle of its range, with the rest in
// `spread`. False when the model doesn't fit (a curve, a charged shot, a
// handler other than the standard bullet, the shooter's velocity added).
bool flight(const Bullet& b, ballistics::Flight& out, const char** why = nullptr);

} // namespace gk::game::weapon
