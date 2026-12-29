#include "features/parry/logic.h"
#include "features/combat/cues.h"
#include <cstring>
#include <cmath>

namespace gk::parry {

namespace {
namespace pt = game::particles;
namespace inc = combat::incoming;
namespace md = melee_data;

const pt::Point* position(const pt::Particle& p, int cp) {
    for (int i = 0; i < p.points; ++i)
        if (p.point[i].point == cp && p.point[i].positioned) return &p.point[i];
    return nullptr;
}

float radius(const pt::Particle& p) {
    const auto* cp = position(p, 2);
    if (!cp) return 0;
    const V3 v = cp->position;
    return v.x > 0 && v.x == v.y && v.x == v.z && std::isfinite(v.x) ? v.x : 0;
}

// A caster's scaling can change during the telegraph. Bound the drift
// relative to the advertised size so a different upgrade cannot cross-pair.
bool same_size(float warning, float cast) {
    return warning > 0 && cast > 0 && std::fabs(warning - cast) <= .01f * warning;
}
} // namespace

inc::Danger portal(const pt::Particle* ps, int n, const game::World& w, const inc::Body& body,
                   double now, float lead, float tick) {
    if (!ps || !body.measured || !w.local.pawn || !(tick > 0 && tick < .1f && lead >= 0 && lead < 1)) return {};
    constexpr auto ability = "viscous_telepunch";
    // Each state advances at most once per tick, including a zero-length
    // self telegraph. At 64 Hz the three transitions take 29 + 1 + 13 ticks.
    const auto phase = [tick](float s) { return std::fmax(1.f, std::ceil(s / tick)) * tick; };
    const float first = phase(md::kPortalTime), rest = phase(md::kSelfTime) + phase(md::kPunchWindup);
    inc::Danger best;
    for (int i = 0; i < n; ++i) {
        const auto& p = ps[i];
        if (p.destroyed || p.attach != pt::kWorldOrigin || !(now >= p.time && p.time > 0) ||
            !p.has_field(ability, "m_PortalParticle")) continue;
        const auto* at = position(p, 0);
        const auto* axis = position(p, 1);
        if (!at || !axis || !(distance(at->position, axis->position) < 1)) continue;
        game::melee::Punch punch;
        punch.at = at->position;
        punch.normal = axis->forward;
        punch.radius = radius(p);
        punch.half_height = md::kPunchHeight;
        if (!punch.radius) continue;
        // The warning has no owner. Pair it only with one consistent cast,
        // including its actual, possibly upgraded radius. Release lets a
        // particle play out. A destroy cancels it.
        const pt::Particle* paired = nullptr;
        for (int j = 0; j < n; ++j) {
            const auto& c = ps[j];
            if (c.destroyed || !c.has_field(ability, "m_CastParticle") || !(c.time <= now && c.time > p.time) ||
                std::fabs(c.time - p.time - first) > 4 * tick || !same_size(punch.radius, radius(c))) continue;
            if (paired) { paired = nullptr; break; }
            paired = &c;
        }
        combat::cues::Cue owner;
        if (!paired || paired->entity < 0 || paired->point_entity(3) != paired->entity ||
            !combat::cues::read(*paired, w.hero, w.heroes, w.local.pawn, owner) || owner.target ||
            (int)(owner.caster & 0x3fff) != paired->entity) continue;
        punch.radius = radius(*paired);
        // A single cast could also fit two nearby warnings of equal size.
        for (int j = 0; j < n; ++j) {
            const auto& q = ps[j];
            if (j != i && !q.destroyed && q.attach == pt::kWorldOrigin && q.has_field(ability, "m_PortalParticle") &&
                std::fabs(paired->time - q.time - first) <= 4 * tick && same_size(radius(q), punch.radius)) {
                paired = nullptr;
                break;
            }
        }
        if (!paired) continue;
        const float expected = float(p.time + first + rest - now);
        const float left = std::fmin(expected, float(paired->time + rest - now)) - lead;
        if (!(left >= tick) || (best.coming() && best.earliest <= left)) continue;
        const V3 feet = w.local.origin + w.local.velocity * (left + .5f * lead);
        inc::Impact impact;
        if (!inc::punch_overlap(punch, feet, body, impact)) continue;
        best.from = inc::From::Punch;
        best.attacker = owner.caster;
        best.parryable = true;
        best.earliest = left;
        best.latest = std::fmax(expected, float(paired->time + rest - now)) + tick;
        best.impact = impact;
    }
    return best;
}

Slam slam(const pt::Particle* ps, int n, const game::World& w, double now, float lead, float tick, float window,
          const Pending& answered) {
    static const auto* ability = game::threats::by_id("citadel_ability_lash_ultimate");
    if (!ps || !ability || !ability->spell_blockable() || !w.local.pawn || !(ability->lock > 0) ||
        !(ability->channel > ability->lock) ||
        !(tick > 0 && tick < .1f && lead >= 0 && lead < 1 && window > 2*tick && window < 5)) return {};
    // Newest first: the taut cable replaces the locking rope the tick the
    // lock fills, and the grab's rope replaces the taut one. A rope removed
    // without a taut one means the lock was lost; a taut one removed, that
    // the slam on us is over.
    for (int i = 0; i < n; ++i) {
        const auto& p = ps[i];
        combat::cues::Cue c;
        if (!combat::cues::read(p, w.hero, w.heroes, w.local.pawn, c) || !c.you) continue;
        const char* phase = combat::cues::slam_phase(p, c);
        if (!phase) continue;
        const bool taut = !std::strcmp(phase, "locked");
        if ((!taut && std::strcmp(phase, "locking")) || c.ended || !(p.time > 0 && now >= p.time)) return {};
        for (int j = 0; j < w.heroes; ++j)
            if (w.hero[j].handle == c.caster && !w.hero[j].alive) return {};
        const float since = float(now - p.time);
        // Seconds from a press sent now arming the window to the lock
        // filling: the grab's soonest. Negative once it has filled.
        const float lock_in = (taut ? 0.f : ability->lock) - since - lead;
        // The rope appears a cast delay into the channel, so the channel
        // (and the latest grab) ends `channel` after it.
        const float rope_at = float(p.time) - (taut ? ability->lock : 0.f);
        if (answered.pawn == w.local.pawn && answered.serial == c.caster &&
            std::fabs(rope_at - answered.applied) < ability->channel) return {};
        if (lock_in > kSlamEarly * tick) return {};
        // The press is late. From the taut cable: any part of the window
        // before the channel ends still counts. From the rope: the taut
        // one shows a round trip after the lock fills; a rope still locking
        // well past that is a paused lock, so the taut cable decides.
        if (taut ? since + lead + tick >= ability->channel - ability->lock : lock_in < -(lead + 4 * tick)) return {};
        return {{w.local.pawn, c.caster, rope_at, std::fmax(lock_in, tick)}, lock_in, taut};
    }
    return {};
}

bool Feedback::observe(uint32_t current, float start, double time) {
    if (!pawn || pawn != current || !(sent <= time && time <= expires) || start < previous) {
        pawn = 0;
        return false;
    }
    if (!(start > previous && start > 0) || !std::isfinite(start)) return false;
    pawn = 0;
    return true;
}

Pending knockdown(uint32_t pawn, const game::modifiers::DelayedStun* timers, int n, float clock, float tick) {
    static const auto* item = game::threats::by_id("upgrade_target_stun");
    Pending next;
    if (!pawn || !timers || !item || !(item->after > 0 && tick > 0 && clock > 0) ||
        !std::isfinite(clock) || !std::isfinite(tick)) return next;
    for (int i = 0; i < n; ++i) {
        const auto& s = timers[i];
        // The delay is non-reducible. A different duration needs its own
        // timing evidence. Allow one tick for rounding at application.
        if (!s.serial || s.serial == UINT32_MAX || s.ability != item->token ||
            !(s.applied > 0 && s.applied <= clock && std::fabs(s.duration - item->after) <= tick)) continue;
        const float left = s.duration - (clock - s.applied);
        if (left >= tick && (!next.serial || left < next.left))
            next = {pawn, s.serial, s.applied, left};
    }
    return next;
}

Pending checkout(uint32_t pawn, const game::modifiers::Checkout& c, float clock, float tick) {
    // The timer's own length decides when it ends: the data makes it
    // AbilityDuration, not reducible.
    if (!pawn || !c.serial || c.serial == UINT32_MAX || !(tick > 0 && clock > 0) || !std::isfinite(clock) ||
        !std::isfinite(tick) || !(c.applied > 0 && c.applied <= clock) || !(c.duration > 0 && c.duration < 30) ||
        !std::isfinite(c.duration)) return {};
    const float left = c.duration - (clock - c.applied);
    if (!(left >= tick)) return {};
    return {pawn, c.serial, c.applied, left};
}

Pending naptime(uint32_t pawn, bool gazed, uint32_t caster, float start, float length, float clock, float tick,
                const Pending& answered) {
    if (!pawn || !gazed || !caster || !(tick > 0 && clock > 0) || !std::isfinite(clock) || !std::isfinite(tick) ||
        !(length > 0 && length < 30) || !std::isfinite(start) || !(start > 0 && start <= clock + tick)) return {};
    if (answered.pawn == pawn && answered.serial == caster && std::fabs(start - answered.applied) < length) return {};
    const float left = start + length - clock;
    if (!(left >= tick)) return {};
    return {pawn, caster, start, left};
}

bool Pending::due(float tick, float window, const Pending& answered) const {
    // Put expiry in the middle of the window. A late first observation
    // still works if a full command tick remains.
    return serial && tick > 0 && window > 2 * tick && window < 5 && left >= tick && left <= .5f * window &&
           !(pawn == answered.pawn && serial == answered.serial && applied == answered.applied);
}

SpellState spell_state(bool equipped, bool cooling, bool disabled, bool protected_now, bool castable,
                       float now, float start, float cooldown_end, float duration, float latest, float tick,
                       float success_end) {
    if (!equipped || cooling || disabled || protected_now || !(now > 0 && tick > 0 && duration > 2 * tick &&
        latest >= tick && latest + tick <= duration && duration < 5) || !std::isfinite(start) ||
        !std::isfinite(now) || !std::isfinite(cooldown_end)) return SpellState::Unavailable;
    if (start > 0 && start <= now && parry_end(start, duration, success_end) >= now + latest + tick)
        return SpellState::Covered;
    if (!castable || cooldown_end > now) return SpellState::Unavailable;
    return SpellState::Ready;
}

float spell_place(bool tracked) { return tracked ? kSpellPlaceTracked : kSpellPlace; }

namespace {

// What kind of hit Counterspell can take `d` as, whenever its moment comes.
struct SpellKind {
    bool item = false, lift = false, shot = false, timed = false, landing = false, cued = false;
    bool any() const { return item || lift || shot || timed || landing || cued; }
};

// Whether a cued hit's window goes in now (Danger::place): centred like any
// other; ending on the latest; or opening kSpellOpenEarly ticks before the
// earliest, and still at once once that is past, as the hold goes on.
bool cued_due(const combat::threats::Danger& d, float tick, float duration) {
    namespace th = combat::threats;
    if (!(d.latest >= d.earliest) || !std::isfinite(d.earliest) || !std::isfinite(d.latest)) return false;
    switch (d.place) {
    case th::Place::Centre:
        return d.earliest >= tick && d.latest <= duration - tick && d.latest <= duration * kSpellPlace;
    case th::Place::Latest: return d.latest >= tick && d.latest <= duration - tick;
    case th::Place::Earliest: return d.earliest <= kSpellOpenEarly * tick;
    }
    return false;
}

SpellKind spell_kind(const combat::threats::Danger& d) {
    namespace T = game::threats;
    namespace th = combat::threats;
    SpellKind k;
    const auto* t = d.threat;
    if (!t || t->through_invulnerable() || !t->spell_blockable()) return k;
    // The scanner marks inferred victims only after comparing the
    // projectile's recent motion against us and the nearest teammate.
    const bool flying = d.stage == th::Stage::Flying;
    const bool tracked = d.inferred && d.attacker && d.victim && d.attacker != d.victim &&
                         d.source && d.distance > 0 && std::isfinite(d.distance);
    k.item = (d.selected || tracked) && flying && t->has(T::Flag::Item) &&
             t->prediction == T::Prediction::TrackedItem && t->delivery == T::Delivery::Homing;
    k.lift = d.selected && d.stage == th::Stage::Casting && !strcmp(t->id, "citadel_ability_psychic_lift");
    // Which shots are worth it is the caller's (the attacks it is set to
    // answer).
    k.shot = flying && d.line && d.sure && t->sidesteppable();
    k.timed = t->timed() && d.stage == th::Stage::Impact && d.sure && d.source && (d.selected || d.area);
    // Where a blast or Stake lands, its flight traced to the end.
    k.landing = t->goes_off() && d.area && d.stage == th::Stage::Impact && d.sure && d.source;
    // Timed from its cue (Apollo's kit, combat/fencer), on this victim.
    k.cued = t->cued() && d.sure && d.source && d.attacker && d.victim && d.attacker != d.victim;
    return k;
}

} // namespace

int spell_pick(const combat::threats::Danger* dangers, int n, float tick, float duration, bool areas) {
    if (!dangers || !(tick > 0 && duration > 2 * tick && duration < 5)) return -1;
    int pick = -1;
    for (int i = 0; i < n; ++i) {
        const auto& d = dangers[i];
        const SpellKind k = spell_kind(d);
        if (k.cued) {
            if (areas || !cued_due(d, tick, duration)) continue;
        } else {
            if (!(d.earliest >= tick && d.latest >= d.earliest && d.latest <= duration - tick)) continue;
            // Pressed only once the hit sits well inside the window, so one that
            // comes a little sooner or later than foreseen still falls inside it.
            if (!(d.latest <= duration * spell_place(k.item))) continue;
            if (areas ? !k.landing : !(k.item || k.lift || k.shot || k.timed)) continue;
        }
        if (pick >= 0 && dangers[pick].earliest <= d.earliest) continue;
        pick = i;
    }
    return pick;
}

float spell_latest(const combat::threats::Danger& d, float tick, float duration) {
    namespace th = combat::threats;
    if (d.threat && d.threat->cued() && d.place == th::Place::Earliest)
        return std::fmin(duration - 2 * tick, std::fmax(tick, d.earliest + kSpellOpenEarly * tick));
    return d.latest;
}

bool spell_can(const game::threats::Threat& t) {
    namespace T = game::threats;
    if (t.through_invulnerable() || !t.spell_blockable()) return false;
    // The timers on you, read from your own modifiers and particles.
    for (const char* id : {"upgrade_target_stun", "ability_doorman_hotel", "citadel_ability_lash_ultimate",
                           "ability_familiar_ability01"})
        if (!strcmp(t.id, id)) return true;
    if (!t.predictable()) return false;
    if (t.has(T::Flag::Item) && t.prediction == T::Prediction::TrackedItem && t.delivery == T::Delivery::Homing)
        return true;
    return !strcmp(t.id, "citadel_ability_psychic_lift") || t.sidesteppable() || t.timed() || t.goes_off() ||
           t.cued();
}

bool spell_takes(const combat::threats::Danger& d, float tick, float duration) {
    namespace th = combat::threats;
    if (!(tick > 0 && duration > 2 * tick && duration < 5)) return false;
    const SpellKind k = spell_kind(d);
    // A window placed on the latest or the earliest hit is the cue's to
    // time: one press when it comes.
    if (k.cued && d.place != th::Place::Centre)
        return d.latest >= d.earliest && std::isfinite(d.earliest) && (d.place == th::Place::Earliest || d.latest >= tick);
    if (!(d.earliest >= tick && d.latest >= d.earliest) || !std::isfinite(d.latest)) return false;
    if (!k.any()) return false;
    // The span spell_pick waits to fit into the window when its moment comes.
    return d.latest - d.earliest <= duration * spell_place(k.item);
}

bool heard_window(double hold, double lunge, double now, float rtt, float delay_max, float& earliest, float& latest) {
    if (!(hold > 0 || lunge > 0) || !std::isfinite(now) || !(rtt >= 0 && rtt < 1) || !(delay_max >= 0 && delay_max < 1))
        return false;
    if (!std::isfinite(hold) || !std::isfinite(lunge) || hold < 0 || lunge < 0 ||
        hold > now || lunge > now || (lunge > 0 && lunge < hold)) return false;
    // A charge can warn of immediate contact. Once the expected launch
    // has passed, require its own cue before extrapolating a moving dash.
    if (lunge == 0 && now - hold > kHoldToLunge) return false;
    const double start = (lunge > 0 ? lunge : hold + kHoldToLunge) - rtt;
    earliest = (float)(start - now);
    latest = earliest + kLunge + delay_max;
    return latest >= 0;
}

float press_lead(float earliest, float latest, float active, float tick) {
    if (!(tick > 0) || !(active > 0) || !std::isfinite(earliest) || !std::isfinite(latest)) return 2 * tick;
    const float room = active - (latest - earliest) - tick;
    return std::fmin(std::fmax(2 * tick, room * .5f), std::fmax(2 * tick, std::fmin(.1f, room)));
}

bool PressGate::open(double now, uint64_t k) const {
    if (!std::isfinite(now) || (at >= 0 && now - at < hold)) return false;
    return !(k && k == key);
}

void PressGate::pressed(double now, uint64_t k, float active, float lag_s) {
    at = now;
    key = k;
    lag = lag_s >= 0 && lag_s < 1 ? lag_s : 1.f;
    hold = (active > 0 && active < 5 ? active : 5.f) + lag;
}

void PressGate::release(bool forget) {
    at = -1;
    hold = 0;
    if (forget) key = 0;
}

float parry_end(float start, float active, float success_end) {
    const float full = start + active;
    return success_end > start && success_end < full && std::isfinite(success_end) ? success_end : full;
}

Raised raised(float raised_at, float start, float active, float success_end, float clock, float tick) {
    const bool blocked = !(start > 0) && success_end > raised_at && std::isfinite(success_end);
    if (start != raised_at && !blocked) return Raised::Other;
    const float end = blocked ? success_end : parry_end(start, active, success_end);
    return std::isfinite(clock) && clock >= end + tick ? Raised::Over : Raised::Up;
}

const char* act_name(Act a) {
    switch (a) {
    case Act::Press: return "press";
    case Act::Wait: return "wait";
    case Act::Covered: return "covered";
    case Act::Late: return "too late";
    case Act::Cooldown: return "on cooldown";
    case Act::Unparryable: return "can't be parried";
    case Act::Pressed: return "pressed";
    case Act::Unknown: return "parry not read";
    default: return "idle";
    }
}

Decision decide(const combat::incoming::Danger* d, int n, const Own& own, float now, float tick, float pressed_at,
                float retry) {
    Decision out;
    // The first parryable danger; one that can't be parried is reported
    // only when there is nothing else.
    int pick = -1;
    for (int i = 0; i < n; ++i)
        if (d[i].coming() && d[i].parryable) { pick = i; break; }
    if (pick < 0) {
        for (int i = 0; i < n; ++i)
            if (d[i].coming()) {
                out.act = Act::Unparryable;
                out.danger = d[i];
                return out;
            }
        return out;
    }
    out.danger = d[pick];
    const combat::incoming::Danger& x = d[pick];
    if (!own.known || !(now > 0 && tick > 0 && own.active > 0 && x.earliest >= 0 && x.latest >= x.earliest) ||
        !std::isfinite(now + tick + own.start + own.active + own.cooldown_end + x.latest)) {
        out.act = Act::Unknown;
        return out;
    }

    // The hit is checked against the parry every tick from when it's queued
    // (the earliest) to its deadline (the latest): up at any of them is
    // enough. Up now and still up when it's queued: covered.
    const float up_until = parry_end(own.start, own.active, own.success_end);
    if (own.start > 0 && own.start <= now && up_until > now + x.earliest + tick) { out.act = Act::Covered; return out; }
    // After a block the server still parries every hit it checks before the
    // success end, with the start zeroed.
    if (own.success_end > now + x.earliest + tick && own.success_end - now <= 1) { out.act = Act::Covered; return out; }
    if (pressed_at >= 0 && pressed_at <= now && now - pressed_at < retry && pressed_at > own.start) {
        out.act = Act::Pressed;
        return out;
    }
    if (now < own.cooldown_end) { out.act = Act::Cooldown; return out; }
    // A press now is up from the next tick for `active`.
    if (x.latest < tick) { out.act = Act::Late; return out; }
    if (x.earliest + 2 * tick > own.active) { out.act = Act::Wait; return out; }
    // Keep rechecking aim and movement until two commands remain.
    // A confirmed victim or a spell follows its own deadline.
    if (x.from == combat::incoming::From::Dash && x.earliest > 2 * tick) {
        out.act = Act::Wait;
        return out;
    }
    out.act = Act::Press;
    return out;
}

} // namespace gk::parry
