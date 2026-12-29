#include "game/server.h"
#include "core/log.h"
#include "game/fields.h"
#include "game/layout.h"
#include "game/properties.h"
#include "game/schema.h"
#include "game/vdata.h"
#include "platform/probe.h"
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

namespace gk::game::server {
namespace {
namespace L = layout;
namespace F = fields::server;

Shapes g_shapes;
uintptr_t g_base = 0;                       // server.dll's base when the shapes were found
std::atomic<bool> g_ready{false};
std::atomic<float> g_window{-1};          // the rewind window from the loaded image's code
std::atomic<uintptr_t> g_system{0};         // the server's CGameEntitySystem*
std::atomic<const char*> g_status{"not looked for yet"};
uint32_t g_checked = 0;                     // the local pawn handle the table was checked with
Probe p_server{"Game", "Server"};

bool plausible(uintptr_t p) { return p >= 0x10000 && p < 0x7FFFFFFFFFFF; }

void say(const char* s) {
    if (g_status.exchange(s) != s) p_server.set("%s", s);
}

// A C string in the image that starts with `text` (after a NUL).
uintptr_t find_text(mem::Module m, const char* text) {
    std::vector<int> pattern{0};
    for (const char* c = text; *c; ++c) pattern.push_back((unsigned char)*c);
    const uintptr_t at = mem::scan(m, pattern);
    return at ? at + 1 : 0;
}

bool same(uint32_t server_handle, uint32_t client_handle, uint32_t serial_mask) {
    return same_handle(server_handle, client_handle, serial_mask);
}

// The serial mask every networked-handle encoder uses; 0 when there is none
// or two disagree.
uint32_t serial_mask(mem::Module m, const char** why) {
    uint32_t mask = 0;
    int seen = 0;
    for (uintptr_t from = m.base; from < m.base + m.size;) {
        const uintptr_t at = mem::find_in(from, m.base + m.size - from, L::kNetHandleEncoderSig);
        if (!at) break;
        const uint32_t here = mem::rv<uint32_t>(at + L::kNetHandleSerialMask);
        if (seen++ && here != mask) { *why = "the networked handle encoders disagree on the serial"; return 0; }
        mask = here;
        from = at + 1;
    }
    if (!seen) { *why = "no networked handle encoder found"; return 0; }
    if (!mask || (mask & (mask + 1))) { *why = "the networked handle's serial mask isn't a run of low bits"; return 0; }
    return mask;
}

// The rewind's window in seconds: its test's whole milliseconds (cvttss2si
// truncates, so the test passes below limit + 1 of them) over its scale.
float rewind_window(mem::Module m) {
    int found = 0;
    const uintptr_t at = mem::scan_unique(m, L::kRewindWindowSig, &found);
    if (!at) return -1;
    const uintptr_t scale_at = at + L::kRewindWindowScale + 4 + mem::rv<int32_t>(at + L::kRewindWindowScale);
    if (scale_at < m.base || scale_at + 4 > m.base + m.size || mem::is_code(m, scale_at)) return -1;
    const float scale = mem::rv<float>(scale_at);
    const int limit = mem::rv<int32_t>(at + L::kRewindWindowMs);
    if (!(scale > 0) || limit <= 0 || limit > 10000) return -1;
    return (float)limit / scale;
}

// Handle -> entity in the table at `sys`, by the server's identity layout.
uintptr_t lookup(uintptr_t sys, uint32_t h) {
    if (!sys || h == 0 || h == 0xFFFFFFFFu) return 0;
    const uint32_t index = h & 0x7FFF;
    const uintptr_t chunk = mem::rv<uintptr_t>(sys + L::kChunkTable + 8ull * (index >> 9));
    if (!plausible(chunk)) return 0;
    const uintptr_t id = chunk + (uintptr_t)(index & (L::kChunkSlots - 1)) * (uintptr_t)F::identity_size.get();
    if (!same(mem::rv<uint32_t>(id + (F::name_index - L::kIdentityHandleBeforeName)), h, g_shapes.serial_mask)) return 0;
    const uintptr_t e = mem::rv<uintptr_t>(id);
    return plausible(e) && plausible(mem::rv<uintptr_t>(e)) ? e : 0;
}

int disp32(uintptr_t at) { return mem::rv<int32_t>(at); }
int disp8(uintptr_t at) { return mem::rv<uint8_t>(at); }

// The pending-hit vector: the producer logs kMeleeLagcompText, then appends
// with lea rcx,[reg+vector]; call AddToTail (whose body grows by 0x40).
int find_pending(mem::Module m) {
    const uintptr_t text = find_text(m, L::kMeleeLagcompText);
    if (!text) return -1;
    uintptr_t refs[4];
    const int n = mem::lea_refs(m, text, refs, 4);
    for (int i = 0; i < n && i < 4; ++i) {
        uintptr_t from = refs[i];
        const uintptr_t end = refs[i] + L::kPendingSearch;
        while (from < end) {
            const uintptr_t at = mem::find_in(from, end - from, L::kPendingAppend);
            if (!at) break;
            from = at + 1;
            const uint8_t modrm = mem::rv<uint8_t>(at + 2);
            // lea rcx,[reg+disp32]: mod 10, reg 001 (rcx), no SIB.
            if ((modrm >> 6) != 2 || ((modrm >> 3) & 7) != 1 || (modrm & 7) == 4) continue;
            const uintptr_t callee = mem::rip(at + 7, 1, 5);
            if (!callee || !mem::find_in(callee, 0x80, L::kPendingStride)) continue;
            const int off = disp32(at + 3);
            return off > 0 && off < 0x100000 ? off : -1;
        }
    }
    return -1;
}
} // namespace

Shapes find(mem::Module m) {
    Shapes s;
    if (!m) { s.why = "no image"; return s; }
    const uintptr_t es = mem::scan(m, L::kEntitySystemSig);
    s.entities = es ? mem::rip(es, 3, 7) : 0;
    if (!s.entities) { s.why = "the entity system signature found nothing"; return s; }

    int found = 0;
    const uintptr_t clock = mem::scan_unique(m, L::kServerClockSig, &found);
    if (!clock) { s.why = found ? "the clock signature matches more than once" : "the clock signature found nothing"; return s; }
    s.rules = mem::rip(clock, 3, 7);
    s.globals = mem::rip(clock + L::kClockGlobals, 3, 7);
    const uintptr_t now_load = clock + L::kClockNowJump + 2 + (int8_t)mem::rv<uint8_t>(clock + L::kClockNowJump + 1);
    if (mem::find_in(now_load, 5, L::kClockNowLoad) != now_load) { s.why = "the clock's current-time load moved"; return s; }
    s.now = disp8(now_load + 4);
    const uintptr_t mul = mem::find_in(clock, L::kClockBody, L::kClockInterval);
    if (!mul) { s.why = "the clock's tick interval load is gone"; return s; }
    s.interval = disp8(mul + 4);

    const uintptr_t timeout = mem::scan_unique(m, L::kMeleeTimeoutSig, &found);
    if (!timeout) { s.why = found ? "the melee timeout test matches more than once" : "the melee timeout test found nothing"; return s; }
    s.timeout_state = disp32(timeout + L::kTimeoutState);
    s.timeout = disp32(timeout + L::kTimeoutField);
    if (s.timeout < 0 || s.timeout >= 0x1000) { s.why = "the melee timeout field isn't in AttackData_t"; s.timeout = -1; return s; }

    s.pending = find_pending(m);
    if (s.pending < 0) { s.why = "the pending-hit vector wasn't found"; return s; }

    // Optional: without it the melee's facing falls back to the eye angles.
    if (const uintptr_t view = mem::scan_unique(m, L::kMeleeViewSig, &found)) {
        const int d = disp32(view + L::kMeleeViewField);
        if (d >= 0x100 && d < 0x10000) s.melee_view = d;
    }
    // Optional: without it a cast aimed at the ground has no known point.
    if (const uintptr_t info = mem::scan_unique(m, L::kCastInfoSig, &found)) {
        const uintptr_t point = mem::scan_unique(m, L::kCastPointSig, &found);
        const int base = disp32(info + L::kCastInfoField);
        const int inner = point ? mem::rv<uint8_t>(point + L::kCastPointField) : -1;
        if (point && mem::rv<uint8_t>(point + L::kCastPointField + 3) == inner + 8 && base >= 0x100 &&
            base < 0x10000 && inner >= 0)
            s.cast_point = base + inner;
    }

    s.serial_mask = serial_mask(m, &s.why);
    s.rewind_window = rewind_window(m);
    return s;
}

void refresh(uint32_t local_pawn) {
    const mem::Module m = mem::module(F::kModule);
    if (!m) {
        if (g_base) GK_INFO("[server] server.dll is gone");
        g_ready.store(false);
        g_base = 0;
        g_system.store(0);
        g_window.store(-1);
        say("no server in this process (the match runs elsewhere)");
        return;
    }
    if (m.base != g_base) {
        g_ready.store(false);
        g_checked = 0;
        g_base = m.base;
        g_shapes = find(m);
        g_window.store(g_shapes.rewind_window);
        if (g_shapes.ok())
            GK_INFO("[server] server.dll at %p: entities +0x%llX, clock now +0x%X tick +0x%X, timeout +0x%X, pending +0x%X, "
                    "handle serial 0x%X",
                    (void*)m.base, (unsigned long long)(g_shapes.entities - m.base), g_shapes.now, g_shapes.interval,
                    g_shapes.timeout, g_shapes.pending, g_shapes.serial_mask);
        else
            GK_ERROR("[server] server.dll: %s", g_shapes.why);
    }
    if (!g_shapes.ok()) { g_ready.store(false); return say(g_shapes.why); }

    const schema::Status st = schema::resolve_module(F::kModule);
    if (st == schema::Status::NotYet) { g_ready.store(false); return say("waiting for the server's schema"); }
    if (st == schema::Status::Unavailable) { g_ready.store(false); return say("the server's schema can't be walked"); }
    const schema::Offset* const need[] = {&F::identity_size,      &F::name_index,        &F::subclass,
                                          &F::rules_paused_ticks, &F::rules_pause_start, &F::rules_paused,
                                          &F::state_start};
    for (const schema::Offset* o : need)
        if (!o->usable()) { g_ready.store(false); return say("a server field is gone from its schema"); }
    if (g_shapes.timeout_state != F::state_start.get()) {
        g_ready.store(false);
        return say("the melee timeout test reads another field than m_flStateStartTime");
    }

    uintptr_t sys = mem::rv<uintptr_t>(g_shapes.entities);
    if (!plausible(sys)) sys = 0;
    if (g_system.exchange(sys) != sys) g_checked = 0;
    if (!sys) { g_ready.store(false); return say("the server has no world"); }
    if (!local_pawn) { g_ready.store(false); return say("waiting for your pawn to check the server's entities"); }
    if (g_checked != local_pawn) {
        // The server's identity at our index must carry our handle.
        if (!lookup(sys, local_pawn)) {
            // What the server holds at our index instead, once per pawn.
            static uint32_t told = 0;
            if (told != local_pawn) {
                told = local_pawn;
                const uint32_t index = local_pawn & 0x7FFF;
                const uintptr_t chunk = mem::rv<uintptr_t>(sys + L::kChunkTable + 8ull * (index >> 9));
                const uint32_t there =
                    plausible(chunk)
                        ? mem::rv<uint32_t>(chunk + (uintptr_t)(index & (L::kChunkSlots - 1)) * (uintptr_t)F::identity_size.get() +
                                            (F::name_index - L::kIdentityHandleBeforeName))
                        : 0;
                GK_WARN("[server] the server's entity %u holds handle %08X, the client's pawn is %08X%s", index, there,
                        local_pawn, plausible(chunk) ? "" : " (no chunk there)");
            }
            g_ready.store(false);
            return say("the server's entities don't match the client's");
        }
        g_checked = local_pawn;
        GK_INFO("[server] entity table checked against the local pawn (handle 0x%X)", local_pawn);
    }
    g_ready.store(true);
    say("ready");
}

bool ready() { return g_ready.load(std::memory_order_acquire); }
float rewind_window() { return g_window.load(std::memory_order_relaxed); }
const char* status() { return g_status.load(); }
const Shapes& shapes() { return g_shapes; }

uintptr_t from_handle(uint32_t h) {
    return ready() ? lookup(g_system.load(std::memory_order_acquire), h) : 0;
}

bool lift_targets(uint32_t ability, uint32_t victim) {
    const uintptr_t e = from_handle(ability);
    if (!e || !victim || !F::lift_crash.usable() || !F::lift_targets.usable() ||
        !mem::rtti_is(e, "CCitadel_Ability_PsychicLift")) return false;
    // Cast start stores a single handle after the crash vector. The lift list
    // itself is populated only when the delay ends. Reject a changed layout.
    const int pick = F::lift_crash.get() + sizeof(V3);
    if (F::lift_targets.get() - pick != 8) return false;
    return same_handle(mem::rv<uint32_t>(e + pick), victim, shapes().serial_mask);
}

bool projectile_targets(uint32_t projectile, uint32_t victim) {
    const uintptr_t e = from_handle(projectile);
    if (!e || !victim) return false;
    const auto* field = mem::rtti_is(e, "CCitadelTrackedProjectile") ? &F::tracking_target :
                        mem::rtti_is(e, "CCitadelConfigurableTrackedProjectile") ? &F::configurable_target : nullptr;
    return field && field->usable() && same_handle(mem::rv<uint32_t>(e + field->get()), victim, shapes().serial_mask);
}

int gaze_holds(uint32_t ability, uint32_t victim) {
    const uintptr_t e = from_handle(ability);
    if (!e || !victim || !F::gaze_targets.usable() || !mem::rtti_is(e, "CCitadel_Ability_Familiar_Ability01"))
        return -1;
    // A network vector of handles: the count, then the allocation at +8.
    const uintptr_t vec = e + F::gaze_targets;
    const int count = mem::rv<int>(vec);
    if (count == 0) return 0;
    const uintptr_t data = mem::rv<uintptr_t>(vec + 8);
    uint32_t all[32];
    if (count < 0 || count > 32 || !plausible(data) || !mem::read(data, all, count * sizeof(uint32_t))) return -1;
    for (int i = 0; i < count; ++i)
        if (same_handle(all[i], victim, shapes().serial_mask)) return 1;
    return 0;
}

bool fencer(uint32_t ability, uint32_t victim, Fencer& out) {
    out = {};
    const uintptr_t e = from_handle(ability);
    if (!e) return false;
    uint8_t state = 0;
    float start = 0;
    if (mem::rtti_is(e, "CCitadel_Ability_Fencer_Riposte")) {
        uint32_t target = 0;
        if (!F::riposte_state.usable() || !F::riposte_start.usable() || !F::riposte_target.usable() ||
            !F::riposte_success.usable() || !mem::read(e + F::riposte_state, &state, sizeof state) ||
            !mem::read(e + F::riposte_start, &start, sizeof start) ||
            !mem::read(e + F::riposte_target, &target, sizeof target) ||
            !mem::read(e + F::riposte_success, &out.success, sizeof out.success))
            return false;
        out.targets = victim && target != UINT32_MAX && same_handle(target, victim, shapes().serial_mask);
    } else if (mem::rtti_is(e, "CAbility_Fencer_Lunge")) {
        if (!F::lunge_state.usable() || !F::lunge_start.usable() ||
            !mem::read(e + F::lunge_state, &state, sizeof state) || !mem::read(e + F::lunge_start, &start, sizeof start))
            return false;
    } else if (mem::rtti_is(e, "CAbility_Fencer_Ultimate")) {
        // EFencerUltState_t: its low byte holds every value (0 to 5).
        if (!F::ult_state.usable() || !F::ult_start.usable() ||
            !mem::read(e + F::ult_state, &state, sizeof state) || !mem::read(e + F::ult_start, &start, sizeof start))
            return false;
    } else {
        return false;
    }
    if (!std::isfinite(start) || !std::isfinite(out.success)) return false;
    out.state = state;
    out.start = start;
    return true;
}

bool cast_point(uint32_t ability, V3& out) {
    const uintptr_t e = from_handle(ability);
    if (!e || shapes().cast_point < 0) return false;
    V3 p{};
    if (!mem::read(e + shapes().cast_point, &p, sizeof p) || !std::isfinite(p.x) || !std::isfinite(p.y) ||
        !std::isfinite(p.z))
        return false;
    // The engine's unset point is FLT_MAX in all three; a cleared one is 0.
    constexpr float unset = 3.402823466e+38f;
    if ((p.x == 0 && p.y == 0 && p.z == 0) || (p.x == unset && p.y == unset && p.z == unset)) return false;
    out = p;
    return true;
}

const char* class_name(uintptr_t e) { return e ? mem::rtti_name(e) : nullptr; }

uint32_t held_ability(uint32_t pawn, uint32_t slot, uint32_t token) {
    const auto hero = from_handle(pawn);
    if (!hero || !token || !F::owner.usable() || !F::subclass.usable() ||
        !mem::rtti_is(hero, "CCitadelPlayerPawn")) return 0;
    auto matches = [&](uint32_t handle) {
        const auto e = from_handle(handle);
        return e && mem::rv<uint32_t>(e + F::subclass) == token &&
               same_handle(mem::rv<uint32_t>(e + F::owner), pawn, shapes().serial_mask);
    };
    if (slot) return matches(slot) ? slot : 0;
    if (!F::ability_component.usable() || !F::abilities.usable()) return 0;
    const auto vec = hero + F::ability_component + F::abilities;
    const int count = mem::rv<int>(vec);
    const auto data = mem::rv<uintptr_t>(vec + 8);
    uint32_t all[64], found = 0;
    if (count <= 0 || count > 64 || !plausible(data) || !mem::read(data, all, count * sizeof(uint32_t))) return 0;
    for (int i = 0; i < count; ++i) {
        const auto candidate = network_handle(all[i], shapes().serial_mask);
        if (!candidate || !matches(candidate)) continue;
        if (found) return 0;
        found = candidate;
    }
    return found;
}

int item_ready(uint32_t pawn, uint32_t token) {
    namespace C = F::cast;
    if (!ready() || !C::cooldown_end.usable() || !C::stopped_cooldown.usable()) return -1;
    const uintptr_t e = from_handle(held_ability(pawn, 0, token));
    if (!e) return -1;
    float end = 0, stopped = 0;
    if (!mem::read(e + C::cooldown_end, &end, sizeof end) || !mem::read(e + C::stopped_cooldown, &stopped, sizeof stopped))
        return -1;
    const float t = time();
    if (!std::isfinite(t) || !std::isfinite(end) || !std::isfinite(stopped)) return -1;
    // The item's own test (its cooldown-ready virtual): nothing paused, and
    // its cooldown's end reached on the server's ability clock.
    return stopped <= 0 && t >= end ? 1 : 0;
}

bool combustion(uint32_t ability, uint32_t token, float& start, float& end) {
    const auto e = from_handle(ability);
    return e && token && F::subclass.usable() && F::fire_start.usable() && F::fire_end.usable() &&
           F::scaled_time.usable() && mem::rtti_is(e, "CCitadel_Ability_FireBomb") &&
           mem::rv<uint32_t>(e + F::subclass) == token &&
           mem::read(e + F::fire_start, &start, sizeof start) &&
           mem::read(e + F::fire_end + F::scaled_time, &end, sizeof end);
}

bool daggers(uint32_t ability, uint32_t token, Explosions& out) {
    out = {};
    const auto e = from_handle(ability);
    if (!e || !token || !F::subclass.usable() || !F::dagger_times.usable() || !F::dagger_points.usable() ||
        !mem::rtti_is(e, "CCitadel_Ability_Unicorn_LuminousStrike") ||
        mem::rv<uint32_t>(e + F::subclass) != token) return false;
    const auto times = e + F::dagger_times, points = e + F::dagger_points;
    const int n = mem::rv<int>(times);
    if (n <= 0 || n > Explosions::kMax || mem::rv<int>(points) != n) return false;
    const auto a = mem::rv<uintptr_t>(times + 8), b = mem::rv<uintptr_t>(points + 8);
    if (!plausible(a) || !plausible(b) || !mem::read(a, out.time, n * sizeof(float)) ||
        !mem::read(b, out.point, n * sizeof(V3)) || mem::rv<int>(times) != n || mem::rv<int>(points) != n ||
        mem::rv<uintptr_t>(times + 8) != a || mem::rv<uintptr_t>(points + 8) != b) return false;
    out.count = n;
    return true;
}

uintptr_t vdata(uintptr_t e) {
    if (!e || !F::subclass.usable()) return 0;
    const uintptr_t vd = mem::rv<uintptr_t>(e + L::vdata_after_subclass(F::subclass));
    if (!plausible(vd)) return 0;
    const char* cls = mem::rtti_name(vd);
    return cls && std::strstr(cls, "VData") ? vd : 0;
}

bool property(uintptr_t vd, const char* name, float& out) {
    if (!vd || !name || !F::property_map.usable() || !F::property_value.usable()) return false;
    const uintptr_t prop = vdata::find(vd, F::property_map, F::property_size, name);
    const uintptr_t text = prop ? mem::rv<uintptr_t>(prop + F::property_value) : 0;
    if (!plausible(text)) return false;
    char buf[32]{};
    if (!mem::read(text, buf, sizeof buf - 1) || !std::memchr(buf, 0, sizeof buf - 1)) return false;
    return properties::parse(buf, out);
}

bool origin(uintptr_t e, V3& out) {
    if (!e || !F::body.usable() || !F::body_node.usable() || !F::abs_origin.usable()) return false;
    const uintptr_t body = mem::rv<uintptr_t>(e + F::body);
    const uintptr_t node = plausible(body) ? mem::rv<uintptr_t>(body + F::body_node) : 0;
    if (!plausible(node)) return false;
    const V3 v = mem::rv<V3>(node + F::abs_origin);
    if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) return false;
    out = v;
    return true;
}

