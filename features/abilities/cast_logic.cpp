#include "features/abilities/cast_logic.h"
#include "features/combat/targets.h"
#include "game/angles.h"
#include <cmath>

namespace gk::abilities {

int hero_under_aim(const game::World& w, V3 eye, V3 dir, const combat::Target* visible, int count) {
    int chosen = -1;
    float nearest = 1e30f;
    for (int i = 0; i < count; ++i) {
        const auto& t = visible[i];
        float d = 0;
        if (t.kind != combat::Kind::Hero || !t.handle || !game::ray_box(eye, dir, t.lo, t.hi, &d) || d >= nearest)
            continue;
        nearest = d;
        chosen = i;
    }
    if (chosen < 0) return -1;
    // A farm target in front owns the press. The hero behind it doesn't.
    for (int i = 0; i < w.units; ++i) {
        const auto& u = w.unit[i];
        if (u.dormant || !u.alive || u.kind == game::UnitKind::Projectile || u.kind == game::UnitKind::Owl) continue;
        float d = 0;
        if (game::ray_box(eye, dir, u.origin + u.mins, u.origin + u.maxs, &d) && d < nearest) return -1;
    }
    return chosen;
}

bool crosses_unit(V3 from, V3 to, float radius, V3 origin, V3 mins, V3 maxs, V3 velocity, float start, float end) {
    const V3 pad{radius, radius, radius};
    const V3 a = from - origin - velocity * start;
    const V3 b = to - origin - velocity * end;
    const float len = length(b - a);
    if (len == 0)
        return a.x >= mins.x - radius && a.x <= maxs.x + radius &&
               a.y >= mins.y - radius && a.y <= maxs.y + radius &&
               a.z >= mins.z - radius && a.z <= maxs.z + radius;
    float hit = 0;
    return game::ray_box(a, (b - a) * (1 / len), mins - pad, maxs + pad, &hit) && hit <= len;
}

CastAct CastRequest::step(const CastIn& in) {
    feedback_ = nullptr;
    const bool edge = in.key && !was_key_;
    was_key_ = in.key;
    if (in.manual) {
        phase_ = CastPhase::Idle;
        stripping_ = false;
        why_ = "manual input";
        return CastAct::Pass;
    }
    // Once the key is taken out of a command while it is held, it stays out
    // until it is let go: let back in, the game would read a new press.
    auto held_back = [&](const char* why) {
        why_ = why;
        stripping_ = in.key;
        return in.key ? CastAct::Hold : CastAct::Pass;
    };
    // A discontinuity ends the old gesture. Never return a withheld key
    // as a fresh press, or keep control of an already issued one.
    const auto valid = [](double value) { return value >= 0 && std::isfinite(value); };
    const bool timing = valid(in.now) && valid(in.delay) &&
                        (in.hold_mode || phase_ == CastPhase::Casting || valid(in.timeout));
    const bool backwards = phase_ != CastPhase::Idle && in.now < last_;
    last_ = in.now;
    switch (phase_) {
    case CastPhase::Idle:
        if (!edge) {
            why_ = "idle";
            return CastAct::Pass;
        }
        if (!in.ready) {
            why_ = "pressed while it can't cast: left to the game";
            return CastAct::Pass;
        }
        if (!timing) {
            why_ = "invalid cast timing";
            return CastAct::Pass;
        }
        phase_ = CastPhase::Waiting;
        opened_ = in.now;
        [[fallthrough]];
    case CastPhase::Waiting:
        if (!timing || backwards) {
            phase_ = in.key ? CastPhase::Spent : CastPhase::Idle;
            feedback_ = "Cast cancelled";
            return held_back("invalid cast timing");
        }
        if (in.hold_mode ? !in.key : in.now - opened_ > in.timeout) {
            phase_ = in.key ? CastPhase::Spent : CastPhase::Idle;
            feedback_ = in.hold_mode ? "Cast cancelled" : "Cast expired";
            return held_back(in.hold_mode ? "let go before it could cast" : "request timed out");
        }
        if (in.lost) {
            phase_ = in.key ? CastPhase::Spent : CastPhase::Idle;
            feedback_ = "Cast cancelled";
            return held_back("target lost or blocked");
        }
        if (in.cancel) {
            phase_ = in.key ? CastPhase::Spent : CastPhase::Idle;
            feedback_ = "Cast cancelled";
            return held_back("pulled away from the target");
        }
        if (in.target && in.aligned && in.ready) {
            phase_ = CastPhase::Casting;
            pressed_ = in.now;
            stripping_ = false;
            why_ = "pressed";
            return CastAct::Press;
        }
        return held_back(!in.target ? "waiting for a target"
                         : !in.ready ? "waiting for it to be ready"
                                     : "waiting for the crosshair");
    case CastPhase::Casting: {
        const double since = in.now - pressed_;
        // Completion wins over a target disappearing on the same update.
        if (in.complete) {
            phase_ = in.key ? CastPhase::Spent : CastPhase::Idle;
            why_ = "cast complete";
            return CastAct::Pass;
        }
        if (in.lost || !timing || backwards) {
            phase_ = in.key ? CastPhase::Spent : CastPhase::Idle;
            why_ = in.lost ? "stopped tracking" : "invalid cast timing";
            return CastAct::Pass;
        }
        if (!in.started && since > kNoSign) {
            phase_ = in.key ? CastPhase::Spent : CastPhase::Idle;
            feedback_ = "Cast not accepted";
            why_ = "the game didn't take the press";
            return CastAct::Pass;
        }
        if (since > in.delay + kPastDelay) {
            phase_ = in.key ? CastPhase::Spent : CastPhase::Idle;
            feedback_ = "Cast timed out";
            why_ = "the aim held past the cast delay";
            return CastAct::Pass;
        }
        why_ = in.started ? "casting: the aim held until it completes" : "pressed: waiting for the game to start it";
        return CastAct::Aim;
    }
    case CastPhase::Spent:
        if (stripping_ && in.key) return CastAct::Hold;
        stripping_ = false;
        if (!in.key) phase_ = CastPhase::Idle;
        return CastAct::Pass;
    }
    return CastAct::Pass;
}

} // namespace gk::abilities
