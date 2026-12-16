// features/developer/leadtest.cpp - the forecast (combat/forecast) scored
// against what happened, on the live game, with no one at the controls.
//
// From outside: write a number of seconds into <config folder>\leadtest.request
// (tools/live.ps1 leadtest [seconds]). For that long, every hero the server
// sends (any team, not you) is forecast from where it is now, four times a
// second each; when each horizon (0.1, 0.25, 0.5 and 1 s) comes, the forecast
// is compared with where the hero really is. Two baselines are scored the
// same way: standing still, and a straight line at its velocity. The
// summary gives each horizon's mean and 90th-percentile miss for all three,
// over everyone and over the samples that started in the air.
#include "core/clock.h"
#include "core/log.h"
#include "features/combat/forecast.h"
#include "game/world.h"
#include "platform/config.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

namespace gk::developer {
namespace {

constexpr double kHorizon[] = {.1, .25, .5, 1.0};
constexpr int kHorizons = 4;
constexpr double kEvery = .25;       // seconds between samples of one hero
enum Model { Forecast, Straight, Still, kModels };
const char* const kModelName[] = {"forecast", "straight line", "standing still"};

struct Pending {
    uint32_t handle = 0;
    double at = 0;                   // when the forecast was made
    bool air = false;
    V3 predicted[kHorizons][kModels]{};
    bool scored[kHorizons]{};
};

struct Test {
    double until = 0;                // 0: none running
    std::vector<Pending> pending;
    struct Last { uint32_t handle; double at; };
    std::vector<Last> last;          // when each hero was last sampled
    std::vector<float> miss[2][kHorizons][kModels];   // [air only][horizon][model]
} g;
double g_next_check = 0;
Probe p_test{"Aim", "Lead test"};

double requested() {
    const std::string path = std::string(config::folder()) + "\\leadtest.request";
    HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return 0;
    char buf[8] = {};
    DWORD n = 0;
    ReadFile(h, buf, sizeof buf - 1, &n, nullptr);
    CloseHandle(h);
    DeleteFileA(path.c_str());
    const double v = atof(buf);
    return v >= 1 && v <= 600 ? v : -1;
}

double sampled_at(uint32_t handle) {
    for (const Test::Last& l : g.last)
        if (l.handle == handle) return l.at;
    return -1;
}
void mark(uint32_t handle, double at) {
    for (Test::Last& l : g.last)
        if (l.handle == handle) { l.at = at; return; }
    g.last.push_back({handle, at});
}

float percentile(std::vector<float> v, double p) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, (size_t)(p * (v.size() - 1) + .5))];
}
float mean(const std::vector<float>& v) {
    double s = 0;
    for (float x : v) s += x;
    return v.empty() ? 0 : (float)(s / v.size());
}

void summary() {
    for (int air = 0; air < 2; ++air) {
        for (int k = 0; k < kHorizons; ++k) {
            const size_t n = g.miss[air][k][Forecast].size();
            if (!n) continue;
            char line[256];
            int at = snprintf(line, sizeof line, "[leadtest] %s %.2f s, %zu samples:", air ? "in the air" : "everyone",
                              kHorizon[k], n);
            for (int m = 0; m < kModels && at < (int)sizeof line; ++m)
                at += snprintf(line + at, sizeof line - at, " %s %.1f u (90%% %.1f)%s", kModelName[m],
                               mean(g.miss[air][k][m]), percentile(g.miss[air][k][m], .9), m + 1 < kModels ? ";" : "");
            GK_INFO("%s", line);
        }
    }
    GK_INFO("[leadtest] done");
    p_test.set("done: %zu samples at 0.5 s, forecast misses %.1f u on average, a straight line %.1f u",
               g.miss[0][2][Forecast].size(), mean(g.miss[0][2][Forecast]), mean(g.miss[0][2][Straight]));
    g = {};
}

void watch(const ev::Tick&) {
    const double now = gk::now();
    if (!g.until) {
        if (now < g_next_check) return;
        g_next_check = now + .5;
        const double s = requested();
        if (s < 0) GK_WARN("[leadtest] seconds are 1 to 600");
        if (s <= 0) return;
        g = {};
        g.until = now + s;
        GK_INFO("[leadtest] %.0f s", s);
        p_test.set("running for %.0f s", s);
    }
    const game::World& w = game::world::for_worker();
    // Score what has come due.
    for (Pending& p : g.pending) {
        const game::Hero* h = nullptr;
        for (int i = 0; i < w.heroes; ++i)
            if (w.hero[i].handle == p.handle) h = &w.hero[i];
        for (int k = 0; k < kHorizons; ++k) {
            if (p.scored[k] || now < p.at + kHorizon[k]) continue;
            p.scored[k] = true;
            // Only while it's still being sent, alive, and on time (a late tick is no measure).
            if (!h || h->dormant || !h->alive || now > p.at + kHorizon[k] + .02) continue;
            for (int m = 0; m < kModels; ++m) {
                const float miss = distance(p.predicted[k][m], h->origin);
                g.miss[0][k][m].push_back(miss);
                if (p.air) g.miss[1][k][m].push_back(miss);
            }
        }
    }
    std::erase_if(g.pending, [](const Pending& p) { return p.scored[kHorizons - 1]; });
    if (now >= g.until) {
        if (g.pending.empty()) summary();
        return;
    }
    // New samples.
    const game::motion::Rules rules = combat::live_rules();
    static combat::Track track;
    for (int i = 0; i < w.heroes; ++i) {
        const game::Hero& h = w.hero[i];
        if (h.dormant || !h.alive || h.handle == w.local.pawn) continue;
        const double last = sampled_at(h.handle);
        if (last >= 0 && now < last + kEvery) continue;
        if (!combat::forecast(h, h.origin, kHorizon[kHorizons - 1] + rules.tick, rules, track)) continue;
        mark(h.handle, now);
        Pending p;
        p.handle = h.handle;
        p.at = now;
        p.air = !h.ground;
        for (int k = 0; k < kHorizons; ++k) {
            p.predicted[k][Forecast] = track.at(kHorizon[k]);
            p.predicted[k][Straight] = h.origin + h.velocity * (float)kHorizon[k];
            p.predicted[k][Still] = h.origin;
        }
        g.pending.push_back(p);
    }
}
GK_SUBSCRIBE(ev::tick, watch, ev::order::late);

} // namespace
} // namespace gk::developer
