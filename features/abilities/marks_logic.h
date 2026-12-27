// features/abilities/marks_logic.h - the rules behind the marks a hero's card
// draws over enemies, each one the server's own (the per-ability write-ups in
// docs/abilities). Pure: the runtime (marks.cpp) reads the game and feeds
// these.
#pragma once
#include "features/combat/damage.h"
#include "game/world.h"

namespace gk::abilities::marks {

// ---- Guided Owl: the hit, then the T3 execute ----
// Its Damage to everyone in ExplosionRadius, then, after the hit, an
// execute when health left / max health < LowHealthEnemyThresholdPct / 100
// (strict; 0 below T3) and the target isn't invulnerable.
// Extra whole HP of damage required before the hit, including the strict execute threshold.
int owl_gap(const combat::SpiritHit& hit, int health, int maximum, float threshold_pct);
int owl_level(int gap, float buffer, bool ready, bool known, bool immune, bool in_range);
struct OwlAlerts {
    int previous = 0;
    int announced = 0;
    double said = -1e9;
    bool update(int level, double time);
};
// Visibility can drop for one sample at map distance. A missing sample
// hides the marker but must not reset the notification cooldown.
struct OwlHistory {
    struct Entry { uint32_t handle = 0; double seen = -1; OwlAlerts alerts; };
    Entry entries[game::kMaxHeroes]{};
    bool update(uint32_t handle, int level, double time);
};
struct Owl {
    bool kills = false;       // the hit takes their health and `margin`
    bool executes = false;    // the hit leaves them under the threshold
    float left = 0;           // health after the hit
};
Owl owl(const combat::SpiritHit& hit, int health, int max_health, float threshold_pct, bool invulnerable,
        float margin);

// ---- Killing Blow: the execute ----
// health x 100 / max health < EnemyHealthPercent (strict), and none of
// invulnerable, spirit invulnerable or no incoming damage.
bool executable(int health, int max_health, float enemy_health_pct, bool immune);

// ---- Assassinate: the charge ----
struct Snipe {
    float damage = 0;           // Damage, the low-health bonus in when it applies
    float min_charge = .5f;     // MinChargeDamagePercent / 100
    float full_time = 1;        // TimeToFullCharge, seconds
    float headshot = 0;         // HeadshotBonus, percent
    float min_scope = 0;        // m_flMinScopeTimeToShoot, seconds (the VData's)
};
// The charge now: RemapValClamped(clock - scope_start, MinScopeTimeToShoot,
// MinScopeTimeToShoot + TimeToFullCharge, MinChargeDamagePercent/100, 1);
// 0 while not scoped (scope_start 0).
float charge(const Snipe& s, float scope_start, float clock);
// Damage = Damage, plus LowHealthEnemyDamageBonus while health x 100 / max
// health < LowHealthEnemyThresholdPct (strict).
float snipe_damage(float damage, float low_bonus, float low_pct, int health, int max_health, float margin = 0);
// The server's other damage terms, as factors (game/damage.h's steps 0 and
// 4): `before` multiplies the hit before the barrier (the caster's
// ALL_DAMAGE_MULTIPLIER for the ability's hit on that target, as the game
// sums it), `after` what is left past the barrier (2 - the target's
// ALL_DAMAGE_TAKEN_REDUCTION sum). Both read by game/modifier_values.
struct Terms {
    float before = 1, after = 1;
};
// The charge a kill needs on them, in the server's order: damage x charge
// x (1 + headshot/100 on the head) x the caster's amplification x
// terms.before x (1 - resist/100), less the barrier, x terms.after, must
// take health + margin. Above 1: no charge kills. `outgoing` is the
// caster's amplification (combat::outgoing), `resist` the target's percent.
float charge_needed(const Snipe& s, bool head, float outgoing, float resist, float barrier, int health,
                    float margin, Terms terms = {});
// Automatic shots need the same lethal target for 40 ms. A manual
// click never goes through this timer.
struct LethalWindow {
    uint32_t target = 0;
    double since = 0;
    bool ready(uint32_t handle, double now) {
        if (handle != target) {
            target = handle;
            since = now;
        }
        return target && now >= since + .040;
    }
};

// Whole percent shown by the mark and required for an automatic body shot.
float kill_charge(const Snipe& s, float outgoing, float resist, float barrier, int health, float margin, Terms terms = {});
inline bool scope_ready(const Snipe& s, float start, float clock, double age) {
    return start > 0 && clock >= start + s.min_scope && age <= .1;
}
// Seconds of scope that charge takes (MinScopeTimeToShoot when the minimum
// already does it).
float time_for(const Snipe& s, float needed);
// The trace ends at the bone contact. A clear endpoint need not name
// the player, but an obstruction before that point must be the player.
inline bool clear_contact(bool ran, float distance, float contact, uintptr_t hit, uintptr_t pawn) {
    return ran && pawn && contact > 0 && distance > 0 && (hit == pawn || distance >= contact);
}

// Where the shot, a sphere of `radius` swept from `eye` along `dir` (a unit
// vector) for `range`, surely touches the hero: the ray passes within
// `radius` of a bone of its stick figure (each bone's hitbox holds its
// axis) both as it is and moved by `back` (one tick of its motion, for the
// server's rewind). The distance along the ray to the nearest such bone,
// or -1 when there is none. Pure.
float sweep_contact(V3 eye, V3 dir, float range, const game::Segment* bones, int n, float radius, V3 back);
// The closest distance between segments [a0, a1] and [b0, b1]; `along` is
// how far along the first, 0 to 1. Pure.
float segment_gap(V3 a0, V3 a1, V3 b0, V3 b1, float& along);

// ---- Stone Form: where it lands ----
// Rising for LiftTime toward LiftHeight above the start at
// (target - z) / rising_time a second, then falling at `fall_accel` u/s²
// (the movement override's own rule, no momentum), moving at MoveSpeedMax
// along the stick the whole time. `drop` is how far below the start the
// landing is (negative: above).
struct Flight {
    float lift_height = 180, lift_time = 1, rising_time = .5f;
    float speed = 0;            // MoveSpeedMax, u/s
    float fall_accel = 2500;    // half the override's 5000 u/s² slope: d = 2500 t²
};
// Seconds in the air from the cast completing; 0 when it can't come down
// there (a landing above the rise).
float airtime(const Flight& f, float drop);
// Ground distance it can travel before landing `drop` below.
float reach(const Flight& f, float drop);

} // namespace gk::abilities::marks
