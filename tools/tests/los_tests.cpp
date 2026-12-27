// Line of sight: the engine's trace chain against the installed client.dll
// (found, proven, a relink accepted, a change refused), what a hit means, and
// the game-thread service (self-test, cache, budget, thread, faults) against
// a made-up world with a floor, a wall and targets. No game code runs here:
// the image is mapped as data.
#include "core/mem.h"
#include "game/layout.h"
#include "game/los.h"
#include "game/trace.h"
#include "game/world.h"
#include "tools/tests/fake_los.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <windows.h>
#include <cmath>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

using namespace gk;
using namespace gk::test;
namespace trace = gk::game::trace;
namespace los = gk::game::los;

GK_TEST(84, "trace: the chain on the installed client.dll") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const trace::Chain c = trace::resolve(img.m);
    const auto rva = [&](uintptr_t a) { return a ? (unsigned long long)(a - img.m.base) : 0ull; };
    if (!c) { check(false, "the installed trace chain resolves", "%s", c.why); return; }
    printf("        caller +0x%llX, manager +0x%llX, entity trace +0x%llX, TraceShape +0x%llX\n", rva(c.site),
           rva(c.manager), rva(c.entity), rva(c.shape));
    // The relink proof rests on this: the recorded sizes ARE the unwind table's.
    const struct { uintptr_t at; const game::layout::TraceBody& b; } body[] = {
        {c.ray, game::layout::kTraceRay},     {c.entity, game::layout::kTraceEntity},
        {c.filter, game::layout::kTraceFilter}, {c.run, game::layout::kTraceRun},
        {c.shape, game::layout::kTraceShape}, {c.result, game::layout::kTraceResult},
        {c.init, game::layout::kTraceInit}};
    check(mem::function_size(img.m, c.ray) == 0,
          "the ray constructor is a leaf: no unwind entry, so its masked body alone holds it");
    // The installed build can be a relink. Demand the exact verdict when
    // all raw hashes match and the structural verdict only when they differ.
    // Both must pass the fingerprint, size and watchdog checks below.
    int exact = 0;
    for (int i = 0; i < 7; ++i)
        if (c.hash[i] == body[i].b.hash) ++exact;
    const auto expected = exact == 7 ? trace::Proof::Exact : trace::Proof::Structure;
    check(c.proof == expected, "proof agrees with the raw fingerprints", "%d of 7 exact, %s (%s)",
          exact, trace::proof_name(c.proof), c.why);

    // The masked fingerprints as recorded: what a relinked build is held to.
    int masked = 0;
    for (int i = 0; i < 7; ++i) {
        uint64_t h = 0;
        const bool read = trace::masked_hash(body[i].at, body[i].b.size, &h);
        if (read && h == body[i].b.masked) ++masked;
        else printf("        %s: masked 0x%016llXull, recorded 0x%016llXull\n", body[i].b.name,
                    (unsigned long long)h, (unsigned long long)body[i].b.masked);
    }
    check(masked == 7, "every body's masked fingerprint as recorded", "%d of 7", masked);
    // Every body decodes to its last byte, with the addresses a relink moves
    // counted.
    int decoded = 0, moved = 0;
    for (int i = 0; i < 7; ++i) {
        uint16_t r[64];
        const int k = trace::relocations(body[i].at, body[i].b.size, r, 64);
        if (k >= 0) ++decoded, moved += k;
    }
    check(decoded == 7, "every body decodes", "%d of 7, %d addresses a relink moves", decoded, moved);
    int sized = 0;
    for (int i = 1; i < 7; ++i) {
        const size_t n = mem::function_size(img.m, body[i].at);
        if (n == body[i].b.size) ++sized;
        else printf("        %s: unwind size 0x%zX, recorded 0x%zX\n", body[i].b.name, n, body[i].b.size);
    }
    check(sized == 6, "the other six start where the graph says, at their recorded size (chained entries included)",
          "%d of 6", sized);
    const char* why = "";
    const bool held = trace::intact(img.m, c, &why);   // before the check, which prints why
    check(held, "and the watchdog finds it intact", "%s", why);
}

