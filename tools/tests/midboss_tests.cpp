// game/midboss, features/midboss and platform/chime: the roar threshold
// function found by shape in the installed client.dll, when the alert speaks
// over a made-up attempt on the boss, and the chime's sound.
#include "core/mem.h"
#include "features/midboss/logic.h"
#include "game/fields.h"
#include "game/midboss.h"
#include "platform/chime.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace f = gk::game::fields;

GK_TEST(99, "midboss: the roar threshold function found in the installed client.dll") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    check(mem::rtti_vtable(img.m, ".?AVC_NPC_MidBoss@@") != 0, "C_NPC_MidBoss is a class here");
    int count = 0;
    const uintptr_t fn = game::midboss::find(img.m, f::midboss::roar_fraction.dumped(), f::midboss::roar_leading.dumped(),
                                             f::midboss::roar_trailing.dumped(), &count);
    check(fn != 0, "exactly one function has its shape", "%d do", count);
    if (!fn) return;
    printf("        client.dll+0x%llX\n", (unsigned long long)(fn - img.m.base));
    check(mem::function_start(img.m, fn) == fn, "it is a function's start");
    // Other offsets match nothing: the shape is the fields', not a pattern
    // that would match any float loads.
    check(game::midboss::find(img.m, f::midboss::roar_fraction.dumped() + 4, f::midboss::roar_leading.dumped(),
                              f::midboss::roar_trailing.dumped()) == 0,
          "a wrong base offset finds nothing");
    check(game::midboss::find(img.m, f::midboss::roar_fraction.dumped(), f::midboss::roar_leading.dumped(),
                              f::midboss::roar_trailing.dumped() + 4) == 0,
          "a wrong Trailing offset finds nothing");
}

namespace {
using midboss::Look;
using midboss::Say;
using midboss::Watch;
using midboss::Who;

Look boss(double t, int health, bool ally = false) {
    Look l;
    l.time = t;
    l.found = l.alive = true;
    l.handle = 0x1234;
    l.health = health;
    l.max_health = 12500;
    l.ally_near = ally;
    return l;
}

// Steps `w` from t0 to t1 at 250 Hz, health falling from h0 to h1; every
// alert's kind and time into `said`.
int run(Watch& w, double t0, double t1, int h0, int h1, float roar, Say* said, double* when, int cap, bool ally = false) {
    int n = 0;
    for (double t = t0; t <= t1; t += .004) {
        const double k = t1 > t0 ? (t - t0) / (t1 - t0) : 1;
        const Say s = w.step(boss(t, (int)std::lround(h0 + (h1 - h0) * k), ally), roar);
        if (s != Say::None && n < cap) { said[n] = s; when[n] = t; ++n; }
    }
    return n;
}
} // namespace

GK_TEST(60, "midboss: the enemy team starting on the boss is called once, then once near the roar") {
    Watch w;
    Say said[8];
    double when[8];
    // Full and untouched for 5 s: nothing.
    check(run(w, 0, 5, 12500, 12500, .3f, said, when, 8) == 0, "a boss nobody hits says nothing");
    // Then 300 HP/s with nobody from your team near it.
    int n = run(w, 5, 31, 12500, 12500 - 300 * 26, .3f, said, when, 8);
    check(n >= 1 && said[0] == Say::Started, "the first alert says it started");
    check(n >= 1 && when[0] - 5 < 1.0, "within a second of the first loss", "%.2f s", n ? when[0] - 5 : -1);
    check(w.who() == Who::Enemy, "put on the enemy team");
    // It ends at 4700 (37.6 %): the roar is at 30 %, so the second alert
    // came once it was under 40 %, about 25 s in.
    check(n == 2 && said[1] == Say::NearRoar, "a second alert near the roar", "%d alerts", n);
    check(n == 2 && std::abs(when[1] - 30) < .1, "when it reached 40 %", "%.2f s", n == 2 ? when[1] : -1);
    // Still falling: nothing more.
    n = run(w, 31, 35, 4700, 4000, .3f, said, when, 8);
    check(n == 0, "no repeat while the same attempt goes on", "%d", n);
}

