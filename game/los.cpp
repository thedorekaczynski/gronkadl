#include "game/los.h"
#include "game/world.h"
#include <windows.h>
#include <atomic>
#include <cmath>

namespace gk::game::los {

namespace {

// ---- shared (lock) ----
SRWLOCK g_lock = SRWLOCK_INIT;
Status g_status;   // published copy
struct HeroSight { uint32_t handle = 0; Seen seen = Seen::Unknown; double at = 0; };
HeroSight g_table[kMaxHeroes];
int g_table_n = 0;

struct Locked {
    explicit Locked(bool write) : w(write) { w ? AcquireSRWLockExclusive(&g_lock) : AcquireSRWLockShared(&g_lock); }
    ~Locked() { w ? ReleaseSRWLockExclusive(&g_lock) : ReleaseSRWLockShared(&g_lock); }
    bool w;
};

// ---- the engine (set on attach) ----
std::atomic<TraceFn> g_trace{nullptr};
std::atomic<EntityFn> g_entity{nullptr};
std::atomic<State> g_state{State::Off};

// ---- game thread only ----
DWORD g_thread = 0;
Status g_mine;          // the game thread's working copy, published at the end of refresh()
V3 g_eye{};
uintptr_t g_self = 0;
double g_now = 0;
int g_left = 0;         // budget left this command
bool g_began = false;
// Self-test progress.
int g_tries = 0, g_nonsense = 0;

struct Entry { uint32_t handle = 0; uint8_t part = 0; Seen seen = Seen::Unknown; double at = -1; V3 eye{}, point{}; };
constexpr int kSlots = 1024;
Entry g_cache[kSlots];

HeroSight g_heroes[kMaxHeroes];   // the game thread's table, by handle
int g_heroes_n = 0;
int g_rotate = 0;

void publish() {
    Locked l(true);
    g_status = g_mine;
    g_status.state = g_state.load();
    for (int i = 0; i < g_heroes_n; ++i) g_table[i] = g_heroes[i];
    g_table_n = g_heroes_n;
}

void set_state(State s, const char* why) {
    g_state = s;
    Locked l(true);
    g_status.state = s;
    g_status.why = why;
    g_mine.why = why;
}

bool on_game_thread() {
    if (GetCurrentThreadId() == g_thread) return true;
    ++g_mine.wrong_thread;
    return false;
}

float dist(V3 a, V3 b) { return length(a - b); }

// One trace through the attached engine, counted.
trace::Hit run_from(V3 from, V3 to, Layer layer = Layer::Solid) {
    const TraceFn t = g_trace.load();
    if (!t) return {};
    --g_left;
    ++g_mine.traces;
    ++g_mine.used;
    trace::Hit h = t(from, to, g_self, layer);
    if (h.faulted) detach("the engine's trace faulted: LOS is off until the DLL is reloaded");
    return h;
}

trace::Hit run(V3 to) { return run_from(g_eye, to); }

bool sane(const trace::Hit& h) { return h.ran && !h.faulted && h.fraction >= 0 && h.fraction <= 1; }

bool g_proved = false;   // a veil proof ran this command

void set_veils(Veils v) {
    g_mine.veils = v;
    Locked l(true);   // published now: it holds for the session
    g_status.veils = v;
}

Seen seen_by(const trace::Hit& h, uintptr_t who) {
    switch (trace::judge(h, who)) {
    case trace::Verdict::Clear: ++g_mine.clear; return Seen::Visible;
    case trace::Verdict::Blocked: ++g_mine.blocked; return Seen::Hidden;
    default: ++g_mine.bad; return Seen::Unknown;
    }
}

// A sight trace stopped short while the veils' sides are unproven (los.h,
// Veils): what stopped it can be a veil seen from inside. At most one proof
// a command: the line traced for veils alone, then back from the far end.
// A veil hit only one way proves one way, and the answer stands (Hidden);
// at the same spot both ways, veils stop counting and the line is traced
// again without them.
Seen prove_veils(V3 to, uintptr_t who) {
    if (g_proved || g_left < 2) return Seen::Hidden;   // as one way says, until proven
    g_proved = true;
    const trace::Hit there = run_from(g_eye, to, Layer::Veils);
    if (!sane(there) || there.fraction >= 1) return Seen::Hidden;   // no veil on the line: a wall
    const trace::Hit back = run_from(to, g_eye, Layer::Veils);
    if (!sane(back)) return Seen::Hidden;
    if (back.fraction >= 1) {
        set_veils(Veils::OneWay);
        return Seen::Hidden;
    }
    if (std::fabs(there.fraction + back.fraction - 1) * dist(g_eye, to) > 2) return Seen::Hidden;   // another veil back
    set_veils(Veils::BothWays);
    if (g_left <= 0) return Seen::Unknown;
    return seen_by(run_from(g_eye, to, Layer::Solid), who);
}

// The self-test: up must be clear, down must stop at the floor.
void self_test() {
    if (g_left < 2 || !g_self) return;
    ++g_tries;
    const trace::Hit up = run(g_eye + V3{0, 0, 8});
    const trace::Hit down = run(g_eye + V3{0, 0, -4000});
    g_mine.up = {up.ran, up.start_solid, up.fraction};
    g_mine.down = {down.ran, down.start_solid, down.fraction};
    g_mine.tries = g_tries;
    {
        Locked l(true);   // published now: the self-test may never reach a refresh
        g_status.up = g_mine.up;
        g_status.down = g_mine.down;
        g_status.tries = g_tries;
    }
    if (g_state.load() != State::Checking) return;   // a fault detached it
    const auto sane = [](const trace::Hit& h) { return std::isfinite(h.fraction) && h.fraction >= 0 && h.fraction <= 1; };
    if ((up.ran && !sane(up)) || (down.ran && !sane(down))) {
        if (++g_nonsense >= 3) detach("the trace's results don't make sense (fraction out of range): its layout moved");
        return;
    }
    const bool up_ok = up.ran && !up.start_solid && up.fraction >= .999f;
    const bool down_ok = down.ran && !down.start_solid && down.fraction > 0 && down.fraction < .999f;
    if (up_ok && down_ok) {
        set_state(State::Ready, "ready: self-test passed");
        return;
    }
    // Inconclusive (under a ceiling, over a drop, in a wall): try again.
    if (g_tries % 64 == 0) {
        Locked l(true);
        g_status.why = !up.ran || !down.ran ? "checking: the trace isn't answering (loading?)"
                                            : "checking: the self-test is inconclusive here (under a ceiling or over a drop?)";
    }
}

} // namespace

const char* veils_name(Veils v) {
    switch (v) {
    case Veils::OneWay: return "one way (proven)";
    case Veils::BothWays: return "hit both ways: not counted";
    default: return "one way, not proven yet";
    }
}

const char* state_name(State s) {
    switch (s) {
    case State::Checking: return "checking";
    case State::Ready: return "ready";
    case State::Failed: return "failed";
    default: return "off";
    }
}

void attach(TraceFn t, EntityFn e, const char* proof) {
    reset();
    g_trace = t;
    g_entity = e;
    g_mine.proof = proof;
    {
        Locked l(true);
        g_status.proof = proof;
    }
    set_state(State::Checking, "checking: waiting for a match to self-test in");
}

void detach(const char* why) {
    g_trace = nullptr;
    set_state(State::Failed, why);
}

void reset() {
    g_trace = nullptr;
    g_entity = nullptr;
    g_state = State::Off;
    g_thread = 0;
    g_mine = {};
    g_left = 0;
    g_began = false;
    g_tries = g_nonsense = 0;
    for (Entry& e : g_cache) e = {};
    g_heroes_n = 0;
    g_rotate = 0;
    Locked l(true);
    g_status = {};
    g_table_n = 0;
}

void begin(V3 eye, uint32_t self, double now) {
    g_thread = GetCurrentThreadId();   // the game's thread: whoever calls begin() is it
    g_eye = eye;
    g_now = now;
    g_left = kBudget;
    g_began = true;
    g_proved = false;
    const EntityFn ent = g_entity.load();
    g_self = ent && self ? ent(self) : 0;
    g_mine.used = 0;
    if (g_state.load() == State::Checking) self_test();
}

Seen check(uint32_t target, Part part, V3 point) {
    if (g_state.load() != State::Ready || !g_began || !on_game_thread() || !target || !g_self) return Seen::Unknown;
    Entry& e = g_cache[((target & 0x7FFF) * kParts + (int)part) % kSlots];
    const bool same = e.handle == target && e.part == (uint8_t)part;
    const double age = g_now - e.at;
    if (same && age >= 0 && age <= kFresh && dist(e.eye, g_eye) <= kMoved && dist(e.point, point) <= kMoved) {
        ++g_mine.cached;
        return e.seen;
    }
    if (g_left <= 0) {
        ++g_mine.over_budget;
        return same && age >= 0 && age <= kStale ? e.seen : Seen::Unknown;
    }
    const EntityFn ent = g_entity.load();
    const uintptr_t who = ent ? ent(target) : 0;
    if (!who) return Seen::Unknown;
    // Cosmic Veils count unless they were found to block both ways.
    const bool veils = g_mine.veils != Veils::BothWays;
    const trace::Hit h = run_from(g_eye, point, veils ? Layer::Sight : Layer::Solid);
    if (h.ran) g_mine.last_fraction = h.fraction;
    Seen s = seen_by(h, who);
    if (s == Seen::Hidden && veils && g_mine.veils == Veils::Unproven) s = prove_veils(point, who);
    e = {target, (uint8_t)part, s, g_now, g_eye, point};
    return s;
}

void refresh(const World& w, double now) {
    if (!g_began || !on_game_thread()) return;
    if (g_state.load() == State::Ready) {
        // Keep what's still there; add what's new.
        HeroSight next[kMaxHeroes];
        int n = 0;
        for (int k = 0; k < w.heroes && n < kMaxHeroes; ++k) {
            const Hero& h = w.hero[k];
            if (!h.alive || h.dormant || !h.enemy || h.handle == w.local.pawn) continue;
            HeroSight s{h.handle};
            for (int i = 0; i < g_heroes_n; ++i)
                if (g_heroes[i].handle == h.handle) { s = g_heroes[i]; break; }
            next[n++] = s;
        }
        // Spend what's left, starting somewhere new each command so a full
        // budget doesn't always starve the same hero.
        for (int j = 0; j < n && g_left > 0; ++j) {
            HeroSight& s = next[(j + g_rotate) % n];
            const Hero* h = nullptr;
            for (int k = 0; k < w.heroes; ++k)
                if (w.hero[k].handle == s.handle) { h = &w.hero[k]; break; }
            if (!h) continue;
            const V3 points[3] = {h->head, h->chest, h->pelvis};
            int hidden = 0;
            Seen best = Seen::Unknown;
            for (int p = 0; p < 3; ++p) {
                const Seen v = check(h->handle, (Part)p, points[p]);
                if (v == Seen::Visible) { best = Seen::Visible; break; }
                if (v == Seen::Hidden) ++hidden;
            }
            // Hidden only when every point is: one unknown point could be the visible one.
            if (best != Seen::Visible && hidden == 3) best = Seen::Hidden;
            if (best != Seen::Unknown) { s.seen = best; s.at = now; }
        }
        g_rotate = n ? (g_rotate + 1) % n : 0;
        for (int i = 0; i < n; ++i) g_heroes[i] = next[i];
        g_heroes_n = n;
    }
    g_began = false;   // after the checks above, which need this command's eye
    publish();
}

namespace {
bool fraction_of(V3 from, V3 to, float& out, int reserve, Layer layer) {
    out = -1;
    if (!ready() || !g_began || !on_game_thread() || !g_self || g_left <= reserve || reserve < 0 ||
        !std::isfinite(length(from)) || !std::isfinite(length(to))) return false;
    const trace::Hit h = run_from(from, to, layer);
    if (!h.ran || h.faulted || h.start_solid || !(h.fraction >= 0 && h.fraction <= 1)) return false;
    out = h.fraction;
    return true;
}
} // namespace

bool fraction(V3 from, V3 to, float& out, int reserve) { return fraction_of(from, to, out, reserve, Layer::Solid); }
bool world(V3 from, V3 to, float& out, int reserve) { return fraction_of(from, to, out, reserve, Layer::World); }

Seen segment(V3 from, V3 to, uint32_t target, float within) {
    if (g_state.load() != State::Ready || !g_began || !on_game_thread() || g_left <= 0 || !g_self || !target)
        return Seen::Unknown;
    const EntityFn ent = g_entity.load();
    const uintptr_t pawn = ent ? ent(target) : 0;
    if (!pawn) return Seen::Unknown;
    const trace::Hit h = run_from(from, to);
    if (!h.ran || !(h.fraction >= 0 && h.fraction <= 1)) return Seen::Unknown;
    if (h.start_solid) return Seen::Hidden;
    if (h.fraction == 1) return Seen::Visible;
    if (h.entity != pawn) return Seen::Hidden;
    if (within < 0) return Seen::Visible;
    const V3 at = from + (to - from) * h.fraction;
    return distance(at, to) <= within ? Seen::Visible : Seen::Unknown;
}

Probe probe(V3 dir, float range) {
    Probe p;
    if (g_state.load() != State::Ready || !on_game_thread() || g_left <= 0) return p;
    const trace::Hit h = run(g_eye + dir * range);
    if (!h.ran || h.start_solid || !(h.fraction >= 0 && h.fraction <= 1)) return p;
    p.ran = true;
    p.distance = h.fraction * range;
    p.entity = h.entity;
    return p;
}

Status status() {
    Locked l(false);
    return g_status;
}

bool ready() { return g_state.load() == State::Ready; }

Seen hero(uint32_t handle, double now) {
    if (g_state.load() != State::Ready) return Seen::Unknown;
    Locked l(false);
    for (int i = 0; i < g_table_n; ++i) {
        if (g_table[i].handle != handle) continue;
        const double age = now - g_table[i].at;
        return age >= 0 && age <= kStale ? g_table[i].seen : Seen::Unknown;
    }
    return Seen::Unknown;
}

} // namespace gk::game::los
