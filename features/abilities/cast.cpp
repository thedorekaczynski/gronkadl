// features/abilities/cast.cpp - the aimed-ability assist: a press of an
// assisted ability's key belongs to the game unless aimed at a hero.
//
// Per command (the game's thread), for each of your four slots:
//   - what sits in it now (game/abilities: forms and copied ultimates
//     included) and whether its card's switch is on;
//   - the request (cast_logic.h): the press is held back until it can go,
//     then pressed in one command with the aim written into it and into
//     every command after it until the game shows the cast complete,
//     because the game reads the aim when the cast delay ends;
//   - the target: an enemy hero inside the cone, line of sight by Visible
//     only (refused when line of sight can't answer); the one held through
//     the request while it stays a candidate;
//   - the aim: a projectile is led with its own flight (its bullet record,
//     or its entity projectile's) from where the target will be when the
//     cast completes; a ground cast goes to their feet, a unit or direction
//     cast to their chest, both where they will be by then;
//   - the mode: pSilent writes the command's angles only; Wait for
//     crosshair moves nothing and lets the press go once your crosshair is
//     on that point; Steer camera turns your view onto it and casts once
//     aligned;
//   - Strict prediction (a projectile): the target qualifies only while the
//     shot meets them whatever they do from now on (features/combat/sure),
//     so the press waits for that.
//
// The overlay (cast_overlay.cpp) draws the cone and the prediction marker
// from what this publishes.
#include "core/clock.h"
#include "core/log.h"
#include "core/mem.h"
#include "features/abilities/cast_aim.h"
#include "features/abilities/cast_live.h"
#include "features/abilities/cast_logic.h"
#include "features/abilities/cast_test.h"
#include "features/abilities/hero_values.h"
#include "features/abilities/settings.h"
#include "features/combat/forecast.h"
#include "features/combat/gate.h"
#include "features/combat/lead.h"
#include "features/combat/sight.h"
#include "features/combat/sure.h"
#include "features/combat/targets.h"
#include "game/abilities.h"
#include "game/angles.h"
#include "game/camera.h"
#include "game/command.h"
#include "game/fields.h"
#include "game/kit.h"
#include "game/properties.h"
#include "game/roster.h"
#include <windows.h>
#include "game/weapon.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gk::abilities {
namespace {

namespace f = game::fields;
namespace kit = game::kit;
using casting::Aim;
using casting::aim_for;
using casting::delay_left;
using casting::Shot;
using casting::shot_of;
using casting::sure_of;

Probe p_cast{"Abilities", "Cast"};
Probe p_shot{"Abilities", "Cast projectile"};
Probe p_last{"Abilities", "Last cast"};
Probe p_sure{"Abilities", "Sure hit"};

// ---- each slot ----

struct SlotState {
    CastRequest req;
    uint32_t handle = 0;              // the ability the request is for
    uint32_t target = 0;              // held through the request
    float best_off = 1e9f;            // the closest the crosshair came, for Cancel
    // The ability's state at the press, to see the cast start and complete.
    float completed = 0, cooldown_start = 0;
    int charges = -1;
    bool waited_unsafe = false;
    bool delay_seen = false;
};
SlotState g_slot[4];

// The live test's slot: cast once as if its key were pressed, its card on in
// pSilent and Press (cast_test.h).
CastTest g_test;
int g_test_slot = -1;
bool g_test_key = false;      // the one command its key is down in
bool g_test_opened = false;   // its request has opened

float off_deg(game::Angles view, game::Angles to) {
    const game::Angles d = game::delta(view, to);
    return std::hypot(d.pitch, d.yaw);
}

// Its target's angular half-size from the eye: on target is within it.
float size_deg(const combat::Target& t, V3 eye, float extra) {
    const float half = std::fmin(t.hi.x - t.lo.x, t.hi.y - t.lo.y) * .5f * .6f + extra;
    const float d = distance(eye, t.point);
    return d > 1 ? std::atan2(half, d) * 57.29578f : 0;
}

void on_command(game::Command& c) {
    const double now = gk::now();
    CastLive& L = cast_live.back();
    L = {};
    L.time = now;
    static const char* feedback = "";
    static double until = 0;
    auto publish = [&](const char* state) {
        if (now < until) L.feedback = feedback;
        L.state = state;
        cast_live.publish();
        static double next = 0;
        if (now >= next) {
            next = now + .25;
            p_cast.set("%s", state);
        }
    };
    const game::World& w = game::world::for_command();
    const bool manual = (GetAsyncKeyState(VK_TAB) & 0x8000) || (GetAsyncKeyState(VK_MENU) & 0x8000);
    game::abilities::Slot slots[4];
    if (!w.in_match || !w.local.valid || !w.local.entity || w.local.health <= 0 || !c.has_eye || !(now - w.time <= .1) ||
        !game::abilities::signature(w.local.entity, slots)) {
        for (auto& slot : g_slot) slot = {};
        until = 0;
        return publish("waiting for current ability data");
    }

    const char* state = "ready";
    const game::Angles cam{c.pitch, c.yaw};
    for (int i = 0; i < 4; ++i) {
        SlotState& st = g_slot[i];
        const game::abilities::Slot& sl = slots[i];
        const kit::Ability* a = sl.kit;
        const Assist* as = a ? assist_of(*a) : nullptr;
        // Only aimed abilities with the shared modes; Stone Form and
        // Assassinate have runtimes of their own. The live test's slot runs
        // whatever its card says.
        const bool testing = g_test_slot == i;
        const bool assisted = a && as && as->aimed && a->aimed() && sl.entity &&
                              (testing || (as->on && *as->on && as->mode));
        if (testing && !assisted) {
            g_test.running = false;
            g_test.why = "that slot has no aimed ability to cast";
            g_test_slot = -1;
        }
        if (!assisted || st.handle != sl.handle) {
            // A slot whose ability changed (a form, a copied ult) starts over;
            // one switched off lets go of whatever it held.
            if (st.req.phase() != CastPhase::Idle && (st.handle != sl.handle || !assisted)) st = {};
            if (!assisted) continue;
        }
        const Aimed& m = *as->aimed;
        const int mode = testing ? Silent : as->mode->get();
        const bool missile = a->aim == kit::Aim::Projectile;
        if (missile) game::roster::want(game::roster::Kind::Trooper);
        const bool key = c.holds_ability(i);
        // A second tap replaces an uncommitted request. It cannot take
        // a forgotten target from the previous attempt.
        if (key && !st.req.held() && st.req.phase() == CastPhase::Waiting) st = {};
        const bool pending = st.req.phase() == CastPhase::Casting || st.req.phase() == CastPhase::Waiting;
        if (key || pending) c.ability_input = true;
        if (manual && !testing) {
            st = {};
            CastIn pass;
            pass.key = key;
            pass.manual = true;
            st.req.step(pass);
            until = 0;
            continue;
        }
        if (!testing && key && st.req.phase() == CastPhase::Idle && st.req.held()) continue;
        if (!testing && !key && !pending) {
            st = {};
            continue;
        }
        // pSilent and Steer turn only left and right; Wait turns nothing.
        const bool yaw_only = !testing && mode != Wait && m.yaw_only;
        static char not_ready[64];   // the test's why: static, as its literals are
        char reason[48] = "";
        const bool ready = abilities::values::ready(sl, w.clock, reason, sizeof reason);

        CastIn in;
        in.now = now;
        if (testing && !g_test_opened && !ready) {
            g_test.running = false;
            snprintf(not_ready, sizeof not_ready, "it isn't ready: %s", reason);
            g_test.why = not_ready;
            g_test_slot = -1;
            continue;
        }
        in.key = c.holds_ability(i) || (testing && g_test_key);
        if (testing) g_test_key = false;
        in.hold_mode = !testing && m.request.get() == RequestHold;
        in.timeout = testing ? 2.0 : m.timeout.get() / 1000.0;
        in.ready = ready;
        float full = 0;
        bool live_delay = false;
        const double left = delay_left(sl.entity, w, full, live_delay);
        in.delay = full;

        // Only worth the work while a request could be open.
        const bool engaged = pending || in.key;
        Aim aim;
        combat::Target tg{};
        // Strict prediction: checked before the press, not once it is out. The
        // live test checks it for the record and casts either way.
        const bool projectile = missile && st.req.phase() != CastPhase::Casting;
        const char* failure = nullptr;
        const bool gate = !testing && m.sure && projectile;
        const bool want_sure = gate || (testing && projectile);
        combat::Sure sure{};
        const char* sure_why = "";
        bool sure_checked = false;
        if (engaged && st.req.phase() != CastPhase::Spent && (pending || ready)) {
            combat::Filter flt;
            flt.heroes = true;
            flt.enemies_only = true;
            // Keep immune heroes in the initial intent check. An intentional
            // cast at one should fail instead of falling through as manual.
            flt.skip_immune = testing ? combat::Immune::Spirit : combat::Immune::Keep;
            const int p = m.point.get();
            flt.point = p == AimHead ? combat::Point::Head : p == AimPelvis ? combat::Point::Pelvis : combat::Point::Chest;
            flt.half_fov = m.cone;
            combat::want(flt);
            combat::Target t[32];
            const int candidates = combat::gather(w, c.eye, cam, flt, t, 32);
            const int n = combat::sight::filter(w, t, candidates, flt.point,
                                                {(bool)m.visible_only, combat::sight::Without::Refuse});
            int pick = -1;
            if (pending) {
                for (int k = 0; k < n; ++k)
                    if (t[k].handle == st.target) pick = k;
            } else if (testing) {
                for (int k = 0; k < n; ++k)
                    if (pick < 0 || t[k].off < t[pick].off) pick = k;
            } else {
                pick = hero_under_aim(w, c.eye, game::forward(cam), t, n);
            }
            if (pick >= 0) {
                tg = t[pick];
                const double delay = st.req.phase() == CastPhase::Casting ? left : full;
                if (combat::spirit_immune(w.hero[tg.index])) failure = "Target immune";
                else aim = aim_for(w, c.eye, *a, sl.entity, tg, delay);
                if (!failure && !aim.ok) failure = "No intercept";
                if (!failure && missile && m.visible_only) failure = casting::blocked(w, c.eye, aim, tg.handle, delay);
                in.target = !failure;
                if (in.target && want_sure) {
                    sure_checked = true;
                    const bool ok = sure_of(w, c.eye, sl.entity, tg, aim, delay, sure, sure_why);
                    if (gate) in.target = ok;
                }
            }
        }
        if (!testing && engaged && st.req.phase() != CastPhase::Spent) {
            // No hero at the press means a manual throw, including objectives.
            // A locked request may never switch victims or wait behind cover.
            in.manual = !pending && !tg.handle;
            in.lost = failure || (pending && !tg.handle);
            if (pending && !tg.handle && !failure) failure = "Target lost";
            if (pending && gate && !in.key && st.req.phase() == CastPhase::Waiting && (!in.target || st.waited_unsafe)) {
                in.lost = true;
                if (!failure) failure = "Uncertain hit";
            }
        }
        if (sure_checked) {
            static double next = 0;
            if (now >= next) {
                next = now + .25;
                if (sure_why[0]) p_sure.set("%s at %s: can't tell, %s", a->name, tg.name, sure_why);
                else if (sure.sure())
                    p_sure.set("%s at %s: sure, %d of %d ways, %.1f u to spare", a->name, tg.name, sure.hits, sure.ways,
                               sure.clearance);
                else
                    p_sure.set("%s at %s: not sure, %d of %d ways; misses %s (%.0f u)", a->name, tg.name, sure.hits,
                               sure.ways, sure.miss, -sure.clearance);
            }
        }
        if (in.target) {
            const float off = off_deg(cam, aim.angles);
            // Wait and Steer: on target within its size (the projectile's
            // radius added) or the alignment, whichever is wider.
            const Shot& s = aim.projectile;
            const float size = size_deg(tg, c.eye, s.known ? s.flight.radius : 0);
            const float on = std::fmax(m.alignment.get(), size);
            // Yaw only: the assist turns left and right, the height is yours.
            // The cast goes at your own pitch, so it waits until that is on
            // them within their size, whatever the alignment.
            const float pitch_off = std::fabs(game::delta(cam, aim.angles).pitch);
            const bool pitch_ok = !yaw_only || pitch_off <= size;
            in.aligned = (mode == Silent || off <= on) && pitch_ok;
            if (mode != Silent && st.req.phase() == CastPhase::Waiting && tg.handle == st.target) {
                st.best_off = std::fmin(st.best_off, off);
                in.cancel = off > st.best_off + m.cancel.get();
            }
        }
        // The cast's own state since the press.
        if (st.req.phase() == CastPhase::Casting) {
            const float completed = mem::rv<float>(sl.entity + f::ability::cast_completed);
            const bool in_delay = mem::rv<uint8_t>(sl.entity + f::ability::in_cast_delay) == 1;
            st.delay_seen |= in_delay;
            const bool done = completed != st.completed && std::isfinite(completed) && completed > 0;
            const bool spent = sl.cooldown_start != st.cooldown_start || sl.charges != st.charges;
            in.started = st.delay_seen || done || spent;
            // Some charges are reserved before the delay first appears.
            in.complete = done || (st.delay_seen && !in_delay) ||
                          (!st.delay_seen && spent && now - st.req.pressed() >= in.delay);
        }

        const CastPhase before = st.req.phase();
        const CastAct act = st.req.step(in);
        // Resolve release, timeout and completion before any camera change.
        if (in.complete) failure = nullptr;
        if (mode == Steer && in.target && st.req.can_steer() &&
            (act == CastAct::Aim || (ready && !in.aligned)) && combat::can_act()) {
            game::Angles to = aim.angles;
            if (yaw_only) to.pitch = cam.pitch;
            game::camera::Steer how{m.response.get() / 1000.f, m.speed.get()};
            if (!game::camera::steer(to, how, now)) {
                in.lost = true;
                st.req.step(in);
                failure = "Camera unavailable";
            }
        }
        if (before == CastPhase::Idle && st.req.phase() != CastPhase::Idle) {
            st.handle = sl.handle;
            st.best_off = 1e9f;
            st.target = 0;
        }
        if (tg.handle && st.req.phase() == CastPhase::Waiting) {
            st.target = tg.handle;
            st.waited_unsafe = gate && !in.target;
        }
        if (act == CastAct::Press || in.manual) until = 0;
        else if (failure && before != CastPhase::Spent && (in.key || pending)) {
            feedback = failure;
            until = now + .5;
        } else if (st.req.feedback()) {
            feedback = st.req.feedback();
            until = now + .5;
        }
        switch (act) {
        case CastAct::Pass: break;
        case CastAct::Hold:
            if (!c.hold_ability(i)) {
                in.manual = true;
                st.req.step(in);
                feedback = "Could not hold cast";
                until = now + .5;
            }
            break;
        case CastAct::Press:
            st.completed = mem::rv<float>(sl.entity + f::ability::cast_completed);
            st.cooldown_start = sl.cooldown_start;
            st.charges = sl.charges;
            st.delay_seen = false;
            st.target = tg.handle;
            if ((mode == Silent && !c.set_angles(yaw_only ? cam.pitch : aim.angles.pitch, aim.angles.yaw)) ||
                !c.press_ability(i)) {
                in.manual = true;
                st.req.step(in);
                feedback = "Cast input unavailable";
                until = now + .5;
                if (testing) {
                    g_test.why = feedback;
                    g_test.running = false;
                    g_test_slot = -1;
                }
                break;
            }
            GK_INFO("[cast] %s at %s, %.1f deg off the crosshair, %s%s, cast delay %.2f s (%s)%s", a->name, tg.name,
                    off_deg(cam, aim.angles), aim.flight >= 0 ? "led" : "aimed at the point",
                    aim.why[0] ? aim.why : "", full, live_delay ? "live" : "base",
                    gate ? ", sure on every way" : "");
            p_last.set("%s at %s: %s", a->name, tg.name, aim.flight >= 0 ? "led" : "aimed at them");
            if (testing) {
                g_test.cast = true;
                g_test.target = tg.handle;
                snprintf(g_test.ability, sizeof g_test.ability, "%s", a->name);
                snprintf(g_test.target_name, sizeof g_test.target_name, "%s", tg.name);
                g_test.pressed = now;
                g_test.delay = full;
                g_test.flight = aim.flight;
                g_test.distance = distance(c.eye, tg.point);
                const game::Hero* th = tg.index >= 0 && tg.index < w.heroes ? &w.hero[tg.index] : nullptr;
                g_test.speed = th ? length(th->velocity) : 0;
                g_test.sure_known = sure_checked && !sure_why[0];
                g_test.sure = sure.sure();
                g_test.ways = sure.ways;
                g_test.hits = sure.hits;
            }
            break;
        case CastAct::Aim:
            if (mode == Silent && in.target && !c.set_angles(yaw_only ? cam.pitch : aim.angles.pitch, aim.angles.yaw)) {
                in.manual = true;
                st.req.step(in);
                feedback = "Aim update unavailable";
                until = now + .5;
            }
            break;
        }
        // The live test ends with its request.
        if (testing) {
            const CastPhase ph = st.req.phase();
            g_test_opened |= ph != CastPhase::Idle;
            if (g_test_opened && (ph == CastPhase::Spent || ph == CastPhase::Idle)) {
                if (!g_test.cast) g_test.why = st.req.why();
                g_test.running = false;
                g_test_slot = -1;
            }
        }
        // What the overlay shows: the slot with an open request.
        if (st.req.phase() == CastPhase::Waiting || st.req.phase() == CastPhase::Casting) {
            L.open = true;
            L.cone = m.cone;
            L.circle = m.circle;
            L.color = m.color;
            L.prediction = m.prediction;
            snprintf(L.ability, sizeof L.ability, "%s", a->name);
            L.has_point = aim.ok;
            if (aim.ok) {
                auto marked = aim.angles;
                if (yaw_only) marked.pitch = cam.pitch;
                L.point = c.eye + game::forward(marked) * distance(c.eye, aim.point);
                L.meet = aim.meet;
                L.target_point = tg.point;
                L.led = aim.flight >= 0;
            }
            L.sure_on = gate;
            L.sure = sure_checked ? sure.sure() : st.req.phase() == CastPhase::Casting;
            L.ways = sure.ways;
            L.hits = sure.hits;
            L.miss = sure_why[0] ? "can't tell" : sure.miss;
            state = st.req.why();
        }
    }
    // The projectile of the slot under the cursor's ability, for the page.
    {
        static double next = 0;
        if (now >= next) {
            next = now + 1;
            char text[256] = "";
            size_t at = 0;
            for (int i = 0; i < 4 && at < sizeof text - 64; ++i) {
                const kit::Ability* a = slots[i].kit;
                if (!a || a->aim != kit::Aim::Projectile || !slots[i].entity) continue;
                const Shot s = shot_of(slots[i].entity);
                at += s.known ? (size_t)snprintf(text + at, sizeof text - at, "%s%s: %.0f u/s, drop %.0f, r %.1f%s",
                                                 at ? "; " : "", a->name, s.flight.speed, s.flight.gravity,
                                                 s.flight.radius, s.speed_is_base ? " (base speed)" : "")
                              : (size_t)snprintf(text + at, sizeof text - at, "%s%s: %s", at ? "; " : "", a->name, s.why);
            }
            p_shot.set("%s", at ? text : "no projectile abilities");
        }
    }
    publish(state);
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::combat - 11);   // reserve ability input before trigger and gun aim

} // namespace

bool test_cast(int slot, const char** why) {
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return false;
    };
    if (slot < 0 || slot > 3) return fail("a slot is 1 to 4");
    if (g_test.running) return fail("a test cast is under way");
    if (g_slot[slot].req.phase() != CastPhase::Idle) return fail("that slot's cast is busy");
    g_test = {};
    g_test.running = true;
    g_test_slot = slot;
    g_test_key = true;
    g_test_opened = false;
    if (why) *why = "";
    return true;
}

const CastTest& test_state() { return g_test; }

} // namespace gk::abilities