GK_TEST(60, "midboss: your own team on it is not an alert, and a quiet boss re-arms") {
    Watch w;
    Say said[8];
    double when[8];
    int n = run(w, 0, 10, 12500, 10000, .3f, said, when, 8, true);
    check(n == 0, "health falling with a teammate there says nothing", "%d", n);
    check(w.who() == Who::Yours, "put on your team");

    Watch e;
    n = run(e, 0, 5, 12500, 11000, -1, said, when, 8);
    check(n == 1 && said[0] == Say::Started, "an enemy attempt with the roar unknown: one alert", "%d", n);
    // They stop; 20 s later they come back: a new attempt.
    run(e, 5, 25, 11000, 11000, -1, said, when, 8);
    n = run(e, 25, 28, 11000, 10000, -1, said, when, 8);
    check(n == 1 && said[0] == Say::Started, "after a quiet spell a new attempt is called again", "%d", n);
}

GK_TEST(60, "midboss: health out of view decides nothing, and a new boss starts over") {
    Watch w;
    for (double t = 0; t < 5; t += .004) {
        Look l = boss(t, 12500 - (int)(t * 400));
        l.dormant = true;
        check(w.step(l, .3f) == Say::None, "a dormant boss's stale health is not a loss");
        if (w.loss() != 0) { check(false, "no loss measured while dormant"); break; }
    }
    // Slow chip damage under the loss line: nothing.
    Say said[8];
    double when[8];
    Watch c;
    const int n = run(c, 0, 10, 12500, 12500 - 30, .3f, said, when, 8);
    check(n == 0, "a few HP over seconds is not an attempt", "%d", n);
    // Regeneration up is never a loss.
    Watch r;
    check(run(r, 0, 5, 11000, 12500, .3f, said, when, 8) == 0, "health going up says nothing");
}

GK_TEST(30, "chime: a short, quiet WAV that never clips or clicks") {
    const std::vector<uint8_t> full = chime::wav(1), soft = chime::wav(.4f), none = chime::wav(0);
    check(full.size() > 44 && !std::memcmp(full.data(), "RIFF", 4) && !std::memcmp(full.data() + 8, "WAVE", 4),
          "a RIFF WAVE file");
    uint32_t rate = 0, data = 0;
    std::memcpy(&rate, full.data() + 24, 4);
    std::memcpy(&data, full.data() + 40, 4);
    check(rate == 48000, "48 kHz", "%u", rate);
    check(data + 44 == full.size(), "the data chunk's size is the file's", "%u", data);
    const double seconds = data / 2.0 / rate;
    check(seconds > .2 && seconds < 1, "under a second", "%.2f s", seconds);
    auto peak = [](const std::vector<uint8_t>& v) {
        int p = 0;
        for (size_t i = 44; i + 1 < v.size(); i += 2) {
            int16_t s;
            std::memcpy(&s, v.data() + i, 2);
            p = std::max(p, std::abs((int)s));
        }
        return p;
    };
    const int pf = peak(full), ps = peak(soft);
    const double dbfs = 20 * std::log10(pf / 32767.0);
    check(dbfs <= -17.5 && dbfs > -30, "full volume peaks near -18 dBFS", "%.1f dBFS", dbfs);
    check(std::abs(ps - pf * .4) <= pf * .02 + 2, "the volume scales it", "%d vs %d", ps, pf);
    check(peak(none) == 0, "volume 0 is silent");
    int16_t first, last;
    std::memcpy(&first, full.data() + 44, 2);
    std::memcpy(&last, full.data() + full.size() - 2, 2);
    check(std::abs((int)first) < 200 && std::abs((int)last) < 200, "starts and ends at rest", "%d, %d", first, last);
}
