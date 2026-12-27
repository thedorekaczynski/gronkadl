#include "game/netmsg.h"
#include "core/log.h"
#include "core/clock.h"
#include "game/engine.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace gk::game::netmsg {
namespace {

struct KnownInfo {
    const char* file;
    const char* enum_name;
    const char* value;
    const char* message;
};
constexpr KnownInfo kKnown[] = {
    {"citadel_gameevents.proto", "ECitadelGameEvents", "GE_FireBullets", "CMsgFireBullets"},
    {"citadel_gameevents.proto", "ECitadelGameEvents", "GE_RemoveBullet", "CMsgRemoveBullet"},
    {"citadel_usermessages.proto", "CitadelUserMessageIds", "k_EUserMsg_MeleeHit", "CCitadelUserMessage_MeleeHit"},
    {"citadel_usermessages.proto", "CitadelUserMessageIds", "k_EUserMsg_AbilityNotify", "CCitadelUserMsg_AbilityNotify"},
    {"citadel_usermessages.proto", "CitadelUserMessageIds", "k_EUserMsg_ImportantAbilityUsed",
     "CCitadelUserMessage_ImportantAbilityUsed"},
    {"citadel_usermessages.proto", "CitadelUserMessageIds", "k_EUserMsg_AbilityInterrupted",
     "CCitadelUserMsg_AbilityInterrupted"},
    {"citadel_usermessages.proto", "CitadelUserMessageIds", "k_EUserMsg_Damage", "CCitadelUserMessage_Damage"},
    {"gameevents.proto", "EBaseGameEvents", "GE_SosStartSoundEvent", "CMsgSosStartSoundEvent"},
    {"usermessages.proto", "EBaseUserMessages", "UM_ParticleManager", "CUserMsg_ParticleManager"},
    {"citadel_usermessages.proto", "CitadelUserMessageIds", "k_EUserMsg_MapLine", "CCitadelUserMsg_MapLine"},
};
static_assert(std::size(kKnown) == (size_t)Known::Count, "one entry per Known message");

constexpr const char* kFiles[] = {"citadel_gameevents.proto", "citadel_usermessages.proto",
                                  "networkbasetypes.proto", "gameevents.proto", "usermessages.proto"};
constexpr int kSlotsMax = 256;
constexpr size_t kBodyMax = 0x4000;

int32_t i32_at(const uint8_t* p) {
    int32_t v;
    memcpy(&v, p, 4);
    return v;
}

// A function's bytes, up to `max`, by its unwind entry (or `fallback` bytes
// for a leaf with none).
size_t body(mem::Module m, uintptr_t fn, uint8_t* out, size_t max, size_t fallback = 0x100) {
    size_t n = mem::function_size(m, fn);
    const bool leaf = !n;
    if (leaf) n = fallback;
    if (n > max) n = max;
    if (!mem::read(fn, out, n)) return 0;
    // A leaf has no unwind entry: it ends at its padding (a ret then int3s,
    // or int3s), not in the next function.
    if (leaf)
        for (size_t i = 0; i + 1 < n; ++i)
            if ((out[i] == 0xC3 || out[i] == 0xCC) && out[i + 1] == 0xCC) return out[i] == 0xC3 ? i + 1 : i;
    return n;
}

// `lea rbx, [rcx + disp32]` in the first bytes: the displacement, or 0.
int32_t lea_rbx_rcx(const uint8_t* b, size_t n) {
    for (size_t i = 0; i + 7 <= n && i < 0x30; ++i)
        if (b[i] == 0x48 && b[i + 1] == 0x8D && b[i + 2] == 0x99) return i32_at(b + i + 3);
    return 0;
}
bool has(const uint8_t* b, size_t n, const uint8_t* pat, size_t k) {
    for (size_t i = 0; i + k <= n; ++i)
        if (memcmp(b + i, pat, k) == 0) return true;
    return false;
}
// `dec dword ptr [rbx + disp32]`: each displacement into `out`.
int dec_rbx(const uint8_t* b, size_t n, int32_t* out, int max) {
    int k = 0;
    for (size_t i = 0; i + 6 <= n; ++i)
        if (b[i] == 0xFF && b[i + 1] == 0x8B && k < max) out[k++] = i32_at(b + i + 2);
    return k;
}

// ---- runtime state ----
std::atomic<bool> g_searched{false}, g_usable{false};
char g_status[192] = "not searched";
Shapes g_shapes;
Ids g_ids;
struct Descriptors {
    pb::StoredFile files[std::size(kFiles)];
    Ids load(mem::Module client) {
        Ids out;
        for (int& id : out.id) id = -1;
        for (size_t i = 0; i < std::size(kFiles); ++i) {
            files[i].assign(pb::file(client, kFiles[i]));
            const auto f = files[i].view();
            if (!f) continue;
            for (size_t k = 0; k < std::size(kKnown); ++k) {
                const auto& info = kKnown[k];
                if (!strcmp(kFiles[i], info.file)) pb::enum_value(f, info.enum_name, info.value, out.id[k]);
            }
        }
        return out;
    }
};
Descriptors g_descriptors;

// The game's main thread only (offer() checks).
struct VtMsg { uintptr_t vt; int id; int proto; int8_t known; };     // known: -1 none, -2 not a message
struct VtPb { uintptr_t vt; uintptr_t size_fn, write_fn; bool ok; };
VtMsg g_msgs[1024];
VtPb g_pbs[256];
// Processing a second channel can run another callback before the first
// subscriber list finishes reading its bytes.
using Buffer = uint8_t[1 << 16];
Buffer g_buffers[4];
unsigned g_depth = 0;
DWORD g_thread = 0;

std::atomic<long> g_offered{0}, g_read{0}, g_refused{0};
std::atomic<long> g_by_known[(int)Known::Count];
std::atomic<const char*> g_refusal{""};

// How many of each message id were offered (the main thread writes, anyone
// reads): what a match sends, for the Developer page.
struct IdCount { std::atomic<int> id{-1}; std::atomic<long> n{0}; };
IdCount g_id_counts[128];

void count_id(int id) {
    for (IdCount& c : g_id_counts) {
        const int have = c.id.load(std::memory_order_relaxed);
        if (have == id) { c.n.fetch_add(1, std::memory_order_relaxed); return; }
        if (have < 0) {
            c.n.store(1, std::memory_order_relaxed);
            c.id.store(id, std::memory_order_release);
            return;
        }
    }
}

void refuse(const char* why) {
    g_refused.fetch_add(1, std::memory_order_relaxed);
    g_refusal.store(why, std::memory_order_relaxed);
}

size_t slot_of(uintptr_t vt, size_t n) { return (size_t)((vt >> 3) * 0x9E3779B97F4A7C15ull >> 40) % n; }

uintptr_t entry(uintptr_t vt, int slot) { return mem::rv<uintptr_t>(vt + 8ull * slot); }

const VtMsg* message_info(uintptr_t vt) {
    size_t at = slot_of(vt, std::size(g_msgs));
    for (size_t probe = 0; probe < std::size(g_msgs); ++probe, at = (at + 1) % std::size(g_msgs)) {
        VtMsg& e = g_msgs[at];
        if (e.vt == vt) return &e;
        if (e.vt) continue;
        e = {vt, -1, 0, -2};
        uint8_t s5[8] = {}, s1[24] = {};
        int id = -1, off = 0;
        if (mem::read(entry(vt, 5), s5, sizeof s5) && mem::read(entry(vt, 1), s1, sizeof s1) &&
            message_shape(s5, sizeof s5, s1, sizeof s1, id, off)) {
            e.id = id;
            e.proto = off;
            e.known = -1;
            for (int k = 0; k < (int)Known::Count; ++k)
                if (g_ids.id[k] == id) e.known = (int8_t)k;
        }
        return &e;
    }
    return nullptr;   // full: more message classes than any build has
}

const VtPb* protobuf_info(uintptr_t vt) {
    size_t at = slot_of(vt, std::size(g_pbs));
    for (size_t probe = 0; probe < std::size(g_pbs); ++probe, at = (at + 1) % std::size(g_pbs)) {
        VtPb& e = g_pbs[at];
        if (e.vt == vt) return &e;
        if (e.vt) continue;
        e = {vt, 0, 0, false};
        uint8_t s8[8] = {}, s14[8] = {};
        if (mem::read(entry(vt, 8), s8, sizeof s8) && mem::read(entry(vt, 14), s14, sizeof s14) &&
            cached_size_field(s8, sizeof s8, s14, sizeof s14) > 0) {
            e.size_fn = entry(vt, 7);
            e.write_fn = entry(vt, 11);
            e.ok = e.size_fn && e.write_fn;
        }
        return &e;
    }
    return nullptr;
}

// The protobuf at `proto` written out into buffer: its size, -1 on failure, -2 if too large.
int write_out(uintptr_t proto, const VtPb& p, Buffer& buffer) {
    void* r = nullptr;
    if (!engine::call3(p.size_fn, (void*)proto, nullptr, nullptr, &r)) return -1;
    const size_t size = (size_t)r;
    if (size > sizeof buffer - 64) return -2;
    // EpsCopyOutputStream for an array: its end pointer first, no stream,
    // the rest zero. Its slop region is never reached with the exact size.
    alignas(16) uint8_t stream[0x80] = {};
    uint8_t* end = buffer + size;
    memcpy(stream, &end, sizeof end);
    if (!engine::call3(p.write_fn, (void*)proto, buffer, stream, &r)) return -1;
    if ((uint8_t*)r != end || !pb::valid(buffer, size)) return -1;
    return (int)size;
}

struct Filter {
    virtual bool filter(void* message, void* channel);
};
bool Filter::filter(void* message, void*) {
    __try { offer(message); }
    __except (EXCEPTION_EXECUTE_HANDLER) { refuse("a fault while reading a message"); }
    return false;   // never takes a message: the game handles every one as before
}
Filter g_filter;

} // namespace

