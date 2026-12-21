#include "features/midboss/logic.h"
#include <algorithm>

namespace gk::midboss {

void Watch::reset() {
    n_ = head_ = 0;
    handle_ = 0;
    last_loss_ = -1;
    loss_ = 0;
    who_ = Who::Nobody;
    started_ = warned_ = false;
}

Say Watch::step(const Look& l, float roar_at) {
    if (!l.found || !l.alive || l.max_health <= 0 || l.health <= 0) {
        reset();
        return Say::None;
    }
    if (l.handle != handle_) {
        reset();
        handle_ = l.handle;
    }
    if (l.dormant) {   // as last seen: nothing to measure
        loss_ = 0;
        return Say::None;
    }

    const Sample* newest = n_ ? &s_[(head_ + kSamples - 1) % kSamples] : nullptr;
    if (newest && l.health < newest->health) last_loss_ = l.time;
    if (!newest || l.time - newest->time >= kWindow / (kSamples - 4)) {
        s_[head_] = {l.time, l.health};
        head_ = (head_ + 1) % kSamples;
        n_ = std::min(n_ + 1, kSamples);
    }
    int peak = l.health;
    for (int i = 0; i < n_; ++i)
        if (l.time - s_[i].time <= kWindow) peak = std::max(peak, s_[i].health);
    loss_ = float(peak - l.health) / float(l.max_health);

    const float frac = float(l.health) / float(l.max_health);
    if (started_ && (frac >= 0.995f || last_loss_ < 0 || l.time - last_loss_ > kQuiet)) {
        started_ = warned_ = false;
        who_ = Who::Nobody;
    }
    if (loss_ >= kLoss) who_ = l.ally_near ? Who::Yours : Who::Enemy;
    if (who_ != Who::Enemy) return Say::None;

    const bool near_roar = roar_at > 0 && !l.roared && frac <= roar_at + kWarnAbove;
    if (!started_) {
        started_ = true;
        warned_ = near_roar;   // the first alert already says how close it is
        return Say::Started;
    }
    if (!warned_ && near_roar && loss_ > 0) {
        warned_ = true;
        return Say::NearRoar;
    }
    return Say::None;
}

} // namespace gk::midboss
