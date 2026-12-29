// game/threats.h - how each hero ability reaches the hero it is used on, from
// the game's own data (tools/threats.py writes game/threats.generated.h; its
// --check says when an update changed it).
//
// One row per ability in every hero's kit: how it gets to its victim
// (Delivery), its timing (the cast delay before it goes off, the channel
// after), how far it reaches and how wide it hits, its projectile's or
// bullet's speed and radius, how long a homing one tracks, what it does to a
// hero it lands on (Effect), whether its targeting takes an invulnerable
// hero (Flag::Through) or a modifier it applies does (Flag::Ignores), and
// whether Counterspell can block it (Flag::NoSpellBlock, Flag::Gated).
// Every number is the data's base, before spirit power, items and
// upgrades; lengths in engine units.
//
// The rules that sort an ability are in tools/threats.py's docstring.
#pragma once
#include <cstdint>

namespace gk::game::threats {

enum class Delivery : uint8_t {
    None,        // passive, or never used on an enemy hero
    LockOn,      // a lock that fills while it sees you (Lash's Death Slam)
    Homing,      // an entity projectile that follows its target (Rusted Barrel)
    Projectile,  // an entity projectile flying on its own
    Bullet,      // an ability bullet (Sleep Dagger)
    Unit,        // on a hero picked at the cast
    Ground,      // at a point on the ground
    Around,      // around the caster
    Aimed,       // along or in front of the caster's aim: a line, cone or sphere
};

// A delivery describes the game data. A prediction additionally needs a
// specific observable event and a model for the hostile phase of that event.
// Direct: a shot that lands on what it touches, flown from its observed
// position along its velocity and gravity. Blast: a shot that explodes
// where it first touches an enemy unit or the world, with the ability's
// Radius. Charged: a gun bullet with an ability's radius override
// (Kinetic Carbine), timed from the actual shot. Pulse: a circle around the
// caster when its cast delay (or channel) ends. Spot: a circle at the point
// the cast was aimed at on the ground, `after` seconds after the delay.
// Timer: a timer on its victim, not reducible, whose hit lands on the victim
// when it runs out; only protection answers it. A passive item's proc leaves
// one `after` long (Lightning Scroll). A channel on one picked hero gives it
// the caster's channel time, of which `after` is the base, as duration items
// only lengthen it (Still Life; Flag::Channelled).
// Cued: a hit the server times from a cue every player is sent (a particle)
// or the match server's own state shows, modelled ability by ability
// (features/combat/fencer: Apollo's kit). Counterspell answers it.
enum class Prediction : uint8_t {
    Unsupported, Direct, TrackedItem, SelectedLift, Pulse, ArmedBlast, Stake,
    Charge, Sticky, Combustion, Venom, Escape, Daggers, Blast, Charged, Spot, Timer, Cued
};

namespace Flag {
enum : uint16_t {
    Movement = 1 << 0,     // the caster moves (a leap, a dash)
    Channelled = 1 << 1,
    Ultimate = 1 << 2,
    Through = 1 << 3,      // its targeting takes invulnerable heroes (PENETRATE_INVULNERABLE)
    Ignores = 1 << 4,      // a modifier it applies lands through invulnerability (IGNORE_INVULNERABLE)
    UnitPick = 1 << 6,     // unit selection with a projectile, no proof it can miss
    Item = 1 << 5,         // an item (active, or a proc's timer), not a hero's ability
    // Counterspell never blocks it (CITADEL_ABILITY_BEHAVIOR_DONT_TRIGGER_SPELL_BLOCK).
    NoSpellBlock = 1 << 7,
    // Its first modifier is an ordinary debuff that everything else it does
    // depends on: invulnerability, a spell block or unstoppable on the victim
    // when that one is applied stops all of it, Ignores or not
    // (tools/threats.py, GATED).
    Gated = 1 << 8,
    // A blast that also goes off where its flight ends in the open (its
    // range or lifetime), not only on a touch (tools/threats.py, BLAST).
    EndBlast = 1 << 9,
};
}

namespace Effect {
enum : uint16_t {
    Stun = 1 << 0,
    Sleep = 1 << 1,
    Silence = 1 << 2,
    Disarm = 1 << 3,
    Immobilize = 1 << 4,
    Restrict = 1 << 5,     // commands restricted
    Hex = 1 << 6,
    Slow = 1 << 7,
    NoMovement = 1 << 8,   // movement abilities silenced
    NoDash = 1 << 9,
    Lift = 1 << 10,
    Pull = 1 << 11,
    Tether = 1 << 12,
};
}

struct Threat {
    const char* id;          // the ability's VData name
    uint32_t token;          // properties::ability_id(id)
    Delivery delivery;
    uint16_t flags;          // Flag
    float delay;             // AbilityCastDelay, seconds
    float channel;           // AbilityChannelTime, seconds (9999: until stopped)
    float range;             // reach from the caster, units
    float radius;            // how wide it hits, units
    float speed;             // its projectile's or bullet's, units a second
    float size;              // its projectile's trigger radius or bullet's radius, units
    float tracking;          // seconds a homing projectile follows its target
    float lock;              // a lock-on's seconds to lock on (TimeToGainLockonStack)
    float cone;              // a lock-on's cone, degrees (LockonConeAngle)
    float after;             // seconds from going off (or the hit) to when it lands: StunDelay, DetonationDelay...
    uint16_t effects;        // Effect
    Prediction prediction = Prediction::Unsupported;
    float gravity = 0;       // its projectile's or bullet's gravity scale (x sv_gravity)
    bool has(uint16_t f) const { return (flags & f) != 0; }
    bool blast() const {
        return prediction == Prediction::Blast && (delivery == Delivery::Projectile || delivery == Delivery::Bullet) &&
               !has(Flag::UnitPick) && tracking <= 0 && speed > 0 && radius > 0;
    }
    bool charged() const { return prediction == Prediction::Charged; }
    bool sidesteppable() const {
        return prediction == Prediction::Direct &&
               (delivery == Delivery::Projectile || delivery == Delivery::Bullet) &&
               !has(Flag::UnitPick) && tracking <= 0 && speed > 0 && after <= 0;
    }
    bool placed() const { return prediction == Prediction::ArmedBlast || prediction == Prediction::Stake; }
    // Flown until it goes off on the first thing it meets on the victim's
    // side or the world: a blast, or Stake's bullet, which captures there.
    bool goes_off() const {
        return blast() || (prediction == Prediction::Stake && delivery == Delivery::Bullet && speed > 0 && radius > 0);
    }
    bool attached() const { return prediction == Prediction::Charge || prediction == Prediction::Sticky; }
    bool timed() const {
        return attached() || prediction == Prediction::Combustion || prediction == Prediction::Venom ||
               prediction == Prediction::Escape || prediction == Prediction::Daggers || prediction == Prediction::Timer;
    }
    // A timer on its victim that lands wherever they are: Venom, a proc's, a
    // channel's.
    bool on_victim() const { return prediction == Prediction::Venom || prediction == Prediction::Timer; }
    bool dashable() const {
        return sidesteppable() || blast() || charged() || placed() || (timed() && !on_victim()) ||
               (prediction == Prediction::Pulse && delivery == Delivery::Around && radius > 0) || spot();
    }
    bool spot() const {
        return prediction == Prediction::Spot && delivery == Delivery::Ground && radius > 0 && after > 0;
    }
    bool predictable() const { return prediction != Prediction::Unsupported; }
    bool cued() const { return prediction == Prediction::Cued; }
    bool does(uint16_t e) const { return (effects & e) != 0; }
    // Whether its hit lands on a hero that is invulnerable when it arrives.
    // A gated one doesn't: its gate is stopped like any debuff.
    bool through_invulnerable() const {
        return (flags & (Flag::Through | Flag::Ignores)) != 0 && !(flags & Flag::Gated);
    }
    // Whether a Counterspell up when it lands blocks it.
    bool spell_blockable() const { return !has(Flag::NoSpellBlock); }
};

// Apollo's numbers the cue models rest on (features/combat/fencer), the
// data's base values (tools/threats.py, FENCER). Lengths in units.
struct Fencer {
    float sigil_delay;         // Disengaging Sigil's AbilityCastDelay: the mark to the explosion
    float sigil_radius;        // SigilRadius
    float riposte_window;      // Riposte's ParryWindow: the first deflection to the earliest dash
    float riposte_grace;       // DashGraceWindow: how long after that the dash can still start
    float riposte_speed;       // DashSpeed
    float riposte_radius;      // DashRadius: the hit, around Apollo's centre
    float riposte_range;       // AbilityCastRange: how far the dash goes
    float lunge_delay;         // Flawless Advance's AbilityCastDelay: the press to the dash
    float lunge_dash_speed;    // DashSpeed: the dash before the hold
    float lunge_dash_range;    // DashRange
    float lunge_hold_min;      // HoldDurationMin: the shortest hold
    float lunge_hold_max;      // HoldDurationMax: the release is forced then
    float lunge_length;        // SlashLength: the stab's reach past the attack dash
    float lunge_radius;        // SlashRadius
    float lunge_attack_speed;  // AttackingDashSpeed: the attack dash at the release
    float lunge_attack_base;   // AttackDashRange
    float lunge_attack_range;  // AttackDashRange, with every upgrade
    float lunge_settle;        // m_flPostAttackDuration: the attack dash's end to the stab
    float ult_delay;           // Itani Lo Sahn's AbilityCastDelay: the windup to the earliest release
    float ult_range;           // DashRange, with every upgrade
    float ult_radius;          // DashRadius: the hit, around Apollo's centre along the dash
    float ult_speed;           // DashSpeed
};
const Fencer& fencer();

// By the ability's VData name, or by its token; null when it isn't a kit
// ability, an active item that reaches enemies or a proc's timer.
const Threat* by_id(const char* id);
const Threat* by_token(uint32_t token);
// The whole table.
const Threat* all(int& count);
const char* delivery_name(Delivery d);
// The effects in plain words ("stun, silence"), into `out`.
void effect_names(uint16_t effects, char* out, int size);
// The most any ability or item cuts a victim's ground dash by, percent,
// across upgrade levels (MOVEMENT_GROUND_DASH_REDUCTION_PERCENT, from the
// VData). Most slows shorten the dash this way instead of stopping it.
float most_dash_cut();
float dash_cut(uint32_t ability, bool self);

} // namespace gk::game::threats