float time() {
    if (!ready()) return NAN;
    const uintptr_t globals = mem::rv<uintptr_t>(g_shapes.globals);
    if (!plausible(globals)) return NAN;
    const float now = mem::rv<float>(globals + g_shapes.now);
    const float tick = mem::rv<float>(globals + g_shapes.interval);
    if (!std::isfinite(now) || !(tick > 0 && tick < 1)) return NAN;
    const uintptr_t rules = mem::rv<uintptr_t>(g_shapes.rules);
    if (!plausible(rules)) return now;
    const int total = mem::rv<int32_t>(rules + F::rules_paused_ticks);
    if (mem::rv<uint8_t>(rules + F::rules_paused)) {
        const int start = mem::rv<int32_t>(rules + F::rules_pause_start);
        if (start > 0 && now >= start * tick) return (float)(start - total) * tick;
    }
    return now - (float)total * tick;
}

int tick() {
    if (!ready()) return -1;
    const uintptr_t globals = mem::rv<uintptr_t>(g_shapes.globals);
    if (!plausible(globals)) return -1;
    const float now = mem::rv<float>(globals + g_shapes.now);
    const float interval = mem::rv<float>(globals + g_shapes.interval);
    if (!std::isfinite(now) || !(interval > 0 && interval < 1)) return -1;
    return (int)std::lround(now / interval);
}

float interval() {
    if (!ready()) return 0;
    const uintptr_t globals = mem::rv<uintptr_t>(g_shapes.globals);
    const float tick = plausible(globals) ? mem::rv<float>(globals + g_shapes.interval) : 0;
    return tick > 0 && tick < 1 ? tick : 0;
}

} // namespace gk::game::server