const char* name(Known k) { return (int)k < (int)Known::Count ? kKnown[(int)k].value : "?"; }
const char* message_of(Known k) { return (int)k < (int)Known::Count ? kKnown[(int)k].message : "?"; }
const char* file_of(Known k) { return (int)k < (int)Known::Count ? kKnown[(int)k].file : "?"; }

bool Ids::any() const {
    for (int v : id)
        if (v >= 0) return true;
    return false;
}

Shapes locate(mem::Module m) {
    Shapes s;
    const auto fail = [&](const char* fmt, auto... a) {
        Shapes f;
        snprintf(f.why, sizeof f.why, fmt, a...);
        return f;
    };
    if (!m) return fail("networksystem.dll isn't loaded");
    const uintptr_t vt = mem::rtti_vtable(m, ".?AVCNetChan@@", 0);
    if (!vt) return fail("CNetChan's vtable isn't in networksystem.dll");
    static uintptr_t fn[kSlotsMax];
    int n = 0;
    for (; n < kSlotsMax; ++n) {
        const uintptr_t e = mem::image_address(m, entry(vt, n));
        if (!e || !mem::is_code(m, e)) break;
        fn[n] = e;
    }
    // ProcessMessages: the slot whose function names itself for the profiler.
    const uintptr_t str = mem::find_string(m, "CNetChan::ProcessMessages");
    if (!str) return fail("the name \"CNetChan::ProcessMessages\" isn't in networksystem.dll");
    uintptr_t refs[8];
    const int nr = mem::lea_refs(m, str, refs, 8);
    int process = -1;
    for (int r = 0; r < nr && r < 8; ++r) {
        const uintptr_t start = mem::function_start(m, refs[r]);
        for (int i = 0; i < n; ++i)
            if (fn[i] == start) {
                if (process >= 0 && process != i) return fail("two CNetChan slots name ProcessMessages");
                process = i;
            }
    }
    if (process < 0) return fail("no CNetChan slot is ProcessMessages (%d slots, %d uses of its name)", n, nr);
    static uint8_t b[kBodyMax];
    const size_t pn = body(m, fn[process], b, sizeof b);
    // Install and Uninstall: a push at [rcx + X] (lea rbx, [rcx + X], then
    // inc dword ptr [rbx]) and a pull from it (dec dword ptr [rbx + X]), X
    // read by ProcessMessages too.
    static const uint8_t kIncRbx[] = {0xFF, 0x03};
    static int32_t pushes[kSlotsMax], pulls[kSlotsMax][8];
    static int npulls[kSlotsMax];
    for (int i = 0; i < n; ++i) {
        uint8_t c[0x400];
        const size_t cn = body(m, fn[i], c, sizeof c);
        const int32_t x = lea_rbx_rcx(c, cn);
        pushes[i] = x > 0 && has(c, cn, kIncRbx, sizeof kIncRbx) ? x : 0;
        npulls[i] = dec_rbx(c, cn, pulls[i], 8);
    }
    int install = -1, uninstall = -1;
    int32_t at = 0;
    for (int i = 0; i < n; ++i) {
        if (!pushes[i] || !mem::reads_disp(b, pn, pushes[i])) continue;
        for (int j = 0; j < n; ++j) {
            for (int q = 0; q < npulls[j] && q < 8; ++q)
                if (pulls[j][q] == pushes[i]) {
                    if (install >= 0 && (install != i || uninstall != j))
                        return fail("more than one pair of slots adds and removes a channel's filters (%d/%d, %d/%d)",
                                    install, uninstall, i, j);
                    install = i;
                    uninstall = j;
                    at = pushes[i];
                }
        }
    }
    if (install < 0) return fail("no CNetChan slots add and remove the filters ProcessMessages runs");
    s.process = fn[process];
    s.install = install;
    s.uninstall = uninstall;
    s.filters = at;
    snprintf(s.why, sizeof s.why, "ProcessMessages slot %d at +0x%llX; filters at +0x%X, added by slot %d, removed by %d",
             process, (unsigned long long)(s.process - m.base), (unsigned)at, install, uninstall);
    return s;
}

