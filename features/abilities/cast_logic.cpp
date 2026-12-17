#include "features/abilities/cast_logic.h"

namespace gk::abilities {

CastAct CastRequest::step(const CastIn& in) {
    const bool edge = in.key && !was_key_;
    was_key_ = in.key;
    // Once the key is taken out of a command while it is held, it stays out
    // until it is let go: let back in, the game would read a new press.
    auto held_back = [&](const char* why) {
        why_ = why;
        stripping_ = in.key;
        return in.key ? CastAct::Hold : CastAct::Pass;
    };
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
        phase_ = CastPhase::Waiting;
        opened_ = in.now;
        [[fallthrough]];
    case CastPhase::Waiting:
        if (in.hold_mode ? !in.key : in.now - opened_ > in.timeout) {
            phase_ = CastPhase::Spent;
            return held_back(in.hold_mode ? "let go before it could cast" : "no target before the timeout");
        }
        if (in.cancel) {
            phase_ = CastPhase::Spent;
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
        if (in.complete) {
            phase_ = in.key ? CastPhase::Spent : CastPhase::Idle;
            why_ = "cast complete";
            return CastAct::Pass;
        }
        if (!in.started && since > kNoSign) {
            phase_ = CastPhase::Spent;
            why_ = "the game didn't take the press";
            return CastAct::Pass;
        }
        if (since > in.delay + kPastDelay) {
            phase_ = CastPhase::Spent;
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
