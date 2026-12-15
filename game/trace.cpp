#include "game/trace.h"
#include "core/crash.h"
#include "game/layout.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gk::game::trace {

namespace {

namespace L = layout;

bool inside(mem::Module m, uintptr_t a, size_t n = 1) { return a >= m.base && n <= m.size && a - m.base <= m.size - n; }

// The target of the E8 call at `at`, or 0 if there isn't one there.
uintptr_t call_at(mem::Module m, uintptr_t at) {
    uint8_t b[5];
    if (!inside(m, at, sizeof b) || !mem::read(at, b, sizeof b) || b[0] != 0xE8) return 0;
    int32_t rel;
    memcpy(&rel, b + 1, 4);
    const uintptr_t t = at + 5 + (intptr_t)rel;
    return inside(m, t) ? t : 0;
}

bool fnv(uintptr_t at, size_t n, uint64_t* out) {
    uint64_t h = 14695981039346656037ull;
    uint8_t buf[0x400];
    for (size_t off = 0; off < n;) {
        const size_t take = n - off < sizeof buf ? n - off : sizeof buf;
        if (!mem::read(at + off, buf, take)) return false;
        for (size_t i = 0; i < take; ++i) h = (h ^ buf[i]) * 1099511628211ull;
        off += take;
    }
    *out = h;
    return true;
}

// The call graph from the site; false (and why) when a link is missing.
bool graph(mem::Module m, uintptr_t site, Chain& c) {
    c.site = site;
    c.manager = mem::rip(site + L::kTraceManagerLoad, 3, 7);
    if (!inside(m, c.manager, sizeof(uintptr_t))) { c.why = "the trace manager's load moved"; return false; }
    if (!(c.ray = call_at(m, site + L::kTraceRayCall))) { c.why = "the caller no longer calls the ray constructor"; return false; }
    if (!(c.entity = call_at(m, site + L::kTraceEntityCall))) { c.why = "the caller no longer calls the entity trace"; return false; }
    if (!(c.filter = call_at(m, c.entity + L::kTraceFilterCall))) { c.why = "the entity trace's filter call moved"; return false; }
    if (!(c.run = call_at(m, c.entity + L::kTraceRunCall))) { c.why = "the entity trace's orchestration call moved"; return false; }
    if (!(c.shape = call_at(m, c.run + L::kTraceShapeCall))) { c.why = "the orchestration's TraceShape call moved"; return false; }
    if (!(c.result = call_at(m, c.shape + L::kTraceResultCall))) { c.why = "TraceShape's result call moved"; return false; }
    if (!(c.init = call_at(m, c.shape + L::kTraceInitCall))) { c.why = "TraceShape's initializer call moved"; return false; }
    return true;
}

struct Link { uintptr_t at; const L::TraceBody* body; };
void links(const Chain& c, Link out[7]) {
    out[0] = {c.ray, &L::kTraceRay};
    out[1] = {c.entity, &L::kTraceEntity};
    out[2] = {c.filter, &L::kTraceFilter};
    out[3] = {c.run, &L::kTraceRun};
    out[4] = {c.shape, &L::kTraceShape};
    out[5] = {c.result, &L::kTraceResult};
    out[6] = {c.init, &L::kTraceInit};
}

using RayFn = void*(__fastcall*)(void* ray, const void* seed);
using EntityFn = void(__fastcall*)(void* world, void* ray, const V3* from, const V3* to, void* skip, uint64_t mask,
                                   void* out);

int filter(unsigned long code) { return (code >> 30) == 3 ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH; }

#pragma warning(push)
#pragma warning(disable : 4509)
// No objects in here: SEH can't unwind them.
bool call_guarded(uintptr_t ray_fn, uintptr_t entity_fn, void* world, const V3* from, const V3* to, void* skip,
                  uint64_t mask, uint8_t* out) {
    alignas(16) uint8_t ray[L::kTraceRaySize];
    alignas(16) float seed[4];
    memset(ray, 0, sizeof ray);
    memset(seed, 0, sizeof seed);
    memset(out, 0, L::kTraceOutSize);   // the trace runs the engine's own initializer on it
    __try {
        ((RayFn)ray_fn)(ray, seed);
        ((EntityFn)entity_fn)(world, ray, from, to, skip, mask, out);
        return true;
    } __except (filter(GetExceptionCode())) {
        return false;
    }
}
#pragma warning(pop)

bool finite(V3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

} // namespace

const char* proof_name(Proof p) {
    switch (p) {
    case Proof::Exact: return "exact";
    case Proof::Structure: return "structure (relinked)";
    default: return "none";
    }
}

Chain resolve(mem::Module m) {
    Chain c;
    if (!m) { c.why = "no client.dll"; return c; }
    int found = 0;
    const uintptr_t site = mem::scan_unique(m, L::kTraceSite, &found);
    if (!site) {
        c.why = found ? "the trace caller matches more than once: ambiguous code isn't called"
                      : "the trace caller isn't in client.dll";
        return c;
    }
    if (!graph(m, site, c)) return c;

    Link l[7];
    links(c, l);
    bool exact = true;
    for (int i = 0; i < 7; ++i) {
        if (!fnv(l[i].at, l[i].body->size, &c.hash[i])) { c.why = "a trace function isn't readable"; return c; }
        exact &= c.hash[i] == l[i].body->hash;
    }
    if (exact) {
        c.proof = Proof::Exact;
        c.why = "every body as recorded";
        return c;
    }
    // A relink? Sizes from the unwind table, and the constructor byte-identical.
    if (c.hash[0] != L::kTraceRay.hash) { c.why = "the ray constructor changed: its code has nothing a relink moves"; return c; }
    // The constructor is a leaf (no unwind entry) and was just checked exactly.
    for (int i = 1; i < 7; ++i) {
        const size_t n = mem::function_size(m, l[i].at);
        if (n != l[i].body->size) {
            static char why[96];
            snprintf(why, sizeof why, "the %s changed size (0x%zX, was 0x%zX)", l[i].body->name, n, l[i].body->size);
            c.why = why;
            return c;
        }
    }
    c.proof = Proof::Structure;
    c.why = "relinked: every call and size as recorded";
    return c;
}

bool intact(mem::Module m, const Chain& was, const char** why) {
    Chain now;
    if (!graph(m, was.site, now)) { *why = now.why; return false; }
    if (now.manager != was.manager || now.ray != was.ray || now.entity != was.entity || now.filter != was.filter ||
        now.run != was.run || now.shape != was.shape || now.result != was.result || now.init != was.init) {
        *why = "the trace call graph moved";
        return false;
    }
    Link l[7];
    links(now, l);
    for (int i = 0; i < 7; ++i) {
        uint64_t h = 0;
        if (!fnv(l[i].at, l[i].body->size, &h) || h != was.hash[i]) {
            *why = "trace code changed while running";
            return false;
        }
    }
    return true;
}

Hit run(const Chain& c, V3 from, V3 to, uintptr_t skip, uint64_t mask) {
    Hit h;
    if (!c) { h.why = "no trace"; return h; }
    if (!finite(from) || !finite(to)) { h.why = "not a finite ray"; return h; }
    // TraceShape reads the manager's first pointer before querying physics:
    // an absent inner world would leave a no-hit result behind, so both
    // levels are checked here.
    const uintptr_t world = mem::rv<uintptr_t>(c.manager);
    if (!world || !mem::rv<uintptr_t>(world)) { h.why = "no physics world"; return h; }
    alignas(16) uint8_t out[L::kTraceOutSize];
    bool ok;
    {
        crash::Expected quiet;   // a fault is reported by the caller, as one line
        ok = call_guarded(c.ray, c.entity, (void*)world, &from, &to, (void*)skip, mask, out);
    }
    if (!ok) {
        h.faulted = true;
        h.why = "the trace faulted";
        return h;
    }
    h.ran = true;
    memcpy(&h.fraction, out + L::kTraceFraction, sizeof h.fraction);
    memcpy(&h.entity, out + L::kTraceHitEntity, sizeof h.entity);
    memcpy(&h.end, out + L::kTraceEnd, sizeof h.end);
    h.start_solid = out[L::kTraceStartSolid] != 0;
    return h;
}

Verdict judge(const Hit& h, uintptr_t target) {
    if (!h.ran || !std::isfinite(h.fraction) || h.fraction < 0 || h.fraction > 1) return Verdict::Bad;
    if (h.start_solid) return Verdict::Bad;
    if (target && h.entity == target) return Verdict::Clear;
    return h.fraction >= .999f ? Verdict::Clear : Verdict::Blocked;
}

} // namespace gk::game::trace