Ids ids(mem::Module client) { return Descriptors{}.load(client); }

bool message_shape(const uint8_t* s5, size_t n5, const uint8_t* s1, size_t n1, int& id, int& proto_offset) {
    // Slot 5: mov eax, imm32; ret.
    if (n5 < 6 || s5[0] != 0xB8 || s5[5] != 0xC3) return false;
    // Slot 1: xor edx, edx; lea rax, [rcx + off]; test rcx, rcx; cmove rax, rdx; ret.
    static const uint8_t kTail[] = {0x48, 0x85, 0xC9, 0x48, 0x0F, 0x44, 0xC2, 0xC3};
    if (n1 < 6 || s1[0] != 0x33 || s1[1] != 0xD2 || s1[2] != 0x48 || s1[3] != 0x8D) return false;
    int off = 0;
    size_t tail = 0;
    if (s1[4] == 0x41) { off = (int8_t)s1[5]; tail = 6; }
    else if (s1[4] == 0x81 && n1 >= 9) { off = i32_at(s1 + 5); tail = 9; }
    else return false;
    if (n1 < tail + sizeof kTail || memcmp(s1 + tail, kTail, sizeof kTail) != 0 || off <= 0) return false;
    id = i32_at(s5 + 1);
    proto_offset = off;
    return true;
}

