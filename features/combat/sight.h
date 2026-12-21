// features/combat/sight.h - line of sight, the one way every combat feature
// asks it. Aim, trigger, and whatever later fires at something (abilities,
// parry) all come here, so "can I see it" has one answer and one policy.
//
// Built on game/los.h: the engine's own trace, on the game's thread, cached
// and budgeted. Everything here is for the game's thread (the command hook).
//
// The policy:
//   - a hero is visible when its aim point is, or failing that any of its
//     chest, head or pelvis: the target moves onto the visible one rather
//     than being dropped or shot into cover;
//   - troopers and orbs: the centre of their box;
//   - along the crosshair (trigger, and anything that fires where you look):
//     the point where the ray enters the target;
//   - Unknown is never Visible. When line of sight isn't available at all,
//     available() says so and each feature decides how to handle it.
#pragma once
#include "features/combat/targets.h"
#include "game/los.h"

namespace gk::combat::sight {

// Line of sight is answering. `why` (may be null) says why not.
bool available(const char** why = nullptr);

// Each feature's rule, from its own "Visible only" setting.
enum class Without : uint8_t {
    Allow,    // line of sight unavailable: whatever the server sends counts
    Refuse,   // line of sight unavailable: nothing counts (trigger, ability casts)
};
struct Rule {
    bool visible_only = true;
    Without without = Without::Refuse;
};

// The candidates `rule` lets through, in order: all of them with visible
// only off; else the visible ones (points moved onto a visible part); with
// line of sight unavailable, all or none by `rule.without`. `note` (may be
// null) is set when line of sight decided something the user should know.
int filter(const game::World& w, Target* t, int n, Point chosen, Rule rule, const char** note = nullptr);

// Whether the local player can see `t`, moving t.point (and t.head) onto a
// visible body part when the chosen one is covered. `allow_head` false: the
// head isn't a fallback (a headshot-limited engagement).
bool see(const game::World& w, Target& t, Point chosen, bool allow_head = true);

// Keeps the candidates that can be seen, in order (points moved as above).
int keep_visible(const game::World& w, Target* t, int n, Point chosen);

// Fresh checks after prediction. A third-person camera can look past a
// corner while the player is behind it. The pawn eye is a second origin.
// The bullet starts on the shot's ray from the camera (shot_start), pulled
// back level to whatever stands between the pawn and that point; pulled
// back, it flies beside the aimed line, so that counts as blocked. `aim`
// is the point the shot is aimed at, `impact` where it meets the target.
game::los::Seen shot_path(V3 camera, V3 player_eye, V3 aim, V3 impact, uint32_t target);

// Where the game starts a shot fired from `camera` along the unit `dir` by a
// pawn whose eye is at `eye`, before anything in the way: on the ray, as far
// along it as the eye is, plus `forward_offset` (citadel_shoot_forward_offset)
// scaled the same way. Pure.
V3 shot_start(V3 camera, V3 eye, V3 dir, float forward_offset);

// The point a shot along `dir` from `eye` reaches on `t`, `distance` along
// the ray (where it enters the target): visible, hidden, or not known yet.
game::los::Seen along(const Target& t, V3 eye, V3 dir, float distance);

} // namespace gk::combat::sight