GK_TEST(84, "trace: a relink is accepted on structure, a change isn't") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const trace::Chain real = trace::resolve(img.m);
    if (!real) { check(false, "the chain resolves to start from", "%s", real.why); return; }

    // A relink: an address in a body moves (a displacement, a call's
    // target), every instruction and size stays. The result conversion's
    // first relocatable field is changed: it isn't a call the graph follows.
    uint16_t rel[64];
    const int nrel = trace::relocations(real.result, game::layout::kTraceResult.size, rel, 64);
    check(nrel > 0, "the result conversion has addresses a relink moves", "%d", nrel);
    if (nrel <= 0) return;
    img.duplicate();
    img.copy[img.in_copy(real.result) - img.c.base + rel[0]] ^= 0x5A;
    trace::Chain c = trace::resolve(img.c);
    check(c.proof == trace::Proof::Structure, "a moved address: accepted as a relink", "%s (%s)",
          trace::proof_name(c.proof), c.why);
    const char* why = "";
    img.copy[img.in_copy(real.shape) - img.c.base + 0x20] ^= 0x11;
    const bool still = trace::intact(img.c, c, &why);
    check(!still, "the watchdog sees code change after that", "%s", why);

    // Any other byte is a real change, at the same size.
    img.duplicate();
    size_t plain = 0;
    for (size_t at = 0x10; at < game::layout::kTraceResult.size && !plain; ++at) {
        bool moved = false;
        for (int i = 0; i < nrel && i < 64; ++i) moved |= at >= rel[i] && at < rel[i] + 4u;
        if (!moved) plain = at;
    }
    img.copy[img.in_copy(real.result) - img.c.base + plain] ^= 0x01;
    c = trace::resolve(img.c);
    check(!c && (strstr(c.why, "beyond the addresses") || strstr(c.why, "decode")),
          "a changed instruction at the same size is refused", "%s", c.why);

    // The ray constructor is held the same way.
    img.duplicate();
    img.copy[img.in_copy(real.ray) - img.c.base + 4] ^= 0x01;
    c = trace::resolve(img.c);
    check(!c, "a changed ray constructor is refused", "%s", c.why);

    // A function that changed size is refused, even when only an address
    // in it moved.
    uint16_t init_rel[8];
    const int ninit = trace::relocations(real.init, game::layout::kTraceInit.size, init_rel, 8);
    check(ninit > 0, "the result initializer has addresses a relink moves", "%d", ninit);
    if (ninit <= 0) return;
    img.duplicate();
    img.copy[img.in_copy(real.init) - img.c.base + init_rel[0]] ^= 0x22;   // not exact any more
    {
        const auto* dos = (const IMAGE_DOS_HEADER*)img.copy.data();
        const auto* nt = (const IMAGE_NT_HEADERS64*)(img.copy.data() + dos->e_lfanew);
        const IMAGE_DATA_DIRECTORY d = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
        auto* f = (RUNTIME_FUNCTION*)(img.copy.data() + d.VirtualAddress);
        const uint32_t rva = (uint32_t)(real.init - img.m.base);
        for (size_t i = 0; i < d.Size / sizeof *f; ++i)
            if (f[i].BeginAddress == rva) { f[i].EndAddress += 0x10; break; }
    }
    c = trace::resolve(img.c);
    check(!c && strstr(c.why, "size"), "a body of another size is refused", "%s", c.why);

    // Two callers: ambiguous code isn't called.
    img.duplicate();
    const size_t site = img.in_copy(real.site) - img.c.base, len = 0x36;
    memcpy(&img.copy[img.in_copy(real.shape) - img.c.base + 0x200], &img.copy[site], len);
    c = trace::resolve(img.c);
    check(!c && strstr(c.why, "more than once"), "a second matching caller is refused", "%s", c.why);
}

GK_TEST(84, "trace: what a hit means") {
    const uintptr_t target = 0x5000;
    trace::Hit h;
    check(trace::judge(h, target) == trace::Verdict::Bad, "no call: bad, not clear");
    h.ran = true;
    h.fraction = NAN;
    check(trace::judge(h, target) == trace::Verdict::Bad, "a NaN fraction: bad");
    h.fraction = 1.5f;
    check(trace::judge(h, target) == trace::Verdict::Bad, "a fraction past 1: bad");
    h.fraction = 1;
    h.start_solid = true;
    check(trace::judge(h, target) == trace::Verdict::Bad, "started inside something: bad");
    h.start_solid = false;
    check(trace::judge(h, target) == trace::Verdict::Clear, "reached the end: clear");
    h.fraction = .4f;
    h.entity = target;
    check(trace::judge(h, target) == trace::Verdict::Clear, "stopped on the target: clear");
    h.entity = 0x6000;
    check(trace::judge(h, target) == trace::Verdict::Blocked, "stopped on something else: blocked");
    h.entity = 0;
    check(trace::judge(h, 0) == trace::Verdict::Blocked, "no target and no hit entity isn't contact");
}

