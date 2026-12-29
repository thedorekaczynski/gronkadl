// Developer / Combat: what the combat features are doing right now, kept off
// their own pages (those are settings only). Aim and trigger publish from the
// game's thread; line of sight is game/los.h's own status.
#include "core/clock.h"
#include "features/aim/limits.h"
#include "features/aim/live.h"
#include "features/aim/settings.h"
#include "features/trigger/settings.h"
#include "game/los.h"
#include "ui/ui.h"
#include <cstdio>

namespace gk::developer {

extern cfg::Bool netlog;   // netlog.cpp

namespace {

ui::Tone tone_of(game::los::State s) {
    switch (s) {
    case game::los::State::Ready: return ui::Tone::Good;
    case game::los::State::Checking: return ui::Tone::Info;
    case game::los::State::Failed: return ui::Tone::Bad;
    default: return ui::Tone::Neutral;
    }
}

void page() {
    const double t = gk::now();

    ui::card("Line of sight");
    const game::los::Status s = game::los::status();
    ui::stat_tone("State", tone_of(s.state), "%s", game::los::state_name(s.state));
    ui::stat("Why", "%s", s.why);
    if (s.proof[0]) ui::stat("Trace found on", "%s", s.proof);
    if (s.tries) {
        const auto ray = [](const game::los::Status::Test& r, char* out, size_t n) {
            if (!r.ran) snprintf(out, n, "no answer");
            else snprintf(out, n, "%.3f%s", r.fraction, r.start_solid ? " (started solid)" : "");
        };
        char up[40], down[40];
        ray(s.up, up, sizeof up);
        ray(s.down, down, sizeof down);
        ui::stat("Self-test", "up %s, down %s; %d tr%s", up, down, s.tries, s.tries == 1 ? "y" : "ies");
        ui::tooltip("Passes with up 1.000 (nothing 8 units above the camera) and down between 0 and 1 (the floor).");
    }
    ui::stat("Traces", "%ld (%ld clear, %ld blocked, %ld bad)", s.traces, s.clear, s.blocked, s.bad);
    ui::stat("Saved by the cache", "%ld; %ld over budget", s.cached, s.over_budget);
    ui::stat("Last command", "%d of %d traces", s.used, game::los::kBudget);
    if (s.wrong_thread) ui::stat_tone("Off-thread asks", ui::Tone::Warn, "%ld (refused)", s.wrong_thread);
    ui::note("Developer / Status / Probes, LOS Crosshair: what a ray along your view hits, four times a second.");

    ui::card("Aim");
    const aim::Live& A = aim::live.acquire();
    const bool aim_fresh = A.time > 0 && t - A.time < 1;
    if (!aim::enabled) ui::stat("State", "Off");
    else if (!aim_fresh) ui::stat("State", "No commands: not in a match");
    else {
        ui::stat("State", "%s", A.state);
        if (A.has_point) ui::stat("Target", "%s%s", A.target, A.locked ? " (held)" : "");
        if (A.phase[0]) ui::stat("Hand", "%s", A.phase);
        ui::stat("In view", "%d candidates", A.in_fov);
        ui::stat("Written", "%ld", A.writes);
        if (A.refusals) ui::stat_tone("Refused", ui::Tone::Warn, "%ld", A.refusals);
    }
    // On whenever pSilent applies it: always without Unsafe mode.
    if (aim::caps(aim::unsafe_mode, 0, aim::limit_heads, aim::head_ceiling, 0).heads) {
        if (A.head_rate < 0) ui::stat("Headshots", "no engagements yet");
        else ui::stat("Headshots", "%.0f%% over ~%.0f engagements", A.head_rate, A.engagements);
    }

    ui::card("Network");
    ui::toggle(netlog, ui::Icon::terminal);
    ui::note("[netlog] lines in the log: the command clock, enemy casts, projectiles and particles, your states, hits "
             "on you.");

    ui::card("Trigger");
    const trigger::Live& T = trigger::live.acquire();
    const bool trig_fresh = T.time > 0 && t - T.time < 1;
    if (!trigger::enabled) ui::stat("State", "Off");
    else if (!trig_fresh) ui::stat("State", "No commands: not in a match");
    else {
        ui::stat("State", "%s", T.state);
        if (T.target[0]) ui::stat("On target", "%s", T.target);
        ui::stat("Clicks", "%ld", T.clicks);
    }
}

ui::Page p{"Developer", "Combat", "Live", page, ui::Icon::aim, ui::Wide, 15};

} // namespace
} // namespace gk::developer
