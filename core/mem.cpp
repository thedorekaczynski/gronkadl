#include "core/mem.h"
#include "core/clock.h"
#include "core/crash.h"
#include <windows.h>
#include <cstring>
#include <vector>

namespace gk::mem {

// The guarded accesses. A fault in them is the answer ("not readable"), so
// they run inside crash::Expected and never reach the crash log. The SEH
// bodies live in their own functions: __try can't share one with an object.
namespace {
#pragma warning(push)
#pragma warning(disable : 4509)   // SEH in a function with objects: there are none
bool read_guarded(uintptr_t a, void* out, size_t n) {
    __try { memcpy(out, (const void*)a, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool write_guarded(uintptr_t a, const void* in, size_t n) {
    __try { memcpy((void*)a, in, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool cas_guarded(uintptr_t a, uintptr_t expected, uintptr_t desired) {
    __try {
        return (uintptr_t)InterlockedCompareExchangePointer((void* volatile*)a, (void*)desired, (void*)expected) == expected;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
#pragma warning(pop)
} // namespace

bool read(uintptr_t a, void* out, size_t n) { crash::Expected e; return read_guarded(a, out, n); }
bool write(uintptr_t a, const void* in, size_t n) { crash::Expected e; return write_guarded(a, in, n); }
bool cas_ptr(uintptr_t a, uintptr_t expected, uintptr_t desired) {
    if (a & (sizeof(void*) - 1)) return false;
    crash::Expected e;
    return cas_guarded(a, expected, desired);
}

Module module(const char* name) {
    Module m;
    m.base = (uintptr_t)GetModuleHandleA(name);
    if (!m.base) return {};
    IMAGE_DOS_HEADER dos{}; IMAGE_NT_HEADERS64 nt{};
    if (!read(m.base, &dos, sizeof dos) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        !read(m.base + dos.e_lfanew, &nt, sizeof nt) || nt.Signature != IMAGE_NT_SIGNATURE) return {};
    m.size = nt.OptionalHeader.SizeOfImage;
    return m;
}

namespace {
std::vector<int> parse(const char* ida) {
    std::vector<int> pat;
    for (const char* s = ida; *s;) {
        while (*s == ' ') ++s;
        if (!*s) break;
        if (*s == '?') { pat.push_back(-1); while (*s == '?') ++s; continue; }
        char* end = nullptr;
        pat.push_back((int)strtol(s, &end, 16));
        if (end == s) return {};   // not hex: no pattern rather than a wrong one
        s = end;
    }
    return pat;
}
} // namespace

uintptr_t scan(Module m, std::span<const int> pat) { return scan(m, pat, 0); }

uintptr_t scan(Module m, std::span<const int> pat, uintptr_t from) {
    const size_t len = pat.size();
    if (!m || len == 0 || len > 0x1000 || len > m.size) return 0;
    if (from < m.base) from = m.base;
    if (from >= m.base + m.size) return 0;
    size_t anchor = 0;
    while (anchor < len && pat[anchor] < 0) ++anchor;
    if (anchor == len) return from;
    // Pages are read under the guard and searched locally; memchr skips runs
    // that cannot match and the overlap keeps signatures across page edges.
    uint8_t bytes[0x2000];
    for (uintptr_t off = (from - m.base) & ~(uintptr_t)0xFFF; off < m.size; off += 0x1000) {
        size_t take = std::min<size_t>(m.size - off, sizeof bytes);
        if (!read(m.base + off, bytes, take)) {
            take = std::min<size_t>(take, 0x1000);
            if (!read(m.base + off, bytes, take)) continue;
        }
        if (take < len) continue;
        const size_t count = std::min<size_t>(take - len + 1, 0x1000);
        size_t c = 0;
        while (c < count) {
            auto hit = (const uint8_t*)memchr(bytes + c + anchor, (uint8_t)pat[anchor], count - c);
            if (!hit) break;
            c = (size_t)(hit - bytes) - anchor;
            size_t j = 0;
            for (; j < len; ++j) if (pat[j] >= 0 && bytes[c + j] != (uint8_t)pat[j]) break;
            if (j == len && m.base + off + c >= from) return m.base + off + c;
            ++c;
        }
    }
    return 0;
}

uintptr_t scan(Module m, const char* ida) { return scan(m, parse(ida), 0); }

namespace {
// The image's unwind table (.pdata): RUNTIME_FUNCTION entries sorted by
// BeginAddress (the loader relies on it).
struct Pdata {
    uintptr_t at = 0;
    size_t count = 0;
};
bool pdata(Module m, Pdata& out) {
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    if (!read(m.base, &dos, sizeof dos) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        !read(m.base + dos.e_lfanew, &nt, sizeof nt) || nt.Signature != IMAGE_NT_SIGNATURE)
        return false;
    const IMAGE_DATA_DIRECTORY dir = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    if (!dir.VirtualAddress || dir.Size < sizeof(RUNTIME_FUNCTION) || dir.VirtualAddress + (uint64_t)dir.Size > m.size)
        return false;
    out.at = m.base + dir.VirtualAddress;
    out.count = dir.Size / sizeof(RUNTIME_FUNCTION);
    return true;
}
} // namespace

uintptr_t function_start(Module m, uintptr_t at) {
    Pdata p;
    if (!m || at < m.base || at >= m.base + m.size || !pdata(m, p)) return 0;
    const uint32_t rva = (uint32_t)(at - m.base);
    // The last entry that begins at or before `at`.
    size_t lo = 0, hi = p.count;
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        RUNTIME_FUNCTION f{};
        if (!read(p.at + mid * sizeof f, &f, sizeof f)) return 0;
        if (f.BeginAddress <= rva) lo = mid + 1;
        else hi = mid;
    }
    RUNTIME_FUNCTION f{};
    if (!lo || !read(p.at + (lo - 1) * sizeof f, &f, sizeof f) || rva >= f.EndAddress) return 0;
    // A chained entry (UNW_FLAG_CHAININFO) names its parent after its unwind
    // codes (their count rounded up to even): follow it to the root.
    for (int depth = 0; depth < 32; ++depth) {
        const uintptr_t info = m.base + (f.UnwindData & ~1u);
        uint8_t head[4]{};
        if (!read(info, head, sizeof head)) return 0;
        if (!((head[0] >> 3) & UNW_FLAG_CHAININFO)) return m.base + f.BeginAddress;
        if (!read(info + 4 + ((head[2] + 1u) & ~1u) * 2, &f, sizeof f)) return 0;
    }
    return 0;
}

size_t function_size(Module m, uintptr_t at) {
    Pdata p;
    if (!m || at < m.base || at >= m.base + m.size || !pdata(m, p)) return 0;
    // Sorted by BeginAddress: a binary search.
    const uint32_t rva = (uint32_t)(at - m.base);
    const size_t count = p.count;
    const auto entry = [&](size_t i, RUNTIME_FUNCTION& f) { return read(p.at + i * sizeof f, &f, sizeof f); };
    size_t lo = 0, hi = count;
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        RUNTIME_FUNCTION f{};
        if (!entry(mid, f)) return 0;
        if (f.BeginAddress == rva) { lo = mid; break; }
        if (f.BeginAddress < rva) lo = mid + 1;
        else hi = mid;
    }
    RUNTIME_FUNCTION f{};
    if (lo >= count || !entry(lo, f) || f.BeginAddress != rva || f.EndAddress <= f.BeginAddress) return 0;
    // The compiler splits a function's unwind into chained entries (one per
    // region with its own prologue state). The ones right behind it, whose
    // unwind info is chained (UNW_FLAG_CHAININFO), are the same function.
    uint32_t end = f.EndAddress;
    for (size_t i = lo + 1; i < count; ++i) {
        RUNTIME_FUNCTION n{};
        uint8_t head = 0;
        if (!entry(i, n) || n.BeginAddress != end || !read(m.base + (n.UnwindData & ~1u), &head, 1)) break;
        if (!((head >> 3) & UNW_FLAG_CHAININFO)) break;
        end = n.EndAddress;
    }
    return end - f.BeginAddress;
}

uintptr_t scan_unique(Module m, const char* ida, int* found) {
    const std::vector<int> pat = parse(ida);
    const uintptr_t first = scan(m, pat, 0);
    const uintptr_t second = first ? scan(m, pat, first + 1) : 0;
    if (found) *found = !first ? 0 : !second ? 1 : 2;
    return first && !second ? first : 0;
}

int scan_all(Module m, const char* ida, uintptr_t* out, int max) {
    const std::vector<int> pat = parse(ida);
    int n = 0;
    for (uintptr_t at = scan(m, pat, 0); at; at = scan(m, pat, at + 1)) {
        if (n < max) out[n] = at;
        ++n;
    }
    return n;
}

uintptr_t find_in(uintptr_t at, size_t n, const char* ida) {
    // A range is a small module of its own: the same guarded page reads.
    return at && n ? scan(Module{at, n}, parse(ida), at) : 0;
}

uintptr_t rip(uintptr_t match, int disp, int len) {
    return match ? match + len + rv<int32_t>(match + disp) : 0;
}

namespace {
uintptr_t find_string(Module m, const char* s) {
    const size_t n = strlen(s) + 1;
    if (!m || n > 255 || n > m.size) return 0;
    uint8_t buf[0x1100];
    for (uintptr_t q = m.base; q < m.base + m.size; q += 0x1000) {
        const size_t take = std::min<size_t>((m.base + m.size) - q, 0x1000);
        const size_t readn = std::min<size_t>(take + n - 1, sizeof buf);
        if (!read(q, buf, readn)) continue;
        for (size_t i = 0; i + n <= readn; ++i)
            if (buf[i] == (uint8_t)s[0] && memcmp(buf + i, s, n) == 0) return q + i;
    }
    return 0;
}
} // namespace

uintptr_t rtti_vtable(Module m, const char* mangled, int this_offset) {
    const uintptr_t name = find_string(m, mangled);
    if (!name || name < m.base + 0x10) return 0;
    const uint32_t td_rva = (uint32_t)((name - 0x10) - m.base);
    uintptr_t col = 0;
    uint8_t buf[0x1020];
    for (uintptr_t page = m.base; page < m.base + m.size && !col; page += 0x1000) {
        const size_t take = std::min<size_t>((m.base + m.size) - page, sizeof buf);
        if (!read(page, buf, take)) continue;
        for (size_t i = 0; i + 0x18 <= take; i += 4) {
            uint32_t sig, adj, td, self;
            memcpy(&sig, buf + i, 4); memcpy(&adj, buf + i + 4, 4);
            memcpy(&td, buf + i + 0x0C, 4); memcpy(&self, buf + i + 0x14, 4);
            if (sig == 1 && td == td_rva && self == (uint32_t)(page + i - m.base) &&
                (this_offset < 0 || adj == (uint32_t)this_offset)) { col = page + i; break; }
        }
    }
    if (!col) return 0;
    for (uintptr_t page = m.base; page < m.base + m.size; page += 0x1000) {
        const size_t take = std::min<size_t>((m.base + m.size) - page, sizeof buf);
        if (!read(page, buf, take)) continue;
        for (size_t i = 0; i + 8 <= take; i += 8) {
            uintptr_t v; memcpy(&v, buf + i, 8);
            if (v == col) return page + i + 8;
        }
    }
    return 0;
}

const char* rtti_name(uintptr_t object) {
    // Type metadata belongs to the vtable: cache per vtable, re-decode once a
    // second, never cache a failed read. Thread-local, so no lock.
    struct Entry { uintptr_t vtable, locator; uint64_t until; char name[256]; };
    static thread_local Entry cache[256]{};
    static thread_local char buf[256];
    const uintptr_t vt = rv<uintptr_t>(object);
    if (vt < 0x10000) return nullptr;
    const uintptr_t col = rv<uintptr_t>(vt - 8);
    if (col < 0x10000) return nullptr;
    Entry& e = cache[((vt >> 4) ^ (vt >> 12)) & 255];
    const uint64_t t = now_ms();
    if (e.vtable == vt && e.locator == col && t < e.until) return e.name;
    const uint32_t self_rva = rv<uint32_t>(col + 0x14), td_rva = rv<uint32_t>(col + 0x0C);
    if (!self_rva || !td_rva) return nullptr;
    char raw[256];
    if (!read((col - self_rva) + td_rva + 0x10, raw, sizeof raw)) return nullptr;
    raw[255] = 0;
    const char* s = (!strncmp(raw, ".?AV", 4) || !strncmp(raw, ".?AU", 4)) ? raw + 4 : raw;
    strncpy(buf, s, sizeof buf - 1); buf[sizeof buf - 1] = 0;
    if (char* at = strstr(buf, "@@")) *at = 0;
    if (!buf[0]) return nullptr;
    e.vtable = vt; e.locator = col; e.until = t + 1000;
    memcpy(e.name, buf, sizeof buf);
    return e.name;
}

} // namespace gk::mem
