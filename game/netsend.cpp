#include "game/netsend.h"
#include "core/clock.h"
#include "core/log.h"
#include "game/command.h"
#include "game/engine.h"
#include "game/layout.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <vector>

namespace gk::game::netsend {
namespace {
namespace L = layout;

void say(char (&to)[160], const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vsnprintf(to, sizeof to, fmt, a);
    va_end(a);
}

unsigned long long rel(mem::Module m, uintptr_t at) { return (unsigned long long)(at - m.base); }

// Slot `i` of a vtable in `m`: the function it names, or 0.
uintptr_t slot(mem::Module m, uintptr_t vt, int i) { return mem::image_address(m, mem::rv<uintptr_t>(vt + 8 * (uintptr_t)i)); }

bool inside(mem::Module m, uintptr_t at) { return at >= m.base && at < m.base + m.size; }

// ---- state ----
std::atomic<bool> g_searched{false};
std::atomic<bool> g_ok{false};
uintptr_t g_parse = 0;     // set before g_ok, read after it
uintptr_t g_global = 0;
int g_slot = -1;
char g_status[200] = "not searched";

struct Entry {
    char name[96]{};
    Type type;
};
struct Item {
    int type = -1;
    int group = 1;   // the first of a group: how many go with it (itself included); the rest 0
    uint32_t size = 0;
    double at = 0;
    uint8_t bytes[kMaxBytes];
};
std::mutex g_mu;   // the table and the queue
Entry g_types[kTypes];
int g_ntypes = 0;
std::deque<Item> g_queue;
Counts g_counts;
Probe p_send{"Game", "Client messages"};

// The entry for `message`, under g_mu; null when it was never looked for.
Entry* entry(const char* message) {
    for (int i = 0; i < g_ntypes; ++i)
        if (std::strcmp(g_types[i].name, message) == 0) return &g_types[i];
    return nullptr;
}

void report() {
    Counts c;
    {
        std::lock_guard lock(g_mu);
        c = g_counts;
    }
    p_send.set("%s; %ld queued, %ld sent, %ld failed, %ld waited too long, %ld refused", g_status, c.queued, c.sent,
               c.failed, c.stale, c.refused);
}

// One message out: built by its factory, filled, posted, destroyed. Fault:
// a guarded call into the game faulted (the sender turns off).
enum class Sent { Ok, Refused, Fault };
Sent send_one(void* events, const Type& t, const Item& it) {
    void* msg = nullptr;
    if (!engine::call3(t.factory, nullptr, nullptr, nullptr, &msg)) return Sent::Fault;
    if (!msg) return Sent::Refused;
    Sent out = Sent::Ok;
    void* proto = nullptr;
    void* binding = nullptr;
    void* r = nullptr;
    if (!engine::vcall(msg, L::kNetMsgSlotProto, nullptr, nullptr, &proto)) out = Sent::Fault;
    else if (!proto) out = Sent::Refused;
    else if (!engine::call3(g_parse, proto, (void*)it.bytes, (void*)(uintptr_t)it.size, &r)) out = Sent::Fault;
    else if (!((uintptr_t)r & 0xFF)) out = Sent::Refused;   // the bytes don't parse as this message
    else if (!engine::vcall(msg, L::kNetMsgSlotBinding, nullptr, nullptr, &binding)) out = Sent::Fault;
    else if (!binding) out = Sent::Refused;
    else {
        // PostEventAbstract(slot 0, true, 0 clients, no list, binding, message, size, buffer type 0xFF)
        void* const a[8] = {(void*)0, (void*)1, (void*)0, nullptr, binding, msg, (void*)(uintptr_t)t.size, (void*)0xFF};
        if (!engine::vcall8(events, g_slot, a, &r)) out = Sent::Fault;
    }
    if (!engine::vcall(msg, L::kNetMsgSlotDelete, (void*)1, nullptr, &r)) out = Sent::Fault;
    return out;
}

// The game's main thread, as it builds a command.
void flush(Command&) {
    if (!g_ok.load(std::memory_order_acquire)) return;
    const double t = now();
    Item items[kPerCommand];
    Type types[kPerCommand];
    int n = 0;
    {
        std::lock_guard lock(g_mu);
        while (!g_queue.empty() && t - g_queue.front().at > kStale) {
            g_queue.pop_front();
            ++g_counts.stale;
        }
        // whole groups only (a group's items are queued together, so they are all here)
        while (!g_queue.empty() && n + std::max(1, g_queue.front().group) <= kPerCommand) {
            const int take = std::max(1, g_queue.front().group);
            for (int k = 0; k < take && !g_queue.empty(); ++k) {
                items[n] = g_queue.front();
                types[n] = g_types[items[n].type].type;
                g_queue.pop_front();
                ++n;
            }
        }
    }
    if (!n) return;
    void* events = (void*)mem::rv<uintptr_t>(g_global);
    int sent = 0, refused = 0;
    bool fault = !events;
    for (int i = 0; i < n && !fault; ++i) {
        const Sent s = send_one(events, types[i], items[i]);
        if (s == Sent::Ok) ++sent;
        else if (s == Sent::Refused) ++refused;
        else fault = true;
    }
    {
        std::lock_guard lock(g_mu);
        g_counts.sent += sent;
        g_counts.failed += n - sent - refused;
        g_counts.refused += refused;
    }
    if (fault) {
        g_ok = false;
        snprintf(g_status, sizeof g_status, "off: a call into the game faulted");
        GK_WARN("[netsend] a call into the game faulted while sending; client messages are off");
    }
    report();
}
GK_SUBSCRIBE(on_command, flush, ev::order::late + 21);

} // namespace

Type locate_type(mem::Module m, const char* message) {
    Type t;
    if (!m) { say(t.why, "no client.dll"); return t; }
    if (!message || !*message || std::strlen(message) > 80) { say(t.why, "no message name"); return t; }
    char mangled[100];
    snprintf(mangled, sizeof mangled, ".?AV%s_t@@", message);
    const uintptr_t vt = mem::rtti_vtable(m, mangled, 0);
    if (!vt) { say(t.why, "no %s_t class in client.dll", message); return t; }
    // slot 5: mov eax,id; ret
    const uintptr_t id_fn = slot(m, vt, L::kNetMsgSlotId);
    uint8_t b[6]{};
    if (!id_fn || !mem::read(id_fn, b, sizeof b) || b[0] != 0xB8 || b[5] != 0xC3) {
        say(t.why, "%s_t's slot %d doesn't return an id", message, L::kNetMsgSlotId);
        return t;
    }
    int32_t id;
    std::memcpy(&id, b + 1, 4);
    // slot 3 registers it with its factory, passing the same id
    const uintptr_t bind = slot(m, vt, L::kNetMsgSlotBinding);
    const uintptr_t lea = bind ? mem::find_in(bind, L::kNetMsgBindingBody, L::kNetMsgFactoryLea) : 0;
    const uintptr_t factory = lea ? mem::rip(lea, 3, 7) : 0;
    if (!factory || !mem::is_code(m, factory)) {
        say(t.why, "%s_t's binding slot names no factory", message);
        return t;
    }
    char with_id[32];
    snprintf(with_id, sizeof with_id, "BA %02X %02X %02X %02X", b[1], b[2], b[3], b[4]);
    if (!mem::find_in(bind, L::kNetMsgBindingBody, with_id)) {
        say(t.why, "%s_t's binding slot doesn't register id %d", message, id);
        return t;
    }
    const uintptr_t alloc = mem::find_in(factory, L::kNetMsgFactoryHead, L::kNetMsgFactoryAlloc);
    const uint32_t size = alloc ? mem::rv<uint32_t>(alloc + 1) : 0;
    if (!size || size > L::kNetMsgSizeMax) {
        say(t.why, "%s's factory at client+0x%llX doesn't allocate first", message, rel(m, factory));
        return t;
    }
    t.vtable = vt;
    t.factory = factory;
    t.id = id;
    t.size = size;
    say(t.why, "%s: id %d, factory client+0x%llX, %u bytes", message, id, rel(m, factory), size);
    return t;
}

Parse locate_parse(mem::Module m) {
    Parse p;
    if (!m) { say(p.why, "no networksystem.dll"); return p; }
    const uintptr_t vt = mem::rtti_vtable(m, ".?AVCNetworkMessages@@", 0);
    if (!vt) { say(p.why, "no CNetworkMessages in networksystem.dll"); return p; }
    const uintptr_t s = mem::find_string(m, L::kNetParseFailed);
    if (!s) { say(p.why, "networksystem.dll has no \"%s\"", L::kNetParseFailed); return p; }
    uintptr_t refs[8];
    const int n = std::min(mem::lea_refs(m, s, refs, 8), 8);
    if (!n) { say(p.why, "nothing in networksystem.dll names \"%s\"", L::kNetParseFailed); return p; }
    uintptr_t found = 0;
    for (int i = 0; i < n; ++i) {
        const uintptr_t owner = mem::function_start(m, refs[i]);
        bool in_vt = false;
        for (int k = 0; k < L::kNetMessagesSlots && !in_vt; ++k) in_vt = owner && slot(m, vt, k) == owner;
        if (!in_vt) {
            say(p.why, "networksystem+0x%llX names a failed parse outside CNetworkMessages", rel(m, refs[i]));
            return p;
        }
        uintptr_t pick = 0;
        for (uintptr_t at = refs[i] - L::kNetParseBefore; at + 5 <= refs[i]; ++at) {
            if (mem::rv<uint8_t>(at) != 0xE8) continue;
            const uintptr_t target = at + 5 + (intptr_t)mem::rv<int32_t>(at + 1);
            if (!mem::is_code(m, target) || !mem::function_size(m, target)) continue;
            bool clears = true;
            for (const char* mark : L::kNetParseClear) clears = clears && mem::find_in(target, L::kNetParseHead, mark);
            if (!clears) continue;
            if (pick && pick != target) {
                say(p.why, "two parses before networksystem+0x%llX", rel(m, refs[i]));
                return p;
            }
            pick = target;
        }
        if (!pick) { say(p.why, "no parse call before networksystem+0x%llX", rel(m, refs[i])); return p; }
        if (found && found != pick) { say(p.why, "the unserialize's paths call different parses"); return p; }
        found = pick;
    }
    p.fn = found;
    say(p.why, "networksystem+0x%llX, from %d paths", rel(m, found), n);
    return p;
}

Post locate_post(mem::Module m) {
    Post p;
    if (!m) { say(p.why, "no client.dll"); return p; }
    const uintptr_t vt = mem::rtti_vtable(m, ".?AVCCitadelClientMsg_MapLine_t@@", 0);
    if (!vt) { say(p.why, "no CCitadelClientMsg_MapLine_t in client.dll"); return p; }
    uintptr_t refs[8];
    const int n = std::min(mem::lea_refs(m, vt, refs, 8), 8);
    uintptr_t fn = 0;
    for (int i = 0; i < n; ++i) {
        const uintptr_t s = mem::function_start(m, refs[i]);
        if (!s) continue;
        if (fn && s != fn) { say(p.why, "more than one function builds a MapLine"); return p; }
        fn = s;
    }
    if (!fn) { say(p.why, "nothing builds a MapLine"); return p; }
    const size_t size = mem::function_size(m, fn);
    if (!size || size > L::kNetPostBodyMax) { say(p.why, "the MapLine send at client+0x%llX isn't one function", rel(m, fn)); return p; }
    std::vector<uint8_t> b(size);
    if (!mem::read(fn, b.data(), size)) { say(p.why, "the MapLine send doesn't read"); return p; }
    auto rex_mov = [&](size_t i) { return i + 7 <= size && (b[i] == 0x48 || b[i] == 0x4C) && b[i + 1] == 0x8B; };
    for (size_t i = 0; i + 7 <= size && p.n < Post::kMax; ++i) {
        if (!rex_mov(i) || (b[i + 2] & 0xC7) != 0x05) continue;   // mov r64,[rip+disp32]
        int32_t disp;
        std::memcpy(&disp, &b[i + 3], 4);
        const uintptr_t global = fn + i + 7 + (intptr_t)disp;
        if (!inside(m, global) || mem::is_code(m, global)) continue;
        for (size_t j = i + 7; j < size && j < i + 7 + L::kNetPostReach; ++j) {
            if (!rex_mov(j) || (b[j + 2] & 0xC7) != 0x80) continue;   // mov r64,[rax+disp32]
            int32_t off;
            std::memcpy(&off, &b[j + 3], 4);
            if (off > 0 && off % 8 == 0 && off / 8 < L::kNetPostSlotMax) {
                p.global[p.n] = global;
                p.slot[p.n] = off / 8;
                ++p.n;
            }
            break;
        }
    }
    if (!p.n) say(p.why, "the MapLine send at client+0x%llX reads no slot off a global", rel(m, fn));
    else say(p.why, "the MapLine send at client+0x%llX, %d candidate globals", rel(m, fn), p.n);
    return p;
}

void find() {
    if (g_searched.load()) return;
    const mem::Module client = engine::client();
    const mem::Module ns = mem::module("networksystem.dll");
    if (!client || !ns) return;   // asked again next tick
    g_searched = true;
    void* events = engine::interface("engine2.dll", "GameEventSystemClientV001");
    const Parse parse = locate_parse(ns);
    const Post post = locate_post(client);
    int pick = -1;
    for (int k = 0; k < post.n && events && pick < 0; ++k)
        if (mem::rv<uintptr_t>(post.global[k]) == (uintptr_t)events) pick = k;
    if (!events) snprintf(g_status, sizeof g_status, "off: engine2.dll has no GameEventSystemClientV001");
    else if (!parse) snprintf(g_status, sizeof g_status, "off: %s", parse.why);
    else if (!post) snprintf(g_status, sizeof g_status, "off: %s", post.why);
    else if (pick < 0) snprintf(g_status, sizeof g_status, "off: none of the MapLine send's %d globals holds the event system", post.n);
    else {
        g_parse = parse.fn;
        g_global = post.global[pick];
        g_slot = post.slot[pick];
        snprintf(g_status, sizeof g_status, "parse %s; post: event system slot %d (%s)", parse.why, g_slot, post.why);
        g_ok.store(true, std::memory_order_release);
    }
    if (g_ok.load()) GK_INFO("[netsend] client messages: %s", g_status);
    else GK_WARN("[netsend] client messages %s", g_status);
    report();
}

bool searched() { return g_searched.load(); }
bool usable() { return g_ok.load(std::memory_order_acquire); }

bool want(const char* message) {
    if (!message) return false;
    {
        std::lock_guard lock(g_mu);
        if (const Entry* e = entry(message)) return (bool)e->type;
        if (g_ntypes >= kTypes) return false;
    }
    const mem::Module client = engine::client();
    if (!client) return false;   // not loaded yet: not recorded, asked again
    const Type t = locate_type(client, message);
    if (t) GK_INFO("[netsend] %s", t.why);
    else GK_WARN("[netsend] can't send %s: %s", message, t.why);
    std::lock_guard lock(g_mu);
    if (Entry* e = entry(message)) return (bool)e->type;
    if (g_ntypes >= kTypes) return false;
    Entry& e = g_types[g_ntypes++];
    snprintf(e.name, sizeof e.name, "%s", message);
    e.type = t;
    return (bool)t;
}

bool post(const char* message, const uint8_t* bytes, size_t size) { return post_group(message, &bytes, &size, 1); }

bool post_group(const char* message, const uint8_t* const* bytes, const size_t* sizes, int n) {
    if (!message || !bytes || !sizes || n < 1 || n > kPerCommand || !g_ok.load(std::memory_order_acquire)) return false;
    for (int i = 0; i < n; ++i)
        if ((!bytes[i] && sizes[i]) || sizes[i] > kMaxBytes) return false;
    std::lock_guard lock(g_mu);
    const Entry* e = entry(message);
    if (!e || !e->type || (int)g_queue.size() + n > kQueue) return false;
    const double t = now();
    for (int i = 0; i < n; ++i) {
        Item it;
        it.type = (int)(e - g_types);
        it.group = i == 0 ? n : 0;
        it.size = (uint32_t)sizes[i];
        it.at = t;
        if (sizes[i]) std::memcpy(it.bytes, bytes[i], sizes[i]);
        g_queue.push_back(it);
    }
    g_counts.queued += n;
    return true;
}

Counts counts() {
    std::lock_guard lock(g_mu);
    return g_counts;
}

const char* status() { return g_status; }

} // namespace gk::game::netsend
