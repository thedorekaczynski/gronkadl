#include "game/minimap.h"
#include "core/clock.h"
#include "core/log.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/layout.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>

namespace gk::game::minimap {
namespace {
namespace L = layout;
namespace f = fields;

std::atomic<double> g_wanted{-1e9};
// Found on the worker, read by the update on the game's main thread.
std::atomic<uint32_t> g_team[L::kMinimapTeamsMax]{};
std::atomic<int> g_teams{0};
// The worker's own.
uint32_t g_proxy = 0;
Bounds g_bounds;
double g_next = 0;

void say(char (&to)[192], const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vsnprintf(to, sizeof to, fmt, a);
    va_end(a);
}

int32_t i32(const std::vector<uint8_t>& b, size_t at) {
    int32_t v;
    std::memcpy(&v, &b[at], 4);
    return v;
}

bool reads_at(const std::vector<uint8_t>& b, int disp) { return mem::reads_disp(b.data(), b.size(), disp); }

bool body(mem::Module m, uintptr_t fn, std::vector<uint8_t>& out) {
    const size_t n = mem::function_size(m, fn);
    if (!n || n > L::kMinimapBodyMax) return false;
    out.resize(n);
    return mem::read(fn, out.data(), n);
}

bool is(uintptr_t e, const char* cls) {
    const char* name = ents::class_name(e);
    return name && std::strcmp(name, cls) == 0;
}

// The records found last time are all still teams (and the proxy still the proxy).
bool still_there() {
    const int n = g_teams.load();
    if (!n || !g_proxy) return false;
    for (int i = 0; i < n; ++i) {
        const uintptr_t e = ents::from_handle(g_team[i].load());
        if (!e || !is(e, "C_CitadelTeam")) return false;
    }
    const uintptr_t proxy = ents::from_handle(g_proxy);
    return proxy && is(proxy, "C_CitadelGameRulesProxy");
}

void find() {
    uint32_t found[L::kMinimapTeamsMax]{};
    int n = 0;
    uint32_t proxy = 0;
    ents::each([&](uintptr_t e, int) {
        const char* name = ents::class_name(e);
        if (!name) return true;
        if (!std::strcmp(name, "C_CitadelTeam") && n < L::kMinimapTeamsMax) {
            if (const uint32_t h = ents::handle_of(e)) found[n++] = h;
        } else if (!std::strcmp(name, "C_CitadelGameRulesProxy") && !proxy) {
            proxy = ents::handle_of(e);
        }
        return true;
    });
    g_teams.store(0);
    for (int i = 0; i < n; ++i) g_team[i].store(found[i]);
    g_teams.store(n);
    if (proxy != g_proxy) GK_INFO("[minimap] %d team records, game rules %s", n, proxy ? "found" : "not found");
    g_proxy = proxy;
}

void read_bounds() {
    g_bounds = {};
    const uintptr_t proxy = g_proxy ? ents::from_handle(g_proxy) : 0;
    if (!proxy || !f::rules::of_proxy.usable() || !f::rules::minimap_mins.usable() || !f::rules::minimap_maxs.usable())
        return;
    const uintptr_t rules = mem::rv<uintptr_t>(proxy + f::rules::of_proxy);
    if (rules < 0x10000) return;
    V3 mn{}, mx{};
    if (!mem::read(rules + f::rules::minimap_mins, &mn, sizeof mn) || !mem::read(rules + f::rules::minimap_maxs, &mx, sizeof mx))
        return;
    Bounds b{mn.x, mn.y, mx.x, mx.y, true};
    if (plausible(b)) g_bounds = b;
}

// A list's count and storage, read twice and the same both times.
bool list_of(uintptr_t list, int& count, uintptr_t& data) {
    int again = -1;
    uintptr_t data_again = 0;
    return mem::read(list + L::kNetVectorCount, &count, sizeof count) &&
           mem::read(list + L::kNetVectorData, &data, sizeof data) &&
           mem::read(list + L::kNetVectorCount, &again, sizeof again) &&
           mem::read(list + L::kNetVectorData, &data_again, sizeof data_again) && count == again && data == data_again &&
           count >= 0 && count <= L::kMinimapRowsMax && (count == 0 || data >= 0x10000);
}

// The row is still the same entity in the same storage.
bool same(uintptr_t row, uintptr_t list, uintptr_t data, int index, int cls) {
    int count = 0;
    uintptr_t now_data = 0;
    if (!list_of(list, count, now_data) || now_data != data) return false;
    const int stride = f::fow::size;
    if (row < data || row + stride > data + (uintptr_t)count * stride) return false;
    int i = -1, c = -1;
    return mem::read(row + f::fow::index, &i, sizeof i) && i == index && mem::read(row + f::fow::cls, &c, sizeof c) &&
           c == cls;
}

// Every field the Pass reads is in the schema and inside one row.
bool fields_ok() {
    const int stride = f::fow::size;
    if (!f::fow::size.usable() || stride <= 0 || stride > 0x400 || !f::team::fow.usable()) return false;
    const auto inside = [&](const schema::Offset& o, int bytes) {
        return o.usable() && o.get() >= 0 && o.get() + bytes <= stride;
    };
    return inside(f::fow::index, 4) && inside(f::fow::team, 4) && inside(f::fow::cls, 4) &&
           inside(f::fow::visible, 1) && inside(f::fow::health, 1) && inside(f::fow::x, 1) && inside(f::fow::y, 1);
}

} // namespace

bool plausible(const Bounds& b) {
    const float dx = b.max_x - b.min_x, dy = b.max_y - b.min_y;
    return b.ok && std::isfinite(b.min_x) && std::isfinite(b.min_y) && std::isfinite(dx) && std::isfinite(dy) &&
           dx > 1000 && dx < 200000 && dy > 1000 && dy < 200000;
}

bool encode(const Bounds& b, V3 at, uint8_t& x, uint8_t& y) {
    if (!plausible(b) || !std::isfinite(at.x) || !std::isfinite(at.y)) return false;
    const float u = (at.x - b.min_x) / (b.max_x - b.min_x);
    const float v = (at.y - b.min_y) / (b.max_y - b.min_y);
    if (u < 0 || u > 1 || v < 0 || v > 1) return false;
    x = (uint8_t)std::lround(u * 255.f);
    y = (uint8_t)std::lround(v * 255.f);
    return true;
}

bool decode(const Bounds& b, uint8_t x, uint8_t y, V3& at) {
    if (!plausible(b)) return false;
    at = {b.min_x + x / 255.f * (b.max_x - b.min_x), b.min_y + y / 255.f * (b.max_y - b.min_y), 0};
    return true;
}

Found locate(mem::Module m, int fow) {
    Found out;
    if (!m) { say(out.why, "no client.dll"); return out; }
    if (fow <= 0) { say(out.why, "m_vecFOWEntities isn't in the schema"); return out; }
    const uintptr_t vt = mem::rtti_vtable(m, ".?AVCHudMinimap@@", 0);
    if (!vt) { say(out.why, "no CHudMinimap in client.dll"); return out; }
    uintptr_t refs[16];
    const int nrefs = std::min(mem::lea_refs(m, vt, refs, 16), 16);
    if (!nrefs) { say(out.why, "no code loads CHudMinimap's vtable"); return out; }
    const auto rel = [&](uintptr_t a) { return (unsigned long long)(a - m.base); };
    uintptr_t seen[16]{}, hit = 0;
    int nseen = 0, hits = 0, looked = 0;
    std::vector<uint8_t> b, tb;
    for (int r = 0; r < nrefs; ++r) {
        const uintptr_t fn = mem::function_start(m, refs[r]);
        if (!fn || !body(m, fn, b)) continue;
        // Each function it registers: lea rdx,[rip+fn] with a call close behind.
        for (size_t p = 0; p + 7 <= b.size(); ++p) {
            if (b[p] != 0x48 || b[p + 1] != 0x8D || b[p + 2] != 0x15) continue;
            bool call = false;
            for (size_t q = p + 7; q < b.size() && q < p + 7 + L::kMinimapRegisterCall; ++q) call |= b[q] == 0xE8;
            if (!call) continue;
            const uintptr_t target = fn + p + 7 + (intptr_t)i32(b, p + 3);
            bool dup = false;
            for (int i = 0; i < nseen; ++i) dup |= seen[i] == target;
            if (dup || nseen == 16) continue;
            seen[nseen++] = target;
            if (mem::function_start(m, target) != target || !body(m, target, tb)) continue;
            ++looked;
            if (!reads_at(tb, fow)) continue;
            if (++hits == 1) hit = target;
        }
    }
    if (!hits) {
        say(out.why, "none of the %d functions CHudMinimap registers reads a team's rows (+0x%X)", looked, fow);
        return out;
    }
    if (hits > 1) {
        say(out.why, "%d functions CHudMinimap registers read a team's rows: ambiguous code isn't hooked", hits);
        return out;
    }
    out.update = hit;
    say(out.why, "client+0x%llX, of %d it registers", rel(hit), looked);
    return out;
}

void want() { g_wanted.store(now()); }
bool wanted() { return now() - g_wanted.load() < 1.0; }

void refresh(double t) {
    if (!wanted() || t < g_next) return;
    g_next = t + 1;
    if (!still_there()) find();
    read_bounds();
}

bool bounds(Bounds& out) {
    out = g_bounds;
    return g_bounds.ok;
}

int teams() { return g_teams.load(); }

void forget() {
    g_teams.store(0);
    g_proxy = 0;
    g_bounds = {};
    g_next = 0;
}

// ---- Pass ----

bool Pass::begin() {
    n_ = e_ = restored_ = 0;
    truncated_ = false;
    if (!fields_ok()) return false;
    const int stride = f::fow::size;
    uint8_t raw[0x400];
    const int teams = std::min(g_teams.load(), (int)L::kMinimapTeamsMax);
    for (int t = 0; t < teams; ++t) {
        const uintptr_t team = ents::from_handle(g_team[t].load());
        if (!team) continue;
        const uintptr_t list = team + f::team::fow;
        int count = 0;
        uintptr_t data = 0;
        if (!list_of(list, count, data)) continue;
        for (int i = 0; i < count; ++i) {
            if (n_ == kMaxRows) { truncated_ = true; return n_ > 0; }
            const uintptr_t at = data + (uintptr_t)i * stride;
            if (!mem::read(at, raw, stride)) break;
            Row& r = rows_[n_];
            r = {};
            r.at = at;
            r.list = list;
            r.data = data;
            std::memcpy(&r.index, raw + f::fow::index, 4);
            std::memcpy(&r.team, raw + f::fow::team, 4);
            std::memcpy(&r.cls, raw + f::fow::cls, 4);
            r.visible = raw[f::fow::visible] != 0;
            r.health = raw[f::fow::health];
            r.x = raw[f::fow::x];
            r.y = raw[f::fow::y];
            ++n_;
        }
    }
    return n_ > 0;
}

bool Pass::write(const Row& r, int offset, const uint8_t* bytes, int size) {
    if (e_ == kMaxEdits || size < 1 || size > 2) return false;
    if (!same(r.at, r.list, r.data, r.index, r.cls)) return false;
    Edit& e = edits_[e_];
    e = {r.at, r.list, r.data, r.index, r.cls, offset, size, {}, {}};
    if (!mem::read(r.at + offset, e.was, size)) return false;
    if (std::memcmp(e.was, bytes, size) == 0) return true;   // already so: nothing to put back
    std::memcpy(e.now, bytes, size);
    if (!mem::write(r.at + offset, bytes, size)) return false;
    ++e_;
    return true;
}

bool Pass::show(const Row& r, bool visible) {
    const uint8_t v = visible ? 1 : 0;
    return write(r, f::fow::visible, &v, 1);
}

bool Pass::place(const Row& r, uint8_t x, uint8_t y) {
    return write(r, f::fow::x, &x, 1) && write(r, f::fow::y, &y, 1);
}

bool Pass::health(const Row& r, uint8_t value) { return write(r, f::fow::health, &value, 1); }

void Pass::restore() {
    restored_ = 0;
    for (int i = e_ - 1; i >= 0; --i) {
        const Edit& e = edits_[i];
        uint8_t cur[2]{};
        if (!same(e.row, e.list, e.data, e.index, e.cls) || !mem::read(e.row + e.offset, cur, e.size) ||
            std::memcmp(cur, e.now, e.size) != 0)
            continue;   // replaced, or the game wrote it meanwhile: theirs stays
        if (mem::write(e.row + e.offset, e.was, e.size)) ++restored_;
    }
}

} // namespace gk::game::minimap
