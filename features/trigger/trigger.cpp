// features/trigger/trigger.cpp - clicks when a target is under the
// crosshair. On the command the game just built (game::on_command), before
// aim touches its angles: the command's own eye and angles are exactly where
// a shot would go.
//
// "Under the crosshair" is the crosshair's ray meeting the target's collision
// box shrunk to the Target region (with Lead, the default, the box where a
// bullet fired now finds it: moved by the target's forecast over the
// bullet's flight and raised by its drop), and, with Visible only (the default), line
// of sight to the point where it meets it (combat/sight.h): a hero behind a
// wall is not a target, however well the box lines up. Visible only without
// line of sight (not ready, or failed) doesn't click at all and says why:
// shooting walls is the failure that matters here.
//
// The click is the attack pressed in the command that decided it
// (Command::press_attack: held and as a new press, in both button records),
// so the shot goes out on this command with this command's angles, the ones
// the target was found along. Nothing is held down outside the game: the
// commands after it carry the player's own buttons, and a press counts 40 ms
// before the next can come. Anything that stops trigger (off, the gate, the
// key let go, the player firing by hand) ends that wait.
#include "core/clock.h"
#include "features/abilities/settings.h"
#include "features/combat/gate.h"
#include "features/combat/lead.h"
#include "features/combat/settings.h"
#include "features/combat/sight.h"
#include "features/combat/targets.h"
#include "features/trigger/logic.h"
#include "features/trigger/settings.h"
#include "game/command.h"
#include "game/los.h"
#include "game/world.h"
#include "platform/events.h"
#include <atomic>
#include <cstdio>

namespace gk::trigger {
namespace {

// Game thread.
Clicker g_click;
Live g_live;
double g_released_at = -1;   // when our own press last ended

// A press is written into this command; a release has nothing to write.
void act(Act a, double now, game::Command& c) {
    if (a == Act::Press && !c.press_attack()) g_click.undo(a);
    else if (a == Act::Release) g_released_at = now;
}

void publish() {
    g_live.clicks = g_click.presses();
    live.back() = g_live;
    live.publish();
}

// Stops, ending a press it counts.
void stop(double now, game::Command& c, const char* state) {
    act(g_click.step(0, false, now, {}), now, c);
    g_live.state = state;
    g_live.target[0] = 0;
    publish();
}

void on_command(game::Command& c) {
    const double now = gk::now();
    g_live.time = now;
    if (c.ability_input) return stop(now, c, "Using an ability");
    if (!enabled) {
        feature.set(Health::Off);
        return stop(now, c, "Off");
    }
    const game::World& w = game::world::for_command();
    if (!w.in_match || !c.has_eye) {
        feature.set(Health::Waiting, "not in a match");
        return stop(now, c, "Not in a match");
    }
    const char* los_why = "";
    if (visible_only && !combat::sight::available(&los_why)) {
        // Visible only without line of sight: never click (Without::Refuse).
        const bool checking = game::los::status().state == game::los::State::Checking;
        feature.set(checking ? Health::Waiting : Health::Failed, "Visible only needs line of sight, which isn't ready");
        return stop(now, c, los_why);
    }
    feature.set(Health::Ok);

    const char* gate = "";
    bool allowed = combat::can_act(&gate);
    const char* why = gate;
    if (allowed && require_key && !(GetAsyncKeyState(key.get()) & 0x8000)) { allowed = false; why = "Waiting for the key"; }
    // The player firing by hand: read before this command gets our press,
    // and not in the few commands after our own, whose release edge can
    // still read back as the key.
    if (allowed && !g_click.down() && now - g_released_at > .06 && c.attack()) { allowed = false; why = "You're firing"; }

    combat::Filter f;
    f.heroes = heroes;
    f.troopers = troopers;
    f.orbs = orbs;
    f.skip_invisible = skip_invisible;
    f.skip_immune = skip_invulnerable ? combat::Immune::Bullets : combat::Immune::Keep;
    f.half_fov = 45;   // only what could be under the crosshair
    combat::apply_clip(f, w.local, abilities::needles_allies);
    combat::want(f);
    combat::Target t[64];
    game::Angles view{c.pitch, c.yaw};
    const int n = combat::gather(w, c.eye, view, f, t, 64);
    // Led: each box where a bullet fired now finds it, and the ray along the
    // shot as the gun sends it (raised by its vertical bias).
    if (lead) {
        const combat::Gun& gun = combat::local_gun(w);
        if (gun.known) {
            view.pitch -= gun.vertical_bias;
            for (int k = 0; k < n; ++k) {
                combat::Lead ld;
                if (combat::lead(w, t[k], c.eye, gun.flight, ld))
                    t[k] = ahead(t[k], ld.meet - t[k].point, (float)game::ballistics::drop(gun.flight, ld.time));
            }
        }
    }
    float d = 0;
    int i = under(t, n, c.eye, view, region.get(), &d);
    const char* covered = nullptr;
    if (i >= 0 && visible_only) {
        const game::los::Seen s = combat::sight::along(t[i], c.eye, game::forward(view), d);
        if (s != game::los::Seen::Visible) {
            covered = s == game::los::Seen::Hidden ? "On target, but behind cover" : "On target; checking line of sight";
            i = -1;
        }
    }

    const Rules r{combat::reaction_ms * .001, interval * .001};
    act(g_click.step(allowed && i >= 0 ? t[i].handle : 0, allowed, now, r), now, c);
    snprintf(g_live.target, sizeof g_live.target, "%s", i >= 0 ? t[i].name : "");
    g_live.state = !allowed ? why : covered ? covered : g_click.why();
    publish();
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::combat - 10);   // before aim writes the angles

} // namespace
} // namespace gk::trigger
