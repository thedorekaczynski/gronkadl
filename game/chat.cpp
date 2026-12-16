#include "game/chat.h"
#include "core/clock.h"
#include "core/log.h"
#include "game/command.h"
#include "game/engine.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace gk::game::chat {
namespace {

constexpr const char* kInterface = "Source2EngineToClient001";
constexpr const char* kClass = ".?AVCEngineClient@@";
constexpr const char* kAddText = "?AddText@CCommandBuffer@@";   // tier0's export, any signature
constexpr int kSlotsMax = 400;
constexpr size_t kBodyMax = 0x4000;

const char* say(const char*& why, char (&buf)[160], const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vsnprintf(buf, sizeof buf, fmt, a);
    va_end(a);
    why = buf;
    return buf;
}

struct Pe {
    uintptr_t preferred = 0;
    struct Range { uintptr_t lo, hi; };
    std::vector<Range> code;
    uint32_t imports_rva = 0, imports_size = 0;
};

bool read_pe(mem::Module m, Pe& pe) {
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    if (!mem::read(m.base, &dos, sizeof dos) || dos.e_magic != IMAGE_DOS_SIGNATURE) return false;
    if (!mem::read(m.base + dos.e_lfanew, &nt, sizeof nt) || nt.Signature != IMAGE_NT_SIGNATURE) return false;
    pe.preferred = nt.OptionalHeader.ImageBase;
    pe.imports_rva = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    pe.imports_size = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size;
    const uintptr_t sec = m.base + dos.e_lfanew + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) + nt.FileHeader.SizeOfOptionalHeader;
    for (int i = 0; i < nt.FileHeader.NumberOfSections; ++i) {
        IMAGE_SECTION_HEADER s{};
        if (!mem::read(sec + i * sizeof s, &s, sizeof s)) return false;
        if (s.Characteristics & IMAGE_SCN_MEM_EXECUTE)
            pe.code.push_back({m.base + s.VirtualAddress, m.base + s.VirtualAddress + s.Misc.VirtualSize});
    }
    return !pe.code.empty();
}

bool in_code(const Pe& pe, uintptr_t a) {
    for (const Pe::Range& r : pe.code)
        if (a >= r.lo && a < r.hi) return true;
    return false;
}

// A pointer stored in the image: relocated when loaded, for the preferred
// base when mapped as data. 0 when it is neither inside the module.
uintptr_t rebase(mem::Module m, const Pe& pe, uintptr_t v) {
    if (v >= m.base && v < m.base + m.size) return v;
    if (v >= pe.preferred && v < pe.preferred + m.size) return v - pe.preferred + m.base;
    return 0;
}

// The import table slot of tier0's CCommandBuffer::AddText, by name.
uintptr_t addtext_slot(mem::Module m, const Pe& pe) {
    if (!pe.imports_rva) return 0;
    for (uint32_t at = pe.imports_rva; at + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= pe.imports_rva + pe.imports_size;
         at += sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
        IMAGE_IMPORT_DESCRIPTOR d{};
        if (!mem::read(m.base + at, &d, sizeof d) || !d.Name) break;
        char dll[16]{};
        mem::read(m.base + d.Name, dll, sizeof dll - 1);
        if (_stricmp(dll, "tier0.dll")) continue;
        const uint32_t names = d.OriginalFirstThunk ? d.OriginalFirstThunk : d.FirstThunk;
        for (uint32_t i = 0; i < 0x10000; ++i) {
            uint64_t thunk = 0;
            if (!mem::read(m.base + names + i * 8ull, &thunk, sizeof thunk) || !thunk) break;
            if (thunk & IMAGE_ORDINAL_FLAG64) continue;
            char name[64]{};
            mem::read(m.base + (uint32_t)thunk + 2, name, sizeof name - 1);
            if (!strncmp(name, kAddText, strlen(kAddText))) return m.base + d.FirstThunk + i * 8ull;
        }
    }
    return 0;
}

// Every function with a `call [rip+x]` through `slot`.
std::vector<uintptr_t> callers_of(mem::Module m, const Pe& pe, uintptr_t slot) {
    std::vector<uintptr_t> out;
    std::vector<uint8_t> page(0x1000 + 6);
    for (const Pe::Range& r : pe.code)
        for (uintptr_t p = r.lo; p < r.hi; p += 0x1000) {
            const size_t n = (size_t)std::min<uintptr_t>(r.hi - p, 0x1000);
            const size_t take = (size_t)std::min<uintptr_t>(r.hi - p, page.size());
            if (!mem::read(p, page.data(), take)) continue;
            for (size_t i = 0; i < n && i + 6 <= take; ++i) {
                if (page[i] != 0xFF || page[i + 1] != 0x15) continue;
                int32_t d;
                std::memcpy(&d, &page[i + 2], 4);
                if (p + i + 6 + d != slot) continue;
                const uintptr_t fn = mem::function_start(m, p + i);
                if (fn && std::find(out.begin(), out.end(), fn) == out.end()) out.push_back(fn);
            }
        }
    return out;
}

// Whether the function at `fn` has a `call rel32` to one of `targets`.
bool calls_any(mem::Module m, uintptr_t fn, const std::vector<uintptr_t>& targets) {
    const size_t size = mem::function_size(m, fn);
    if (!size || size > kBodyMax) return false;
    std::vector<uint8_t> body(size);
    if (!mem::read(fn, body.data(), size)) return false;
    for (size_t i = 0; i + 5 <= size; ++i) {
        if (body[i] != 0xE8) continue;
        int32_t d;
        std::memcpy(&d, &body[i + 1], 4);
        const uintptr_t to = fn + i + 5 + d;
        if (std::find(targets.begin(), targets.end(), to) != targets.end()) return true;
    }
    return false;
}

