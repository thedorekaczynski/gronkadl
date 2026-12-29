#pragma once
// features/parry/logic - when to press parry. Pure.
//
// The parry is up from its press for the VData's m_flActiveTime (0.75 s).
// The server tries a queued victim's parry every tick before it deals the
// damage, so a parry up at any tick from the hit's queueing to its deadline
// blocks it: the press must be up by the latest and still up at the
// earliest. A press is held back while the earliest is further off than
// the parry lasts.
#include "features/combat/incoming.h"
#include "features/parry/melee_data.generated.h"
#include "features/combat/threats.h"
#include "game/modifiers.h"

namespace gk::game::particles { struct Particle; }

namespace gk::parry {

// Covered: our spell window, up since `start` until parry_end with
// `success_end`, still up when the hit lands.
enum class SpellState { Unavailable, Ready, Covered };
SpellState spell_state(bool equipped, bool cooling, bool disabled, bool protected_now, bool castable,
                       float now, float start, float cooldown_end, float duration, float latest, float tick,
                       float success_end = 0);

// How far into Counterspell's window a hit is placed, as a share of it:
// pressed once the hit is that close. The middle for most, so a hit a little
// sooner or later than foreseen still falls inside. A tracked item's flight
// is foreseen as the soonest it can reach you (it steering at you every
// tick), and a dash, a teleport or a run only makes it later: less before
// it, more after.
constexpr float kSpellPlace = .5f, kSpellPlaceTracked = .3f;
float spell_place(bool tracked);
// A hit whose hold has no end (Place::Earliest) gets the window this many
// ticks before its earliest: it can come later, never sooner.
constexpr float kSpellOpenEarly = 2;

// First supported spell reaching us during one confirmed parry window.
// `areas`: only where a blast or Stake is known to land, for the pass after
// the dash and the guards (those leave the area first); otherwise all the
// rest. A cued hit (Apollo's kit) by its Danger::place.
int spell_pick(const combat::threats::Danger* dangers, int n, float tick, float duration, bool areas = false);
// The latest the window must cover for `d` once picked: its own, or for a
// hold with no end, a little past its earliest.
float spell_latest(const combat::threats::Danger& d, float tick, float duration);

// Whether Counterspell can ever answer `t`: its window blocks it, and it is
// a kind the parry can be timed against: a tracked item, Telekinesis, a
// straight shot, a bomb on a timer, a blast or Stake where it lands, a hit
// timed from its cue (Apollo's kit), or a timer read from your own
// modifiers (Knockdown, Hotel Guest's checkout, Lash's Death Slam, Rem's
// Naptime).
bool spell_can(const game::threats::Threat& t);
// Whether a Counterspell ready now can take `d` when its moment comes: a
// kind spell_pick answers, its whole hit inside one window, and time left
// for a press. Which attacks it is set to answer is the caller's.
bool spell_takes(const combat::threats::Danger& d, float tick, float duration);

// A hit that lands when a timer on us runs out: Knockdown's stun, Hotel
// Guest's checkout. Recompute it on each command so a dispel, expired timer
// or new pawn cannot leave a scheduled press. Due when the end sits in the
// middle of a Counterspell window pressed now; one press per timer.
struct Pending {
    uint32_t pawn = 0, serial = 0;
    float applied = 0, left = 0;
    bool due(float tick, float window, const Pending& answered) const;
};
Pending knockdown(uint32_t pawn, const game::modifiers::DelayedStun* timers, int n, float clock, float tick);

// Hotel Guest's checkout hit (docs/dodge.md, Hotel Guest): Damage, plus
// LateCheckoutDamage when we stay until the end, dealt the tick the hotel's
// timer on us (game/modifiers' checkout) runs out. It is spirit damage from
// an enemy ultimate with no bypass, so a Counterspell up then zeroes it.
// Reaching the exit first removes the timer, and its smaller hit lands at
// once: that one has no warning. `clock` is the ability clock.
Pending checkout(uint32_t pawn, const game::modifiers::Checkout& timer, float clock, float tick);

// Rem's Naptime on us (docs/dodge.md, Naptime): the server puts to sleep
// each enemy its gaze held on the channel's last tick, the tick the channel
// completes, `start` plus `length` (AbilityChannelTime with Rem's items). A
// channel ended early (a stun) puts no one to sleep. The sleep is an
// ordinary debuff from an enemy ultimate, so a Counterspell up then refuses
// it. `gazed`: the gaze holds us now. `start` is on the ability clock, like
// `clock`. The press is one per channel: `caster` is its serial and `start`
// its applied, and a start within `length` of the one `answered` is the
// same channel, as an estimate from a particle moves a little each command.
Pending naptime(uint32_t pawn, bool gazed, uint32_t caster, float start, float length, float clock, float tick,
                const Pending& answered);
// The client's class for the gaze's modifier on its victims (the data's
// citadel_modifier_familiar_staring), for game/modifiers' has().
inline constexpr const char* kGazeModifier = "CCitadel_Modifier_Familiar_Staring";

// The two portal particles identify the position and caster separately.
// Particle times use the monotonic clock. Lead includes command travel.
combat::incoming::Danger portal(const game::particles::Particle* ps, int n, const game::World& w,
                                const combat::incoming::Body& body, double now, float lead, float tick);

// Lash's Death Slam on us (docs/dodge.md, Lash and Death Slam). The grab
// needs a full lock: it comes when the lock fills (the taut cable, the
// locking rope's appearance plus TimeToGainLockonStack while the lock runs
// unbroken) at the soonest and at the channel's end at the latest. The
// parry's cooldown outlasts the channel, so there is one Counterspell window
// per slam, and the press puts its start kSlamEarly ticks before the lock
// fills: from the locking rope on us, or from the taut cable once it shows
// with no press yet, while the channel can still grab. `press` is due when
// a press should go out now (its `left` at least a tick, its `applied` the
// rope's time); `lock_in` is the seconds from that press arming the window
// to the lock filling, negative when it has filled. `answered` is the last
// slam pressed for: one press per slam. Particle times use the monotonic
// clock; `lead` is how far ahead a command sent now runs.
constexpr int kSlamEarly = 2;
struct Slam {
    Pending press;
    float lock_in = 0;
    bool taut = false;
};
Slam slam(const game::particles::Particle* ps, int n, const game::World& w, double now, float lead, float tick,
          float window, const Pending& answered);

// Our parry, in server time.
struct Own {
    bool known = false;
    float start = 0;              // m_flParryStartTime
    float active = 0;             // m_flActiveTime
    float cooldown_end = 0;       // m_flCooldownEnd
    float success_end = 0;        // m_flParrySuccessEndTime; 0 unread (parry_end)
};

enum class Act : uint8_t {
    Idle,          // nothing coming
    Press,         // press now
    Wait,          // coming, too far off: the parry would end first
    Covered,       // our parry is up through the latest it lands
    Late,          // it lands before a press now could be up
    Cooldown,      // the parry isn't ready
    Unparryable,   // the attack can't be parried
    Pressed,       // pressed, waiting for the parry to start
    Unknown,       // our parry didn't read
};
const char* act_name(Act a);

struct Decision {
    Act act = Act::Idle;
    combat::incoming::Danger danger;   // the one decided on
};

// A heavy melee known only by its sounds (game/sounds), in a match hosted
// elsewhere: the attacker's charge sound at `hold` and its lunge sound at
// `lunge` (0 when not heard yet), in core/clock seconds like `now`. The
// lunge follows the charge by kHoldToLunge (the VData's 0.55 s heavy hold
// less the 0.2 s a light can be held; 0.358 and 0.360 s measured live). Its
// hit is queued anywhere from the lunge's start (contact) to its end
// (kLunge, the heavy movement curve's length) and dealt up to `delay_max`
// after. `earliest` and `latest` are seconds from a press sent now
// reaching the server, `rtt` the round trip. False when it's over, or the
// charge is too old to still become a lunge.
constexpr float kHoldToLunge = .355f, kLunge = melee_data::kHeavySpeedDomain;
bool heard_window(double hold, double lunge, double now, float rtt, float delay_max, float& earliest, float& latest);

// How long before the soonest a hit can be queued (`earliest`, seconds) a
// parry lasting `active` should be pressed, for a hit dealt by `latest` at
// the last: half the room the parry has beyond the span, so the round
// trip's jitter and the sounds' timing can be off either way, but at least
// two ticks and at most 0.1 s, so a lunge steered off us before then costs
// nothing. Pure.
float press_lead(float earliest, float latest, float active, float tick);

// One press per parry. A press restarts a parry that is already up (the
// server's parry start sets m_flParryStartTime and m_flParryActiveTime
// anew), and the client sees a press only a round trip after it is sent.
// So a press is never repeated for the threat it answered (`key`, 0 for
// none kept), and after a press no other goes out, on any path, until the
// parry it raised would be over: `active` (m_flParryActiveTime) from when
// the press can show, `lag` after it is sent. An unread length holds for
// the longest a parry can be up. Times are core/clock seconds: the game's
// time can step back between commands. Pure.
// Once the parry a press raised is over (a block ends it early: parry_end),
// or the press raised none, the gate is released: no hold left, and with
// `forget` the threat it answered may be pressed for again.
struct PressGate {
    double at = -1;      // when the last press went out; negative for never
    float hold = 0;      // seconds after it that no press goes out
    float lag = 0;       // seconds after it the parry it raised should show
    uint64_t key = 0;    // what it answered; 0 for nothing kept
    bool open(double now, uint64_t key) const;
    void pressed(double now, uint64_t key, float active, float lag);
    void release(bool forget);
};

// When a parry that started at `start` and lasts `active` is over: at its
// success end (m_flParrySuccessEndTime, a block's time plus 0.3 s) when it
// blocked a hit after it started, since the server ends it there; else when
// its time runs out. Pure.
float parry_end(float start, float active, float success_end);

// The parry a press raised, which started at `raised`, as the client reads
// the parry now (`start`, `active`, `success_end`) at `clock`, all on the
// abilities' clock. A block zeroes the server's start and sets the success
// end: still that parry, over at its success end. A start that is neither
// is a newer parry. Pure.
enum class Raised : uint8_t { Up, Over, Other };
Raised raised(float raised_at, float start, float active, float success_end, float clock, float tick);

// Match at most one new start to a press. Visibility is measured on the
// monotonic client clock. Only a locally hosted match has a server sample.
struct Feedback {
    uint32_t pawn = 0;
    float previous = 0;
    double sent = 0, expires = 0;
    float server = -1, expected = 0;
    bool observe(uint32_t current, float start, double time);
};

// `now` server time; `tick` seconds a tick; `pressed_at` when we last
// pressed (server time, negative for never); `retry` seconds after a press
// with no parry started before pressing again.
Decision decide(const combat::incoming::Danger* d, int n, const Own& own, float now, float tick, float pressed_at,
                float retry);

} // namespace gk::parry
