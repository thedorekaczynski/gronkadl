#pragma once
// features/combat/threats - each enemy ability that will land on a hero:
// which, from whom, how soon, until when, and whether invulnerability on the
// victim stops it. Built from the server's own cast state (game/casting: in
// its cast delay or channelling, the caster's aim), the projectiles in
// flight (game/world, UnitKind::Projectile and the owl), the victim's path
// ahead, and each ability's row in the game's data (game/threats).
//
// How each delivery is judged (game/threats.h, Delivery):
//   Unit, Homing   Telekinesis uses the server's selected pawn during the
//                  cast delay. Tracked items wait for a confirmed projectile
//                  target. Other casts can only estimate the pick from aim
//                  and range. Homing flight steers toward the moving body.
//   Projectile, Bullet  straight along the caster's aim from its eye at its
//                  speed: the first tick it touches the victim's body. Ones
//                  already in flight: from where they are, along their own
//                  velocity, or chasing the victim while a homing one tracks.
//   Aimed          the victim's body within its reach along the aim and its
//                  radius off the line, when it goes off and over its channel.
//   Around         the victim within its radius of the caster's feet.
//   LockOn         the victim within its reach and its cone (LockonConeAngle,
//                  taken as the angle off the aim: the wider reading) of the
//                  caster's aim: locked its lock time after it goes off, and
//                  can lock again until the channel ends. A full lock isn't
//                  lost to invulnerability, so it has to be up before then.
//   Timed          attached modifiers, escape marks and pending explosions
//                  require live deadlines and centers (combat/timed).
// Ability bullets the server says were fired (game/fired, GE_FireBullets)
// are judged from the message: its origin, direction, speed, radius and
// range, aged from when it arrived. A cast whose bullet a message covers
// isn't judged from the caster's aim as well.
//
// Time: every danger's `earliest` counts from when the command being built
// runs on the server. What the client sees of a projectile or a bullet is a
// snapshot that much older (game/net: the commands' lead, and a tick of
// interpolation), so it is flown forward by that age first. A cast read from
// the match's server is already in the server's time.
//
// A tracked item's victim: the server's target when the match's server is
// in this process. Elsewhere the client isn't sent it, but a homing
// projectile flies at its target from its launch and turns toward it every
// tick: once its heading (its first step from its launch point in the world
// it first shows in, then its own move, Unit::motion) is on you and clearly off every
// teammate (heading_on), you are taken as the victim (Danger::inferred) for
// the rest of its flight.
// The victim is a vertical capsule (incoming::Body). A projectile or bullet
// falls at sv_gravity times its own scale (Threat::gravity, or the fire
// message's).
// Blasts (Threat::blast: Pillow Toss) go off on the first thing they touch:
// a line for the direct hit and an area where they would land otherwise
// (from_blast).
#include "core/base.h"
#include "features/combat/incoming.h"
#include "features/combat/intercept.h"
#include "game/fired.h"
#include "game/kit.h"
#include "game/threats.h"
#include "game/world.h"
#include <cstdint>

namespace gk::game::particles { struct Particle; }