// ---- the running game ---------------------------------------------------------------------------

std::atomic<bool> g_searched{false};
std::atomic<uintptr_t> g_fn{0};
std::atomic<void*> g_self{nullptr};
char g_status[160] = "not searched";

struct Line { std::string text; double at; };   // the full command, cleaned; when it was posted
std::mutex g_mu;
std::deque<Line> g_lines;
double g_sent_at = -1e9;
int g_sent = 0, g_failed = 0;

Probe p_chat{"Game", "Chat"};

void send(Command&) {
    if (!g_fn.load(std::memory_order_acquire)) return;
    const double t = now();
    if (t - g_sent_at < kEvery) return;
    std::string line;
    {
        std::lock_guard lock(g_mu);
        while (!g_lines.empty() && t - g_lines.front().at > kStale) g_lines.pop_front();
        if (g_lines.empty()) return;
        line = std::move(g_lines.front().text);
        g_lines.pop_front();
    }
    g_sent_at = t;
    // Unrestricted, as if typed in the console: the line is one `say`.
    if (engine::call_text(g_fn.load(), g_self.load(), 0, line.c_str(), true, 0.0)) ++g_sent;
    else {
        ++g_failed;
        GK_WARN("[chat] the engine's command queue faulted; chat is off");
        g_fn = 0;
    }
    p_chat.set("%s; %d sent, %d failed", g_status, g_sent, g_failed);
}
GK_SUBSCRIBE(on_command, send, ev::order::late + 20);

} // namespace

Found locate(mem::Module m) {
    Found out;
    static char buf[160];
    Pe pe;
    if (!m || !read_pe(m, pe)) { out.why = "engine2.dll isn't a readable image"; return out; }
    const uintptr_t slot = addtext_slot(m, pe);
    if (!slot) { out.why = "engine2.dll doesn't import tier0's CCommandBuffer::AddText"; return out; }
    const std::vector<uintptr_t> queues = callers_of(m, pe, slot);
    if (queues.empty()) { out.why = "nothing in engine2.dll calls CCommandBuffer::AddText"; return out; }
    out.vtable = mem::rtti_vtable(m, kClass, 0);
    if (!out.vtable) { out.why = "CEngineClient's vtable isn't in engine2.dll"; return out; }
    std::vector<int> hits;
    uintptr_t hit_fn = 0;
    for (int s = 0; s < kSlotsMax; ++s) {
        uintptr_t v = 0;
        if (!mem::read(out.vtable + s * 8ull, &v, sizeof v)) break;
        const uintptr_t fn = rebase(m, pe, v);
        if (!fn || !in_code(pe, fn)) break;   // the vtable ends
        if (calls_any(m, fn, queues)) {
            hits.push_back(s);
            hit_fn = fn;
        }
    }
    if (hits.size() != 1) {
        say(out.why, buf, hits.empty() ? "no CEngineClient method queues console text (%zu functions call AddText)"
                                       : "%zu CEngineClient methods queue console text: ambiguous",
            hits.empty() ? queues.size() : hits.size());
        return out;
    }
    out.fn = hit_fn;
    out.slot = hits[0];
    say(out.why, buf, "CEngineClient slot %d, engine2+0x%llX", out.slot, (unsigned long long)(out.fn - m.base));
    return out;
}

bool command(bool team, std::string_view text, char* out, size_t n) {
    std::string clean;
    for (unsigned char c : text) {
        if (c < 0x20 || c == 0x7F) continue;
        clean += c == '"' ? '\'' : c == ';' ? ',' : (char)c;
    }
    const size_t a = clean.find_first_not_of(' ');
    if (a == std::string::npos) return false;
    clean = clean.substr(a, clean.find_last_not_of(' ') - a + 1);
    if (clean.size() > kMaxText) {
        size_t cut = kMaxText;
        while (cut > 0 && ((unsigned char)clean[cut] & 0xC0) == 0x80) --cut;   // not inside a character
        clean.resize(cut);
    }
    if (clean.empty()) return false;
    const int w = snprintf(out, n, "%s \"%s\"", team ? "say_team" : "say", clean.c_str());
    return w > 0 && (size_t)w < n;
}

bool post(bool team, std::string_view text) {
    if (!g_fn.load(std::memory_order_acquire)) return false;
    char line[kMaxText + 16];
    if (!command(team, text, line, sizeof line)) return false;
    std::lock_guard lock(g_mu);
    if ((int)g_lines.size() >= kQueue) return false;
    g_lines.push_back({line, now()});
    return true;
}

void find() {
    if (g_searched.load()) return;
    const mem::Module m = mem::module("engine2.dll");
    void* self = engine::interface("engine2.dll", kInterface);
    if (!m || !self) return;   // not loaded yet: asked again next tick
    const Found f = locate(m);
    const bool ours = f && mem::rv<uintptr_t>((uintptr_t)self) == f.vtable;
    if (f && !ours) snprintf(g_status, sizeof g_status, "%s isn't a CEngineClient", kInterface);
    else snprintf(g_status, sizeof g_status, "%s", f.why);
    if (ours) {
        g_self = self;
        g_fn.store(f.fn, std::memory_order_release);
        GK_INFO("[chat] %s", g_status);
    } else GK_WARN("[chat] not used: %s. Scripts can't send chat.", g_status);
    p_chat.set("%s", g_status);
    g_searched = true;
}

bool searched() { return g_searched.load(); }
bool usable() { return g_fn.load(std::memory_order_acquire) != 0; }
const char* status() { return g_status; }

} // namespace gk::game::chat