int cached_size_field(const uint8_t* s8, size_t n8, const uint8_t* s14, size_t n14) {
    // Slot 8: mov eax, [rcx + X]; ret. Slot 14: mov [rcx + X], edx; ret.
    int get = -1, set = -1;
    if (n8 >= 4 && s8[0] == 0x8B && s8[1] == 0x41 && s8[3] == 0xC3) get = s8[2];
    else if (n8 >= 7 && s8[0] == 0x8B && s8[1] == 0x81 && s8[6] == 0xC3) get = i32_at(s8 + 2);
    if (n14 >= 4 && s14[0] == 0x89 && s14[1] == 0x51 && s14[3] == 0xC3) set = s14[2];
    else if (n14 >= 7 && s14[0] == 0x89 && s14[1] == 0x91 && s14[6] == 0xC3) set = i32_at(s14 + 2);
    return get > 0 && get == set ? get : -1;
}

void find(mem::Module client) {
    if (g_searched.load()) return;
    g_shapes = locate(mem::module("networksystem.dll"));
    g_ids = g_descriptors.load(client);
    if (!g_shapes.ok()) {
        snprintf(g_status, sizeof g_status, "%s", g_shapes.why);
        GK_WARN("[net] received messages not read: %s", g_status);
    } else if (!g_ids.any()) {
        snprintf(g_status, sizeof g_status, "none of the message ids is in client.dll's descriptors");
        GK_WARN("[net] received messages not read: %s", g_status);
    } else {
        char missing[96] = "";
        for (int k = 0; k < (int)Known::Count; ++k)
            if (g_ids.id[k] < 0) {
                const size_t l = strlen(missing);
                snprintf(missing + l, sizeof missing - l, "%s%s", l ? ", " : "", kKnown[k].value);
            }
        snprintf(g_status, sizeof g_status, "%s%s%s", g_shapes.why, *missing ? "; not in the game: " : "", missing);
        GK_INFO("[net] %s", g_status);
        // Publish the descriptor copies before the first subscriber can
        // cache field numbers. The installer observes searched() last.
        g_usable.store(true, std::memory_order_release);
    }
    g_searched = true;
}