namespace gk::combat::threats {

enum class Stage : uint8_t { Casting, Channelling, Flying, Impact };
const char* stage_name(Stage s);

// Where a protection window goes on a hit (Threat::cued). Centre: its middle
// on the hit, so one a little sooner or later still falls inside. Latest: its
// end on `latest`, for a hit the caster times by a hold the game cuts short
// (the forced release lands last; an early one may land before the window).
// Earliest: its start just before `earliest`, for a hold with no end: the
// hit comes then or later, never sooner.
enum class Place : uint8_t { Centre, Latest, Earliest };

struct Danger {
    uint32_t attacker = 0;                       // the caster's pawn handle
    uint32_t victim = 0;
    const game::threats::Threat* threat = nullptr;
    const game::kit::Ability* kit = nullptr;     // for its name and icon
    Stage stage = Stage::Casting;
    float earliest = 0;                          // seconds from now it lands
    float latest = 0;                            // seconds from now it can still land (a channel's end)
    bool selected = false;                       // victim confirmed by a matching target handle
    bool sure = false;                           // in flight and touching the victim's path: no pick to guess
    // A body in front (a teammate, a trooper) is predicted to take it first.
    // The dash still clears it, since that body may step aside; guards don't
    // spend a cooldown on it.
    bool shielded = false;
    bool stoppable = false;                     // invulnerability on the victim when it lands stops it
    bool inferred = false;                       // the victim judged from a homing projectile's heading
    Place place = Place::Centre;                 // a cued hit's: where a protection window goes on it
    uint32_t source = 0;                         // what it comes from: the projectile's or cast ability's handle, a shot's id
    float distance = 0;                          // from the caster or the projectile to the victim, units
    // A lock-on's time to lock: protection may end before `latest` by less
    // than this, since no new lock can fill in what's left.
    float grace = 0;
    // A straight flight (a projectile or bullet that doesn't home): where it
    // is `launch` seconds from now (a cast's going off; 0 for one in flight,
    // negative for a bullet out already), its velocity and radius, and how
    // long it flies from then. Stepping aside dodges it
    // (features/combat/sidestep).
    bool line = false;
    // A fixed center with a bounded time of first impact. The effect radius
    // is independent of the carrier's collision radius.
    bool area = false;
    V3 center{};
    float radius = 0;
    V3 from{};
    V3 velocity{};               // units a second
    float gravity = 0;           // units a second squared it falls by (sv_gravity x its scale); 0 straight
    float launch = 0;
    float size = 0;
    float life = 0;
    bool spatial() const { return line || area; }
    // Where a line is `t` seconds from now.
    V3 line_at(float t) const {
        const float tau = t - launch;
        return from + velocity * tau - V3{0, 0, .5f * gravity * tau * tau};
    }
};

constexpr float kPickAngle = 12;                 // degrees off the aim a picked hero may be
constexpr float kAhead = 3;                      // seconds looked ahead

struct Victim {
    uint32_t handle = 0;
    Track path;                                  // feet, from now
    incoming::Body body;
};

struct Caster {
    uint32_t handle = 0;
    V3 eye{};                                    // where it aims from
    V3 aim{};                                    // unit vector it faces
    V3 feet{};
    uint32_t picked = 0;   // confirmed target, if known
};

// A cast's timing, seconds from now. `goes_off` is negative for one that
// went off already (a bullet still flying from it).
struct Timing {
    float goes_off = 0;
    float channel = 0;                           // the channel after it goes off; 0 for none
};

// One cast against one victim. Pure.
bool from_cast(const game::threats::Threat& t, const Caster& c, const Timing& tm, const Victim& v, Danger& out);

// Telekinesis on `v` from its cast particle (m_TargetParticle), for a
// match whose server isn't in this process. The particle is created as the
// cast starts, on the hero it lifts, by an enemy hero in `heroes` holding
// it (combat/cues); the lift comes the data's cast delay later. `since`:
// seconds since the particle arrived; `seen_age`: how much older than the
// command's run what the client sees is. Pure.
bool lift_from_particle(const game::particles::Particle& p, const game::Hero* heroes, int n, const Victim& v,
                        float since, float seen_age, Danger& out);

// A hit at the point a cast was aimed at on the ground (Threat::spot): it
// lands `goes_off` seconds from now on everyone within `radius` of `at`, on
// the server's next think at or past then (up to kSpotThink later). Pure.
constexpr float kSpotThink = .1f;
bool from_spot(const game::threats::Threat& t, V3 at, float radius, float goes_off, const Victim& v, Danger& out);

// One projectile in flight against one victim. Pure.
struct Flying {
    V3 at{}, velocity{};
    float radius = 0;                            // its trigger radius
    float launch_speed = 0;                      // first sample before velocity is available
    float life = kAhead;                         // seconds it has left
    uint32_t target = 0;                         // confirmed target, if known
    float tracking = 0;                          // seconds it still steers at its target
    float age = 0;                               // seconds the sample is older than the command's run
    float gravity = 0;                           // units/s^2 downward (sv_gravity x its scale); 0 straight
};
bool from_projectile(const game::threats::Threat* t, const Flying& p, const Victim& v, Danger& out);

// Where `seen` lies on the arc a projectile was launched on (its launch
// point and velocity, falling at `gravity`), found from how far it has gone
// across the ground, so no clock is needed. False when the launch is
// unreadable, near vertical, or `seen` is off the arc by more than the
// tolerance (it bounced, turned or was slowed). Pure.
struct ArcFit {
    float flown = 0;   // seconds since the launch
    float off = 0;     // units between `seen` and the arc at that time
    V3 velocity{};     // the arc's velocity then
};
bool fit_launch(V3 launch_at, V3 launch_velocity, float gravity, V3 seen, ArcFit& out);

// One ability bullet the server said was fired (GE_FireBullets, as an
// ability bullet), `age` seconds ago, against one victim: where it is now
// along its own direction, at its speed (the message's, else the threat's),
// until its range (the message's max range, else the threat's), falling at
// `sv_gravity` times its scale (the message's, else the threat's). Pure.
bool from_shot(const game::threats::Threat* t, const game::fired::Shot& s, float age, const Victim& v, Danger& out,
               float sv_gravity = 0);
// The same shot as a flight, aged `age` seconds. False when it is spent.
bool shot_flight(const game::threats::Threat* t, const game::fired::Shot& s, float age, float sv_gravity, Flying& out);

// Something a blast goes off on before it reaches you (a teammate, a
// trooper of yours): its feet at the command's time, its velocity and its
// body.
struct Mark {
    V3 feet{}, velocity{};
    incoming::Body body;
};
// The fraction of `from`..`to` clear of the world (players and NPCs don't
// stop it); false when unknown.
using Trace = bool (*)(V3 from, V3 to, float& fraction);
// What is known of a flight's way through the world, in seconds from its
// sample: clear up to `clear`, meeting the world at `wall` (-1: not found
// yet). Kept from command to command, each part is traced once.
struct Arc {
    float clear = 0;
    float wall = -1;
};
constexpr int kArcTraces = 12;   // chords traced per call at most
// A blast (Threat::blast: a projectile or bullet that goes off on the first
// thing it touches) against one victim. It is flown, falling, from where it
// is until it touches one of `marks` or the world, or its life ends (then
// it goes off on nothing). Up to two dangers into `out`, sharing a source:
//   - a line, when it touches the victim on the way: the direct hit, and its
//     path past the victim up to where it would go off otherwise;
//   - an area of `radius` around where it goes off on a mark or the world,
//     when that reaches the victim or a line was written.
// Unknown geometry ends the flight unjudged: no area. Returns how many.
// `arc`, when given, is what an earlier call learned of this flight, moved
// to this sample; it is traced on from there and updated.
int from_blast(const game::threats::Threat& t, const Flying& p, float radius, const Mark* marks, int n_marks,
               Trace trace, const Victim& v, Danger out[2], Arc* arc = nullptr);

// A reviewed straight flight may have both a projectile and a weapon
// record. A matching ability bullet is authoritative for that shot.
bool accepts_shot(const game::threats::Threat& t, const game::fired::Shot& s);

// A charged shot is a gun bullet with the ability's radius override.
// The shooter's kit and the matching charge or ability identify it.
bool charged_shot(const game::threats::Threat& t, const game::fired::Shot& s,
                  double charge_start, double charge_end, float tick);

// Whether a homing projectile's heading is on you: of its last `n` samples,
// degrees off the line to you (`off_you`) and to the nearest teammate
// (`off_mate`, negative when none), at least kHeadingSamples read (both
// non-negative where a teammate exists), the middle value off you within
// kHeadingOn and the teammates' at least kHeadingApart further off. Pure.
// One sample is enough: a tracked projectile flies at its target from its
// launch, and every tick of waiting comes off the time to answer it.
constexpr int kHeadingSamples = 1;
constexpr float kHeadingOn = 10, kHeadingApart = 8;
bool heading_on(const float* off_you, const float* off_mate, int n);

// Whether a sphere at `p` of `radius` touches the victim's body with its
// feet at `feet`. Pure.
bool touches(V3 p, float radius, V3 feet, const incoming::Body& b);

// Game thread: every enemy ability that will land on the local player, the
// soonest first. `casts` (may be null) gets how many enemy casts were under
// way. 0 when none.
int scan(const game::World& w, Danger* out, int max, int* casts = nullptr, int command_tick = -1);
float radius_of(uint32_t owner, const game::threats::Threat& t);

} // namespace gk::combat::threats