// ---- the service, over a made-up world ----
namespace {

// The made-up world: tools/tests/fake_los.h.
namespace fake = gk::test::fake;
fake::World& g_fake = fake::world;
constexpr uintptr_t kWorldEnt = fake::kWorld;
uintptr_t fake_entity(uint32_t handle) { return fake::entity(handle); }
trace::Hit fake_trace(V3 a, V3 b, uintptr_t skip, los::Layer layer) { return fake::trace(a, b, skip, layer); }
void scene() { fake::reset(); }
void target(uint32_t handle, V3 at) { fake::target(handle, at); }

const V3 kEye{0, 0, 100};

} // namespace

GK_TEST(85, "los: nothing is believed before the self-test") {
    scene();
    los::reset();
    check(los::status().state == los::State::Off, "off until attached");
    los::attach(&fake_trace, &fake_entity, "fake");
    check(los::status().state == los::State::Checking, "attached: checking");
    target(7, {1000, 300, 0});
    los::begin(kEye, 1, 1.0);
    check(los::ready(), "a clear ray up and a floor below: ready", "%s", los::status().why);

    scene();
    g_fake.ceiling = 104;
    los::attach(&fake_trace, &fake_entity, "fake");
    for (int i = 0; i < 10; ++i) los::begin(kEye, 1, 1.0 + i * .01);
    check(los::status().state == los::State::Checking, "under a low ceiling: inconclusive, still checking");
    check(los::check(7, los::Part::Chest, {1000, 300, 50}) == los::Seen::Unknown, "and nothing is answered meanwhile");
    g_fake.ceiling = 0;
    los::begin(kEye, 1, 1.2);
    check(los::ready(), "out from under it: ready");

    scene();
    g_fake.nonsense = true;
    los::attach(&fake_trace, &fake_entity, "fake");
    for (int i = 0; i < 3; ++i) los::begin(kEye, 1, 2.0 + i * .01);
    const los::Status s = los::status();
    check(s.state == los::State::Failed && strstr(s.why, "make sense"), "results that make no sense: failed", "%s",
          s.why);
}