bool searched() { return g_searched.load(); }
bool usable() { return g_usable.load(std::memory_order_acquire); }
const char* status() { return g_status; }
const Shapes& shapes() { return g_shapes; }

pb::File proto(const char* name) {
    if (!usable() && !searched()) return {};
    for (size_t i = 0; i < std::size(kFiles); ++i)
        if (strcmp(kFiles[i], name) == 0) return g_descriptors.files[i].view();
    return {};
}

void* filter() { return &g_filter; }

void offer(void* message) {
    g_offered.fetch_add(1, std::memory_order_relaxed);
    if (!message || !usable()) return;
    const DWORD t = GetCurrentThreadId();
    if (!g_thread) g_thread = t;
    if (t != g_thread) return refuse("offered on a second thread");
    const VtMsg* v = message_info(mem::rv<uintptr_t>((uintptr_t)message));
    if (v && v->id >= 0) count_id(v->id);
    if (!v || v->known < 0) return;
    const double received = now();
    const uintptr_t proto = (uintptr_t)message + v->proto;
    const VtPb* p = protobuf_info(mem::rv<uintptr_t>(proto));
    if (!p || !p->ok) return refuse("a message's protobuf isn't protobuf 3.21's Message");
    if (g_depth >= std::size(g_buffers)) return refuse("too many nested message callbacks");
    Buffer& buffer = g_buffers[g_depth++];
    __try {
        const int size = write_out(proto, *p, buffer);
        if (size == -2) return refuse("message exceeds the read buffer");
        if (size < 0) return refuse("a message didn't write out to its own size");
        g_read.fetch_add(1, std::memory_order_relaxed);
        g_by_known[v->known].fetch_add(1, std::memory_order_relaxed);
        on_message.emit(Message{(Known)v->known, v->id, buffer, (uint32_t)size, received});
    } __finally {
        --g_depth;
    }
}

int seen(Seen* out, int max) {
    int n = 0;
    for (const IdCount& c : g_id_counts) {
        const int id = c.id.load(std::memory_order_acquire);
        if (id < 0) break;
        if (n < max) out[n++] = {id, c.n.load(std::memory_order_relaxed)};
    }
    return n;
}

Counts counts() {
    Counts c{};
    c.offered = g_offered.load(std::memory_order_relaxed);
    c.read = g_read.load(std::memory_order_relaxed);
    c.refused = g_refused.load(std::memory_order_relaxed);
    for (int k = 0; k < (int)Known::Count; ++k) c.by_known[k] = g_by_known[k].load(std::memory_order_relaxed);
    snprintf(c.last_refusal, sizeof c.last_refusal, "%s", g_refusal.load(std::memory_order_relaxed));
    return c;
}

} // namespace gk::game::netmsg
