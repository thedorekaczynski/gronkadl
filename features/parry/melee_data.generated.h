// features/parry/melee_data.generated.h - written by tools/melee_data.py from
// citadel_hold_melee and viscous_telepunch (scripts/abilities.vdata). Don't edit:
// rerun the tool; its --check says when the game's numbers moved.
#pragma once

namespace gk::parry::melee_data {

inline constexpr float kPortalTime = 0.45f;
inline constexpr float kSelfTime = 0.0f;
inline constexpr float kPunchWindup = 0.2f;
inline constexpr float kPunchHeight = 216.535f;

// A CPiecewiseCurve point: x, y, the slope coming in and going out.
struct CurvePoint { float x, y, in, out; };

// The heavy lunge's speed (units a second) by seconds into it.
inline constexpr CurvePoint kHeavySpeed[] = {
    {8e-05f, 470.109f, 1842.53f, 1842.53f},
    {0.179122f, 800.0f, 940.241f, 940.241f},
    {0.350938f, 800.0f, -4623.69f, -4623.69f},
    {0.352144f, 0.0f, -663344.0f, -663344.0f},
};
inline constexpr CurvePoint kAirSpeed[] = {
    {0.0f, 337.891f, 2661.17f, 2661.17f},
    {0.173649f, 800.0f, 1357.31f, 1357.31f},
    {0.34046f, 800.0f, -4768.75f, -4768.75f},
    {0.341408f, 0.0f, -843871.0f, -843871.0f},
};
inline constexpr float kAirUpScale[] = {20.0f, -45.0f, 1.0f, 0.1f};
inline constexpr float kHeavyWidth = 48.0f;
inline constexpr float kAirWidth = 48.0f;
inline constexpr float kLightWidth = 48.0f;
// Seconds: a release by then is a light, triggered on that tick (m_flLightAttackMaxHoldTime).
inline constexpr float kLightMaxHold = 0.2f;
inline constexpr float kHeavySpeedDomain = 0.4f;   // seconds: the curve's end, the lunge's timeout

// The heavy lunge's turn rate scale by the fraction of the lunge gone.
inline constexpr CurvePoint kHeavyTurn[] = {
    {0.0f, 1.0f, 0.0f, 0.0f},
    {0.6f, 1.0f, -0.847226f, -0.847226f},
    {0.879035f, 0.255258f, -2.66899f, -2.66899f},
};
inline constexpr float kHeavyTurnMin = 0.01f, kHeavyTurnMax = 1.0f;

inline constexpr float kHeavyMaxTurnRate = 700.0f;   // degrees a second (m_flHeavyMeleeMaxTurnRate)
inline constexpr float kCollisionDistance = 50.0f;  // units: an enemy this close triggers it (m_flCollisionDistance)
inline constexpr float kAttackLength = 196.85f;          // units (MeleeAttackLength)
inline constexpr float kHalfAngle = 30.0f;               // degrees (MeleeHalfAngle)

} // namespace gk::parry::melee_data
