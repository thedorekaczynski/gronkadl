#include "game/bullet_speed.h"
#include "core/log.h"
#include "game/engine.h"
#include "game/fields.h"
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <span>
#include <vector>

namespace gk::game::bullet_speed {
namespace {
namespace w = fields::weapon_info;

std::atomic<uintptr_t> g_fn{0};
int g_shooter = 0, g_record = 0;     // written before g_fn is published
std::atomic<bool> g_searched{false};
char g_status[192] = "not looked for yet";

// The bullet and message handed to it: zero past every field the resolver
// reads (a whole bullet is 0x3D0; the message fields it reads end at 0x104).
constexpr size_t kBuffer = 0x400;
constexpr size_t kRecordMax = 0x1000;   // a CCitadelWeaponInfo (0x918) fits
constexpr size_t kBodyMax = 0x2000;

// "BulletSpeed" and its NUL; a whole string also has a NUL before it.
constexpr int kName[] = {'B', 'u', 'l', 'l', 'e', 't', 'S', 'p', 'e', 'e', 'd', 0};
// mov r8d, 0xB2: MODIFIER_VALUE_BASE_BULLET_SPEED_OVERRIDE into the
// modifier-value lookup's third argument.
constexpr int kOverride[] = {0x41, 0xB8, 0xB2, 0x00, 0x00, 0x00};
// mov rax,[rcx+R]; movss xmm6,[rax+S]; mov rax,[rcx+R]; movss xmm0,[rax+F]:
// the record pointer R of the bullet (first argument), its speed S and its
// random fraction F.
constexpr int kRecord[] = {0x48, 0x8B, 0x41, -1, 0xF3, 0x0F, 0x10, 0xB0, -1, -1, -1, -1,
                           0x48, 0x8B, 0x41, -1, 0xF3, 0x0F, 0x10, 0x80, -1, -1, -1, -1};
// mov rdi, rcx: the bullet kept in rdi ...
constexpr int kKeep[] = {0x48, 0x8B, 0xF9};
// ... mov edx,[rdi+H]; mov ecx,edx; cmp edx,-1: its shooter handle H, about
// to be looked up.
constexpr int kShooter[] = {0x8B, 0x57, -1, 0x8B, 0xCA, 0x83, 0xFA, 0xFF};

// Where `pat` starts in `b` at or after `from`, or -1.
long find_in(const std::vector<uint8_t>& b, std::span<const int> pat, size_t from = 0) {
    if (b.size() < pat.size()) return -1;
    for (size_t i = from; i + pat.size() <= b.size(); ++i) {
        size_t k = 0;
        while (k < pat.size() && (pat[k] < 0 || b[i + k] == (uint8_t)pat[k])) ++k;
        if (k == pat.size()) return (long)i;
    }
    return -1;
}
int32_t i32(const std::vector<uint8_t>& b, size_t at) {
    int32_t v;
    std::memcpy(&v, &b[at], 4);
    return v;
}

// A lea of any 64-bit register from [rip+disp] that lands on `target`.
bool names(uintptr_t fn, const std::vector<uint8_t>& b, uintptr_t target) {
    for (size_t p = 0; p + 7 <= b.size(); ++p)
        if ((b[p] == 0x48 || b[p] == 0x4C) && b[p + 1] == 0x8D && (b[p + 2] & 0xC7) == 0x05 &&
            fn + p + 7 + (intptr_t)i32(b, p + 3) == target)
            return true;
    return false;
}

void say(char (&to)[192], const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vsnprintf(to, sizeof to, fmt, a);
    va_end(a);
}

} // namespace

Found locate(mem::Module m, int speed_at, int random_at) {
    Found out;
    if (!m) { say(out.why, "no client.dll"); return out; }
    // Every copy of the name (normally one).
    std::vector<uintptr_t> name;
    for (uintptr_t at = mem::scan(m, kName, 0); at && name.size() < 8; at = mem::scan(m, kName, at + 1))
        if (at > m.base && mem::rv<uint8_t>(at - 1) == 0) name.push_back(at);
    if (name.empty()) { say(out.why, "the name \"BulletSpeed\" isn't in client.dll"); return out; }
    // Every function that loads 0xB2 and names it.
    uintptr_t fn = 0;
    int matches = 0;
    std::vector<uint8_t> body;
    uintptr_t last = 0;
    for (uintptr_t at = mem::scan(m, kOverride, 0); at; at = mem::scan(m, kOverride, at + 1)) {
        const uintptr_t start = mem::function_start(m, at);
        if (!start || start == last) continue;
        last = start;
        const size_t n = mem::function_size(m, start);
        if (!n || n > kBodyMax) continue;
        std::vector<uint8_t> b(n);
        if (!mem::read(start, b.data(), n)) continue;
        bool hit = false;
        for (uintptr_t s : name) hit |= names(start, b, s);
        if (!hit) continue;
        if (++matches == 1) { fn = start; body = std::move(b); }
    }
    if (!matches) { say(out.why, "no function both names \"BulletSpeed\" and loads 0xB2"); return out; }
    if (matches > 1) {
        say(out.why, "%d functions name \"BulletSpeed\" and load 0xB2: ambiguous code isn't called", matches);
        return out;
    }
    const auto rel = [&](uintptr_t a) { return (unsigned long long)(a - m.base); };
    // Its reads, from its own code.
    const long r = find_in(body, kRecord);
    const long keep = find_in(body, kKeep);
    const long s = keep >= 0 ? find_in(body, kShooter, (size_t)keep) : -1;
    if (r < 0 || keep < 0 || s < 0) {
        say(out.why, "client+0x%llX doesn't read a bullet the way it's called here", rel(fn));
        return out;
    }
    const int record = body[r + 3], record2 = body[r + 15], shooter = body[s + 2];
    const int32_t speed = i32(body, r + 8), random = i32(body, r + 20);
    if (record != record2 || speed != speed_at || random != random_at || shooter >= record ||
        (size_t)record + 8 > kBuffer || random_at < 0 || speed_at < 0 || (size_t)random_at + 4 > kRecordMax ||
        (size_t)speed_at + 4 > kRecordMax) {
        say(out.why, "client+0x%llX reads the record at +0x%X and +0x%X (the schema: +0x%X, +0x%X), the shooter at +0x%X",
            rel(fn), speed, random, speed_at, random_at, shooter);
        return out;
    }
    out.fn = fn;
    out.shooter = shooter;
    out.record = record;
    say(out.why, "client+0x%llX: shooter at +0x%X, record at +0x%X", rel(fn), shooter, record);
    return out;
}

void find(mem::Module m) {
    if (g_searched.load()) return;
    if (!w::speed.usable() || !w::speed_random.usable()) {
        say(g_status, "the record's speed fields aren't in the schema");
        g_searched = true;
        return;
    }
    const Found f = locate(m, w::speed.get(), w::speed_random.get());
    std::memcpy(g_status, f.why, sizeof g_status);
    if (f) {
        g_shooter = f.shooter;
        g_record = f.record;
        g_fn.store(f.fn, std::memory_order_release);
        GK_INFO("[bullet speed] resolver at %s", f.why);
    } else GK_WARN("[bullet speed] not used: %s. Aim leads with the weapon's own bullet speed.", f.why);
    g_searched = true;
}

bool searched() { return g_searched.load(); }
const char* status() { return g_status; }

bool resolve(uint32_t shooter, float base, float& out) {
    const uintptr_t fn = g_fn.load(std::memory_order_acquire);
    if (!fn || !std::isfinite(base) || base <= 0 || shooter == 0xFFFFFFFF) return false;
    alignas(16) uint8_t bullet[kBuffer]{}, message[kBuffer]{}, record[kRecordMax]{};
    const uintptr_t rec = (uintptr_t)record;
    std::memcpy(bullet + g_shooter, &shooter, sizeof shooter);
    std::memcpy(bullet + g_record, &rec, sizeof rec);
    std::memcpy(record + w::speed.get(), &base, sizeof base);   // the random fraction stays 0: no draw
    float v = 0;
    if (!engine::call_float(fn, bullet, message, v) || !std::isfinite(v) || v <= 0 || v > 1e6f) return false;
    out = v;
    return true;
}

} // namespace gk::game::bullet_speed