GK_TEST(85, "los: walls, targets, the cache and the budget") {
    scene();
    target(7, {1000, 300, 0});    // in the open
    target(8, {1000, -300, 0});   // behind the wall
    los::attach(&fake_trace, &fake_entity, "fake");
    los::begin(kEye, 1, 1.0);
    check(los::check(7, los::Part::Chest, {1000, 300, 50}) == los::Seen::Visible, "a target in the open: visible");
    check(los::check(8, los::Part::Chest, {1000, -300, 50}) == los::Seen::Hidden, "one behind the wall: hidden");
    check(los::check(7, los::Part::Head, {1000, 300, 200}) == los::Seen::Visible,
          "a point past the target but in the open: visible (the ray reached its end)");

    check(los::segment(kEye, {1000, 300, 50}, 7) == los::Seen::Visible, "clear cast trajectory");
    check(los::segment(kEye, {1000, -300, 50}, 8) == los::Seen::Hidden, "cast path behind wall");
    // Where target 7 will be: 300 u further along the ray past its body, a
    // wall between. The trace stops on the body as it stands now.
    {
        const V3 now{1000, 300, 50}, dir = (now - kEye) * (1.f / length(now - kEye));
        const V3 later = now + dir * 300, close = now + dir * 20;
        g_fake.boxes.push_back({kWorldEnt, now + dir * 150 - V3{10, 60, 60}, now + dir * 150 + V3{10, 60, 60}});
        check(los::segment(kEye, later, 7) == los::Seen::Visible, "without a near limit the body answers for the point");
        check(los::segment(kEye, later, 7, 48) == los::Seen::Unknown,
              "a point well past the body, behind a wall: not visible");
        check(los::segment(kEye, close, 7, 48) == los::Seen::Visible, "a point at the body itself: visible");
        g_fake.boxes.pop_back();
    }
    // The world alone: a body on the way stops the sight trace, not that one.
    {
        float sight = -1, world = -1;
        const V3 past{1100, 330, 45};   // on through target 7's chest
        check(los::fraction(kEye, past, sight) && sight < 1, "the sight trace stops at the body", "%.2f", sight);
        check(los::world(kEye, past, world) && world == 1, "the world's passes through it", "%.2f", world);
        check(los::world(kEye, {1000, -300, 50}, world) && world < 1, "and stops at the wall");
    }
    const int calls = g_fake.calls;
    los::begin(kEye, 1, 1.02);
    los::check(7, los::Part::Chest, {1000, 300, 50});
    check(g_fake.calls == calls, "asked again 20 ms later: cached, no trace");
    los::begin(kEye + V3{40, 0, 0}, 1, 1.03);
    los::check(7, los::Part::Chest, {1000, 300, 50});
    check(g_fake.calls == calls + 1, "the eye moved: traced again");
    los::begin(kEye, 1, 1.2);
    los::check(7, los::Part::Chest, {1000, 300, 50});
    check(g_fake.calls == calls + 2, "older than 40 ms: traced again");

    // The budget: 16 traces a command, then cached answers or Unknown.
    los::begin(kEye, 1, 2.0);
    int unknown = 0;
    for (uint32_t h = 100; h < 120; ++h) {
        target(h, {800, (float)(h - 100) * 40 + 100, 0});
        if (los::check(h, los::Part::Chest, {800, (float)(h - 100) * 40 + 100, 40}) == los::Seen::Unknown) ++unknown;
    }
    check(unknown == 4, "20 new targets in one command: 16 answered, 4 wait", "%d unknown", unknown);
    check(los::check(0, los::Part::Chest, {}) == los::Seen::Unknown, "no target handle: unknown");

    // Another thread gets nothing, and is counted.
    los::begin(kEye, 1, 3.0);
    los::Seen other = los::Seen::Visible;
    std::thread([&] { other = los::check(7, los::Part::Chest, {1000, 300, 50}); }).join();
    check(other == los::Seen::Unknown, "a check from another thread: unknown, never a trace");

    // A fault stops LOS for good.
    los::begin(kEye, 1, 4.0);
    g_fake.fault = true;
    los::check(9, los::Part::Chest, {900, 200, 50});
    check(los::status().state == los::State::Failed, "an engine fault: LOS is off", "%s", los::status().why);
    g_fake.fault = false;
    los::begin(kEye, 1, 4.1);
    check(los::check(7, los::Part::Chest, {1000, 300, 50}) == los::Seen::Unknown, "and stays off");
    los::reset();
}

