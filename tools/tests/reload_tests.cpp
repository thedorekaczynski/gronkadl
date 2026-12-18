// features/reload: the active reload window as the client computes it, when
// a command presses, and, over the installed client.dll, that the client's
// window function still reads the fields the formula names and that the
// buttons pressed are the client's.
#include "core/mem.h"
#include "features/reload/logic.h"
#include "game/enums.h"
#include "game/fields.h"
#include "game/layout.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace gk;
using namespace gk::test;
namespace f = gk::game::fields;
namespace L = gk::game::layout;

GK_TEST(100, "reload: the window, as the client computes it") {
    reload::Window w;
    // Started at 100, paused half a second, ends 102.5: a 2 s reload. The
    // window sits at 60 % of it and is open 0.2 s.
    check(reload::window(100.f, .5f, 102.5f, .6f, .2f, w), "a reload makes a window");
    check(std::fabs(w.start - 100.5f) < 1e-4f, "it starts after the pause", "%.4f", w.start);
    check(std::fabs(w.open - 101.6f) < 1e-4f, "it opens at the fraction, less half the duration", "%.4f", w.open);
    check(std::fabs(w.close - 101.8f) < 1e-4f, "and stays open for the duration", "%.4f", w.close);
    check(!reload::window(100.f, 0, 100.f, .6f, .2f, w), "no span: no window");
    check(!reload::window(100.f, 3.f, 102.f, .6f, .2f, w), "paused past the end: no window");
    check(!reload::window(100.f, 0, 102.f, .6f, 0, w), "no duration: no window");
    check(!reload::window(100.f, 0, 102.f, 1.5f, .2f, w), "a fraction past the end: no window");
    check(!reload::window(NAN, 0, 102.f, .6f, .2f, w), "an unreadable time: no window");
}

GK_TEST(100, "reload: a command presses inside, a tick clear of each edge") {
    reload::Window w;
    reload::window(100.f, 0, 102.f, .5f, .2f, w);   // open 100.9 to 101.1
    const float tick = 1.f / 64;
    check(!reload::press(w, 100.89f, tick), "before it opens");
    check(!reload::press(w, w.open + tick / 2, tick), "inside the first tick");
    check(reload::press(w, w.open + tick, tick), "a tick in");
    check(reload::press(w, 101.f, tick), "the middle");
    check(!reload::press(w, w.close - tick / 2, tick), "inside the last tick");
    check(!reload::press(w, 101.2f, tick), "after it closes");
    check(!reload::press(w, 101.f, 0), "the tick unknown: never");
    // A window narrower than four ticks keeps its middle half.
    reload::window(100.f, 0, 102.f, .5f, .03f, w);
    check(reload::press(w, 101.f, tick), "a narrow window still presses in the middle");
    check(!reload::press(w, w.open + .005f, tick), "but not at its edge");
}

// The formula's fields, the way the client reads them: one function reads
// the delay start, end and paused time with the window's fraction and
// duration from the gun's VData. Another build that drops or moves any of
// them fails here, before the assist presses on numbers the client no
// longer uses.
GK_TEST(100, "reload: the client's window function reads the formula's fields") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const int timing = f::weapon::reload_timing_start.dumped();
    char ida[16];
    snprintf(ida, sizeof ida, "%02X %02X %02X %02X", timing & 0xFF, (timing >> 8) & 0xFF, (timing >> 16) & 0xFF,
             (timing >> 24) & 0xFF);
    std::vector<uintptr_t> hits(8192);
    const int n = std::min(mem::scan_all(img.m, ida, hits.data(), (int)hits.size()), (int)hits.size());
    std::vector<uintptr_t> fns;
    for (int i = 0; i < n; ++i) {
        const uintptr_t fn = mem::function_start(img.m, hits[i]);
        if (!fn || std::find(fns.begin(), fns.end(), fn) != fns.end()) continue;
        const size_t size = mem::function_size(img.m, fn);
        if (!size || size > 0x2000) continue;
        std::vector<uint8_t> body(size);
        if (!mem::read(fn, body.data(), size)) continue;
        bool all = true;
        for (const game::schema::Offset* o : {&f::weapon::reload_timing_start, &f::weapon::reload_timing_duration,
                                              &f::weapon::delay_start, &f::weapon::delay_end, &f::weapon::delay_paused,
                                              &f::weapon::in_reload, &f::weapon::can_active_reload})
            all &= mem::reads_disp(body.data(), size, o->dumped());
        if (all) fns.push_back(fn);
    }
    check(fns.size() == 1, "exactly one function reads them all", "%zu functions (%d places use the fraction)", fns.size(), n);
    if (fns.size() == 1) printf("        client+0x%llX\n", (unsigned long long)(fns[0] - img.m.base));
}

