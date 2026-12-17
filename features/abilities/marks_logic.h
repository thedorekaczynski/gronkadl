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
};
// The charge now: MinChargeDamagePercent/100 at the scope, rising linearly
// to 1 over TimeToFullCharge; 0 while not scoped (scope_start 0).
float charge(const Snipe& s, float scope_start, float clock);
// Damage = Damage, plus LowHealthEnemyDamageBonus while health x 100 / max
// health < LowHealthEnemyThresholdPct (strict).
float snipe_damage(float damage, float low_bonus, float low_pct, int health, int max_health, float margin = 0);
// The charge a kill needs on them: damage x charge x (1 + headshot/100 on
// the head), then the resist and the barrier, must take health + margin.
// Above 1: no charge kills. `outgoing` is the caster's amplification
// (combat::outgoing), `resist` the target's percent.
float charge_needed(const Snipe& s, bool head, float outgoing, float resist, float barrier, int health,
                    float margin);
// Seconds of scope that charge takes (0 when the minimum already does it).
float time_for(const Snipe& s, float needed);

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