GK_TEST(85, "los: Cosmic Veils are seen out of, not into") {
    // A veil at x 600 facing +x: its outside is x > 600, its inside x < 600.
    const auto world_with = [](bool both) {
        scene();
        g_fake.boxes.clear();   // no wall: only the veil stands between
        g_fake.veils.push_back({600, -1000, 1000, 400, 1, both});
        los::attach(&fake_trace, &fake_entity, "fake");
    };
    const V3 outside{1000, 0, 100}, inside{200, 0, 100};
    world_with(false);
    target(7, {300, 0, 0});    // inside
    target(8, {900, 50, 0});   // outside
    los::begin(outside, 1, 1.0);
    check(los::ready(), "ready");
    check(los::status().veils == los::Veils::Unproven, "unproven before any veil is hit");
    check(los::check(7, los::Part::Chest, {300, 0, 40}) == los::Seen::Hidden, "from outside, a hero inside: hidden");
    check(los::status().veils == los::Veils::OneWay, "the trace back missed: one way, proven");
    check(los::check(8, los::Part::Chest, {900, 50, 40}) == los::Seen::Visible, "a hero outside with you: visible");
    los::begin(inside, 1, 2.0);
    check(los::check(8, los::Part::Chest, {900, 50, 40}) == los::Seen::Visible,
          "from inside, a hero outside: visible (out through the veil's back)");
    check(los::check(7, los::Part::Chest, {300, 0, 40}) == los::Seen::Visible, "both inside: visible");
    // Hero 7 steps out, past the veil.
    g_fake.boxes.clear();
    target(7, {800, -50, 0});
    los::begin(outside, 1, 3.0);
    check(los::check(7, los::Part::Chest, {800, -50, 40}) == los::Seen::Visible, "stepped out: visible again");
    // A shot's path is not sight: bullets pass veils.
    target(9, {300, 200, 0});
    check(los::segment(outside, {300, 200, 40}, 9) == los::Seen::Visible, "a shot's path passes the veil");
    float f = -1;
    check(los::fraction(outside, inside, f) && f == 1, "and so does a plain fraction");

    // One proof a command: hero 10 is outside behind a wall, so its proof
    // finds no veil; hero 7's must wait for the next command.
    world_with(false);
    target(7, {300, 0, 0});
    target(10, {800, 300, 0});
    g_fake.boxes.push_back({kWorldEnt, {880, 100, 0}, {900, 250, 400}});   // a wall before hero 10
    los::begin(outside, 1, 4.0);
    const int before = g_fake.veil_calls;
    check(los::check(10, los::Part::Chest, {800, 300, 40}) == los::Seen::Hidden, "behind a wall: hidden");
    check(g_fake.veil_calls == before + 1 && los::status().veils == los::Veils::Unproven,
          "the proof traced for veils, found none on that line: still unproven", "%d", g_fake.veil_calls - before);
    check(los::check(7, los::Part::Chest, {300, 0, 40}) == los::Seen::Hidden &&
              g_fake.veil_calls == before + 1, "a second proof waits for the next command");
    los::begin(outside, 1, 4.1);
    check(los::check(7, los::Part::Head, {300, 0, 60}) == los::Seen::Hidden && los::status().veils == los::Veils::OneWay,
          "next command: proven");

    // Veils that stop a trace both ways can't say who is inside: not counted.
    world_with(true);
    target(7, {300, 0, 0});
    los::begin(outside, 1, 5.0);
    check(los::check(7, los::Part::Chest, {300, 0, 40}) == los::Seen::Visible, "hit both ways: the veil doesn't count");
    check(los::status().veils == los::Veils::BothWays, "and that's recorded", "%s", los::veils_name(los::status().veils));
    los::begin(inside, 1, 6.0);
    target(8, {900, 50, 0});
    check(los::check(8, los::Part::Chest, {900, 50, 40}) == los::Seen::Visible, "from inside too");
    los::reset();
}

GK_TEST(85, "los: every enemy hero's sight, for ESP") {
    scene();
    auto w = std::make_unique<game::World>();
    w->in_match = true;
    w->local.valid = true;
    w->local.pawn = 1;
    const auto hero = [&](uint32_t handle, V3 at, bool enemy) {
        game::Hero& h = w->hero[w->heroes++];
        h.handle = handle;
        h.alive = true;
        h.enemy = enemy;
        h.origin = at;
        h.head = at + V3{0, 0, 75};
        h.chest = at + V3{0, 0, 55};
        h.pelvis = at + V3{0, 0, 38};
        target(handle, at);
    };
    hero(7, {1000, 300, 0}, true);
    hero(8, {1000, -300, 0}, true);
    hero(9, {1000, 600, 0}, false);
    // A hero behind a wall that stops below its head: the head is seen.
    g_fake.boxes.push_back({kWorldEnt, {900, 700, 0}, {920, 1100, 66}});   // in the ray's path: head clears it
    hero(10, {1000, 900, 0}, true);

    los::attach(&fake_trace, &fake_entity, "fake");
    los::begin(kEye, 1, 1.0);
    los::refresh(*w, 1.0);
    check(los::hero(7, 1.0) == los::Seen::Visible, "in the open: visible");
    check(los::hero(8, 1.0) == los::Seen::Hidden, "behind the wall: hidden (all three points)");
    check(los::hero(9, 1.0) == los::Seen::Unknown, "a teammate isn't traced: unknown, so ESP shows it");
    check(los::hero(10, 1.0) == los::Seen::Visible, "only the head over the cover: visible");
    check(los::hero(7, 1.5) == los::Seen::Unknown, "half a second later with no refresh: unknown, not stale");
    check(los::status().used > 0, "the published count says what the command spent", "%d", los::status().used);
    los::reset();
}
