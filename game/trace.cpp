#include "game/trace.h"
#include "core/crash.h"
#include "game/layout.h"
#include "third_party/minhook/src/hde/hde64.h"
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

constexpr size_t kMaxBody = 0x1000;

// hde64 predates SSE4 and AVX: an instruction in the 0F 38 or 0F 3A map, or
// VEX-encoded (C4, C5), is decoded here. Each has a ModRM tail, so its length
// and where its displacement sits follow from it. 0 when it isn't one.
unsigned decode_ext(const uint8_t* c, hde64s& h) {
    unsigned i = 0;
    while (i < 4 && (c[i] == 0x66 || c[i] == 0xF2 || c[i] == 0xF3 || c[i] == 0x2E || c[i] == 0x3E ||
                     c[i] == 0x26 || c[i] == 0x64 || c[i] == 0x65 || c[i] == 0x36 || c[i] == 0xF0))
        ++i;
    if ((c[i] & 0xF0) == 0x40) ++i;   // REX
    unsigned imm = 0;
    // map 0F opcodes that take an imm8 (pshufd and the shifts, cmpps, pinsrw, pextrw, shufps)
    const auto imm_0f = [](uint8_t op) { return (op >= 0x70 && op <= 0x73) || op == 0xC2 || (op >= 0xC4 && op <= 0xC6); };
    if (c[i] == 0x0F && (c[i + 1] == 0x38 || c[i + 1] == 0x3A)) {
        imm = c[i + 1] == 0x3A ? 1 : 0;
        i += 3;
    } else if (c[i] == 0xC5) {
        imm = imm_0f(c[i + 2]) ? 1 : 0;
        i += 3;
    } else if (c[i] == 0xC4) {
        const unsigned map = c[i + 1] & 0x1F;
        if (map < 1 || map > 3) return 0;
        imm = map == 3 ? 1 : (map == 1 && imm_0f(c[i + 3])) ? 1 : 0;
        i += 4;
    } else {
        return 0;
    }
    const uint8_t modrm = c[i++];
    h = {};
    h.flags = F_MODRM;
    h.modrm_mod = modrm >> 6;
    h.modrm_rm = modrm & 7;
    unsigned disp = 0;
    if (h.modrm_mod != 3 && h.modrm_rm == 4) {
        const uint8_t sib = c[i++];
        h.flags |= F_SIB;
        if (h.modrm_mod == 0 && (sib & 7) == 5) disp = 4;
    }
    if (h.modrm_mod == 1) disp = 1;
    else if (h.modrm_mod == 2 || (h.modrm_mod == 0 && h.modrm_rm == 5)) disp = 4;
    if (disp == 4) h.flags |= F_DISP32;
    else if (disp == 1) h.flags |= F_DISP8;
    if (imm) h.flags |= F_IMM8;
    h.len = (uint8_t)(i + disp + imm);
    return h.len;
}

// Each instruction of [code, code + n): calls `each(offset, length, hde)`;
// false when one doesn't decode or the last runs past the body's end.
template <class F> bool walk(const uint8_t* code, size_t n, F&& each) {
    size_t off = 0;
    while (off < n) {
        hde64s h{};
        unsigned len = hde64_disasm(code + off, &h);
        if ((h.flags & F_ERROR) || len == 0) len = decode_ext(code + off, h);
        if (len == 0 || len > 15 || off + len > n) return false;
        each(off, len, h);
        off += len;
    }
    return true;
}

// Where the instruction's relocatable field starts, or -1: a rip-relative
// displacement (before any immediate), or a 32-bit relative target.
int relocatable(unsigned len, const hde64s& h) {
    const int imm = (h.flags & F_IMM64) ? 8 : (h.flags & F_IMM32) ? 4 : (h.flags & F_IMM16) ? 2 : (h.flags & F_IMM8) ? 1 : 0;
    if ((h.flags & F_RELATIVE) && (h.flags & F_IMM32)) return (int)len - 4;
    if ((h.flags & F_MODRM) && (h.flags & F_DISP32) && h.modrm_mod == 0 && h.modrm_rm == 5) return (int)len - imm - 4;
    return -1;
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

int relocations(uintptr_t at, size_t n, uint16_t* out, int max) {
    if (n == 0 || n > kMaxBody) return -1;
    uint8_t code[kMaxBody + 16]{};
    if (!mem::read(at, code, n)) return -1;
    int count = 0;
    const bool ok = walk(code, n, [&](size_t off, unsigned len, const hde64s& h) {
        const int r = relocatable(len, h);
        if (r < 0 || off + r + 4 > n) return;
        if (count < max) out[count] = (uint16_t)(off + r);
        ++count;
    });
    return ok ? count : -1;
}

bool masked_hash(uintptr_t at, size_t n, uint64_t* out) {
    if (n == 0 || n > kMaxBody) return false;
    uint8_t code[kMaxBody + 16]{};
    if (!mem::read(at, code, n)) return false;
    uint8_t masked[kMaxBody + 16];
    memcpy(masked, code, sizeof masked);
    const bool ok = walk(code, n, [&](size_t off, unsigned len, const hde64s& h) {
        const int r = relocatable(len, h);
        if (r >= 0 && off + r + 4 <= n) memset(masked + off + r, 0, 4);
    });
    if (!ok) return false;
    uint64_t hash = 14695981039346656037ull;
    for (size_t i = 0; i < n; ++i) hash = (hash ^ masked[i]) * 1099511628211ull;
    *out = hash;
    return true;
}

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
    // A relink? Every body the same with the addresses a relink moves masked
    // out, and every size from the unwind table as recorded. The ray
    // constructor is a leaf (no unwind entry): its masked body alone holds it.
    static char why[112];
    for (int i = 0; i < 7; ++i) {
        uint64_t h = 0;
        if (!masked_hash(l[i].at, l[i].body->size, &h)) {
            snprintf(why, sizeof why, "the %s doesn't decode", l[i].body->name);
            c.why = why;
            return c;
        }
        if (h != l[i].body->masked) {
            snprintf(why, sizeof why, "the %s changed beyond the addresses a relink moves", l[i].body->name);
            c.why = why;
            return c;
        }
        if (i == 0) continue;
        const size_t n = mem::function_size(m, l[i].at);
        if (n != l[i].body->size) {
            snprintf(why, sizeof why, "the %s changed size (0x%zX, was 0x%zX)", l[i].body->name, n, l[i].body->size);
            c.why = why;
            return c;
        }
    }
    c.proof = Proof::Structure;
    c.why = "relinked: every body as recorded with its addresses masked";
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
