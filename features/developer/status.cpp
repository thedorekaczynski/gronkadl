// Developer / Status: what gronkadl knows about itself and the game right now.
// Every number comes from a Probe (platform/probe.h) or a layer's own
// summary: nothing here reaches into another layer's internals.
#include "core/build.h"
#include "core/log.h"
#include "game/game.h"
#include "game/rig_plans.h"
#include "game/schema.h"
#include "platform/config.h"
#include "platform/feature.h"
#include "platform/lifecycle.h"
#include "platform/probe.h"
#include "script/host.h"
#include "ui/ui.h"
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace gk::developer {
namespace {

void features();
void scripts();

const char* schema_state(game::schema::Status s) {
    switch (s) {
    case game::schema::Status::NotYet: return "not resolved yet";
    case game::schema::Status::Done: return "resolved";
    case game::schema::Status::Unavailable: return "unavailable: dumped offsets in use";
    }
    return "?";
}

void overview() {
    ui::card("Build");
    ui::stat("Commit", "%s%s%s", build::hash(), build::dirty()[0] ? " + " : "", build::dirty());
    ui::stat("Built", "%s", build::time());
    ui::stat("Unload", "%s", lifecycle::unloadable() ? "available (Settings / Menu)" : "not in this host");
    if (log::path()[0]) ui::stat("Log", "%s", log::path());
    ui::stat("Live config", "%s", config::status());

    ui::card("Game");
    ui::stat("Layer", "%s", game::status());
    const game::schema::Summary s = game::schema::summary();
    ui::stat_tone("Schema", s.status == game::schema::Status::Done ? ui::Tone::Good
                            : s.status == game::schema::Status::Unavailable ? ui::Tone::Warn : ui::Tone::Neutral,
                  "%s", schema_state(s.status));
    ui::stat("Fields resolved", "%d of %d", s.resolved, s.total);
    ui::stat_tone("Moved / missing", s.missing ? ui::Tone::Warn : ui::Tone::Neutral, "%d / %d", s.moved, s.missing);
    if (s.missing) ui::callout(ui::Tone::Warn, "Missing fields keep their dumped offsets. The log names them.");
    int plans = 0;
    game::rig::plans(&plans);
    ui::stat("Rig plans", "%d per-model exception%s", plans, plans == 1 ? "" : "s");

    scripts();
    features();
}

// Each script's file, and what a running one costs.
void scripts() {
    static std::vector<std::shared_ptr<const script::View>> views;
    script::views(views);
    if (views.empty() || !ui::card("Scripts")) return;
    for (const auto& v : views) {
        char what[160];
        const int n = snprintf(what, sizeof what, "%s%s%s", v->header.version.empty() ? "" : "v",
                               v->header.version.c_str(), v->example ? ", example" : "");
        if (v->state == script::State::Running && n >= 0 && (size_t)n < sizeof what) {
            const double mb = v->memory / 1048576.0;
            snprintf(what + n, sizeof what - n, "%s%.1f MB of 16, %.2f ms a second", n ? "; " : "", mb, v->cost_ms);
        }
        ui::stat(v->file.c_str(), "%s", what[0] ? what : "-");
    }
}

ui::Tone tone_of(Health h) {
    switch (h) {
    case Health::Ok: return ui::Tone::Good;
    case Health::Waiting: return ui::Tone::Info;
    case Health::Degraded: return ui::Tone::Warn;
    case Health::Failed: return ui::Tone::Bad;
    default: return ui::Tone::Neutral;
    }
}

const char* word_for(Health h) {
    switch (h) {
    case Health::Ok: return "running";
    case Health::Waiting: return "waiting";
    case Health::Degraded: return "degraded";
    case Health::Failed: return "failed";
    default: return "off";
    }
}

// Features that report their state (platform/feature.h); the rest are pages
// whose logic isn't ported yet.
void features() {
    ui::card("Features");
    if (!Feature::first()) { ui::note("No feature reports its state yet."); return; }
    for (Feature* f = Feature::first(); f; f = f->next()) {
        ui::push_id(f->id);
        if (f->detail && f->detail[0]) ui::stat_tone(f->name, tone_of(f->health), "%s: %s", word_for(f->health), f->detail);
        else ui::stat_tone(f->name, tone_of(f->health), "%s", word_for(f->health));
        if (f->about && f->about[0]) ui::tooltip("%s", f->about);
        ui::pop_id();
    }
}

// Every probe, one card per group, in the order they registered.
void probes() {
    const char* groups[16];
    int n = 0;
    for (Probe* p = Probe::first(); p; p = p->next()) {
        bool seen = false;
        for (int i = 0; i < n; ++i) seen |= !strcmp(groups[i], p->group());
        if (!seen && n < 16) groups[n++] = p->group();
    }
    if (!n) { ui::card("Probes"); ui::note("Nothing has reported yet."); return; }
    for (int g = 0; g < n; ++g) {
        if (!ui::card(groups[g])) continue;
        for (Probe* p = Probe::first(); p; p = p->next())
            if (!strcmp(p->group(), groups[g])) {
                const auto line = p->text();
                ui::stat(p->name(), "%s", line[0] ? line.data() : "-");
            }
    }
}

ui::Page p_overview{"Developer", "Status", "Overview", overview, ui::Icon::gauge, ui::Wide, 0};
ui::Page p_probes{"Developer", "Status", "Probes", probes, ui::Icon::gauge, 0, 1};

} // namespace
} // namespace gk::developer
