#include "game/chat.h"
#include "core/clock.h"
#include "core/log.h"
#include "game/command.h"
#include "game/engine.h"
#include "game/layout.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>

namespace gk::game::chat {
namespace {

std::atomic<bool> g_searched{false};
std::atomic<uintptr_t> g_fn{0};
uintptr_t g_gc = 0;
int g_slot = -1;
char g_status[160] = "not searched";

struct Line { std::string text; bool team; double at; };
std::mutex g_mu;
std::deque<Line> g_lines;
double g_sent_at = -1e9;
int g_sent = 0, g_failed = 0, g_no_target = 0;
Probe p_chat{"Game", "Chat"};

// The target the send compares the channel's against, from the same call.
bool target(uint64_t& out) {
    void* gc = (void*)mem::rv<uintptr_t>(g_gc);
    void* r = nullptr;
    if (!gc || !engine::vcall(gc, g_slot, nullptr, nullptr, &r)) return false;
    out = (uint64_t)(uintptr_t)r;
    return out != 0;
}

void send(Command&) {
    const uintptr_t fn = g_fn.load(std::memory_order_acquire);
    if (!fn) return;
    const double t = now();
    if (t - g_sent_at < kEvery) return;
    Line line;
    {
        std::lock_guard lock(g_mu);
        while (!g_lines.empty() && t - g_lines.front().at > kStale) g_lines.pop_front();
        if (g_lines.empty()) return;
        line = std::move(g_lines.front());
        g_lines.pop_front();
    }
    g_sent_at = t;
    uint64_t to = 0;
    if (!target(to)) {
        ++g_no_target;   // no session yet: the send would drop it
    } else {
        uint8_t ch[16];
        channel(line.team, to, ch);
        void* r = nullptr;
        if (engine::call3(fn, nullptr, ch, (void*)line.text.c_str(), &r)) ++g_sent;
        else {
            ++g_failed;
            GK_WARN("[chat] the chat send faulted; chat is off");
            g_fn = 0;
        }
    }
    p_chat.set("%s; %d sent, %d failed, %d without a session", g_status, g_sent, g_failed, g_no_target);
}
GK_SUBSCRIBE(on_command, send, ev::order::late + 20);

} // namespace

bool clean(std::string_view text, std::string& out) {
    out.clear();
    for (unsigned char c : text)
        if (c >= 0x20 && c != 0x7F) out += (char)c;
    const size_t a = out.find_first_not_of(' ');
    if (a == std::string::npos) { out.clear(); return false; }
    out = out.substr(a, out.find_last_not_of(' ') - a + 1);
    if (out.size() > kMaxText) {
        size_t cut = kMaxText;
        while (cut > 0 && ((unsigned char)out[cut] & 0xC0) == 0x80) --cut;   // not inside a character
        out.resize(cut);
    }
    return !out.empty();
}

void channel(bool team, uint64_t target, uint8_t (&out)[16]) {
    std::memset(out, 0, sizeof out);
    const uint32_t type = team ? kTeam : kEveryone;
    std::memcpy(out, &type, sizeof type);
    std::memcpy(out + 8, &target, sizeof target);
}

Send locate_send(mem::Module client) {
    Send out;
    static char buf[160];
    int found = 0;
    const uintptr_t fn = client ? mem::scan_unique(client, layout::kChatSendSig, &found) : 0;
    if (!fn) {
        snprintf(buf, sizeof buf, found > 1 ? "the chat send's opening matches %d places" : "the chat send's opening isn't in client.dll",
                 found);
        out.why = buf;
        return out;
    }
    for (const char* mark : layout::kChatSendMarks)
        if (!mem::find_in(fn, layout::kChatSendBody, mark)) {
            snprintf(buf, sizeof buf, "the chat send at client+0x%llX lacks %s", (unsigned long long)(fn - client.base), mark);
            out.why = buf;
            return out;
        }
    // mov rcx,[rip+gc]; mov rax,[rcx]; call [rax+slot]
    const uintptr_t at = mem::find_in(fn, layout::kChatSendBody, layout::kChatTargetCall);
    if (!at) {
        snprintf(buf, sizeof buf, "the chat send has no target call");
        out.why = buf;
        return out;
    }
    const int32_t disp = mem::rv<int32_t>(at + 3);
    const int32_t off = mem::rv<int32_t>(at + 12);
    const uintptr_t gc = at + 7 + disp;
    if (gc < client.base || gc >= client.base + client.size || off <= 0 || off % 8 || off > 0x2000) {
        snprintf(buf, sizeof buf, "the chat send's target call doesn't read as one (global +0x%llX, slot offset 0x%X)",
                 (unsigned long long)(gc - client.base), off);
        out.why = buf;
        return out;
    }
    out.fn = fn;
    out.gc = gc;
    out.slot = off / 8;
    snprintf(buf, sizeof buf, "client+0x%llX, the target from [client+0x%llX] slot %d", (unsigned long long)(fn - client.base),
             (unsigned long long)(gc - client.base), out.slot);
    out.why = buf;
    return out;
}

bool post(bool team, std::string_view text) {
    if (!g_fn.load(std::memory_order_acquire)) return false;
    std::string line;
    if (!clean(text, line)) return false;
    std::lock_guard lock(g_mu);
    if ((int)g_lines.size() >= kQueue) return false;
    g_lines.push_back({std::move(line), team, now()});
    return true;
}

void find() {
    if (g_searched.load()) return;
    const mem::Module client = engine::client();
    if (!client) return;   // not loaded yet: asked again next tick
    const Send f = locate_send(client);
    snprintf(g_status, sizeof g_status, "%s", f.why);
    if (f) {
        g_gc = f.gc;
        g_slot = f.slot;
        g_fn.store(f.fn, std::memory_order_release);
        GK_INFO("[chat] the chat send: %s", g_status);
    } else GK_WARN("[chat] not used: %s. Scripts can't send chat.", g_status);
    p_chat.set("%s", g_status);
    g_searched = true;
}

bool searched() { return g_searched.load(); }
bool usable() { return g_fn.load(std::memory_order_acquire) != 0; }
const char* status() { return g_status; }

} // namespace gk::game::chat