GK_TEST(100, "reload: the buttons pressed are the client's IN_ values") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const game::enums::Table t = game::enums::read(img.m, "IN_");
    check(t.ok, "the IN_ records are found", "%s", t.why);
    if (!t.ok) return;
    struct Key { const char* name; uint64_t ours; };
    const Key keys[] = {{"ATTACK", L::kAttackKey},     {"RELOAD", L::kReloadKey},      {"ABILITY1", L::kAbilityKey[0]},
                        {"ABILITY2", L::kAbilityKey[1]}, {"ABILITY3", L::kAbilityKey[2]}, {"ABILITY4", L::kAbilityKey[3]},
                        {"FORWARD", L::kForwardKey},   {"BACK", L::kBackKey},          {"MOVELEFT", L::kLeftKey},
                        {"MOVERIGHT", L::kRightKey}};
    int wrong = 0;
    for (const Key& k : keys) {
        const game::enums::Entry* e = t.find(k.name);
        if (e && (uint64_t)e->value == k.ours) continue;
        ++wrong;
        printf("        IN_%s: ours 0x%llX, the client has %s0x%llX\n", k.name, (unsigned long long)k.ours, e ? "" : "none ",
               e ? (unsigned long long)e->value : 0ull);
    }
    check(wrong == 0, "every key in game/layout.h matches", "%d wrong of %zu", wrong, std::size(keys));
}

GK_TEST(100, "reload: offset stays within the usable window") {
    const gk::reload::Window w{1, 2, 2.25f};
    constexpr float tick = 1.f / 64;
    check(!gk::reload::press(w, 2.05f, tick, .1f), "delay pending");
    check(gk::reload::press(w, 2.125f, tick, .1f), "delayed command");
    check(gk::reload::press(w, 2.25f - 2 * tick, tick, .5f), "oversized delay capped");
    check(!gk::reload::press(w, 2.25f, tick, .5f), "never outside safe window");
}

GK_TEST(100, "reload: a pause moves the window without starting a second reload") {
    reload::Timing timing;
    reload::Window before{}, after{};
    check(reload::window(50, 0, 52, .5f, .25f, before) &&
          reload::window(50, .25f, 52.25f, .5f, .25f, after) && after.open == before.open + .25f,
          "paused window moves by the pause");
    timing.pressed_start = 50;
    check(timing.already_pressed(50) && !timing.already_pressed(50.25f),
          "same reload stays spent, a new start matching the shifted window is fresh");
    check(!reload::window(50, -.1f, 52, .5f, .25f, after), "reject a negative pause");
    check(!reload::press(before, 51, INFINITY) && !reload::press({0, 1, INFINITY}, 51, .015f),
          "reject invalid clock and window");
}

GK_TEST(100, "reload: recover after a clock or weapon change") {
    reload::Timing t;
    constexpr float step = 1.f / 64;
    check(!t.observe(1, 2, 50) && t.observe(1, 2, 50 + step) && t.tick == step, "learn a tick");
    t.pressed_start = 49;
    check(!t.observe(1, 2, 50) && t.pressed_start == 49, "prediction correction keeps the sent press");
    check(!t.observe(1, 0, 51) && t.observe(1, 2, 51 + step) && t.pressed_start == 49, "temporary missing gun");
    check(t.observe(1, 3, 52) && t.pressed_start == -1, "new weapon can press");
    t.pressed_start = 51;
    check(!t.observe(1, 3, 1) && t.pressed_start == -1 && t.observe(1, 3, 1 + step), "clock reset recovers");
    check(!t.observe(4, 3, 5) && t.observe(4, 3, 5 + step), "respawn measures a new tick");
}

GK_TEST(100, "reload: gaps, a stale weapon and a respawn during the window") {
    reload::Timing t;
    constexpr float step = 1.f / 64;
    constexpr reload::Window win{10, 10.5f, 10.625f};
    t.observe(7, 12, 10.4375f);
    check(t.observe(7, 12, win.open, step) && t.tick == step &&
          reload::press(win, win.open + t.tick, t.tick), "four missing samples do not stretch the tick");
    t.pressed_start = 10;
    check(!t.observe(7, 13, win.open - step, step / 2) && t.tick == step && t.observe(7, 12, win.open + step, step) &&
          t.already_pressed(10), "corrected command with another gun cannot rearm the reload");
    check(t.observe(7 + 0x8000, 12, win.open + 2 * step, step) && !t.already_pressed(10),
          "a new pawn serial gets its own window even if storage is reused");
    t.pressed_start = 10;
    check(!t.observe(0, 0, 0) && !t.already_pressed(10) && !t.tick, "losing the pawn clears its clock and press");
}
