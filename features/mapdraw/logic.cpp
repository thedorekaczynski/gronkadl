#include "features/mapdraw/logic.h"
#include <cmath>

namespace gk::mapdraw {
namespace {
constexpr float kDeg = 3.14159265f / 180.f;
}

void arrow(V3 at, float yaw, float length, V3 (&out)[kPoints]) {
    const float c = std::cos(yaw * kDeg), s = std::sin(yaw * kDeg);
    const V3 f{c, s, 0}, l{-s, c, 0};   // forward, and its left
    const V3 tip = at + f * (.5f * length);
    const V3 base = tip - f * (.42f * length);
    out[0] = at - f * (.5f * length);
    out[1] = tip;
    out[2] = base + l * (.34f * length);
    out[3] = tip;
    out[4] = base - l * (.34f * length);
}

void diamond(V3 at, float length, V3 (&out)[kPoints]) {
    const float h = .4f * length;
    out[0] = at + V3{h, 0, 0};
    out[1] = at + V3{0, h, 0};
    out[2] = at - V3{h, 0, 0};
    out[3] = at - V3{0, h, 0};
    out[4] = out[0];
}

Source source(bool dormant, const Row* row, bool skip_shown) {
    if (skip_shown && (!row || row->visible)) return Source::None;
    if (!dormant) return Source::Pawn;
    return row && row->visible && row->health ? Source::Map : Source::None;
}

float turn(float a, float b) {
    float d = std::fmod(std::fabs(a - b), 360.f);
    return d > 180.f ? 360.f - d : d;
}

bool due(const Drawn* last, const Target& t, double now, float every, float length) {
    if (!last) return true;
    const double age = now - last->at;
    if (age < 0 || age >= game::mapline::kFull) return true;   // a clock that went back; about to fade
    if (age < every) return false;
    const float dx = t.at.x - last->where.x, dy = t.at.y - last->where.y;
    if (dx * dx + dy * dy >= .25f * length * length) return true;
    if (t.facing != last->facing) return true;
    return t.facing && turn(t.yaw, last->yaw) >= kTurned;
}

bool heading(Track& tr, V3 at, double now, float min_move, float& yaw) {
    if (tr.since < 0 || now < tr.since || now - tr.since > kTrackLong) {
        tr.base = at;
        tr.since = now;
    } else if (now - tr.since >= kTrackShort) {
        const float dx = at.x - tr.base.x, dy = at.y - tr.base.y;
        if (dx * dx + dy * dy >= min_move * min_move) {
            tr.yaw = std::atan2(dy, dx) / kDeg;
            tr.yaw_at = now;
            tr.base = at;
            tr.since = now;
        }
    }
    if (tr.yaw_at < 0 || now < tr.yaw_at || now - tr.yaw_at > kTrackLong) return false;
    yaw = tr.yaw;
    return true;
}

} // namespace gk::mapdraw
