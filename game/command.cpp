#include "game/command.h"
#include "game/angles.h"
#include "game/layout.h"
#include <cmath>
#include <cstring>
#include <vector>

namespace gk::game {

namespace {

std::vector<int> bytes_of(const char* ida) {
    std::vector<int> out;
    for (const char* s = ida; *s;) {
        while (*s == ' ') ++s;
        if (!*s) break;
        if (*s == '?') { out.push_back(-1); while (*s == '?') ++s; continue; }
        char* end = nullptr;
        out.push_back((int)strtol(s, &end, 16));
        s = end;
    }
    return out;
}

// Whether the bytes at `at` match the pattern from its first byte.
bool shape_at(uintptr_t at, const char* ida) {
    const std::vector<int> pat = bytes_of(ida);
    uint8_t got[64];
    if (pat.size() > sizeof got || !mem::read(at, got, pat.size())) return false;
    for (size_t i = 0; i < pat.size(); ++i)
        if (pat[i] >= 0 && got[i] != (uint8_t)pat[i]) return false;
    return true;
}

// Whether the pattern (no wildcards) appears anywhere in `body`.
bool contains(const uint8_t* body, size_t n, const char* ida) {
    const std::vector<int> pat = bytes_of(ida);
    for (size_t i = 0; i + pat.size() <= n; ++i) {
        size_t j = 0;
        while (j < pat.size() && body[i + j] == (uint8_t)pat[j]) ++j;
        if (j == pat.size()) return true;
    }
    return false;
}

bool inside(mem::Module m, uintptr_t a) { return a >= m.base && a < m.base + m.size; }

// Direct calls (E8 rel32) in the first `n` bytes of a function, by target.
template <class F> uintptr_t first_call(mem::Module m, uintptr_t fn, size_t n, F accept) {
    std::vector<uint8_t> body(n);
    if (!mem::read(fn, body.data(), n)) return 0;
    for (size_t i = 0; i + 5 <= n; ++i) {
        if (body[i] != 0xE8) continue;
        int32_t rel;
        memcpy(&rel, &body[i + 1], 4);
        const uintptr_t target = fn + i + 5 + (intptr_t)rel;
        if (inside(m, target) && accept(target)) return target;
    }
    return 0;
}

} // namespace

namespace command {

Seam resolve(mem::Module client) {
    Seam s;
    if (!client) { s.why = "no client.dll"; return s; }
    const uintptr_t cm = mem::scan(client, layout::kCreateMoveSig);
    if (!cm) { s.why = "CreateMove's signature isn't in client.dll"; return s; }
    s.create_move = cm;

    const uintptr_t split = first_call(client, cm, 0x80, [](uintptr_t t) { return shape_at(t, layout::kSplitContextShape); });
    if (!split) { s.why = "CreateMove's first call isn't the split-screen table read"; return s; }
    s.split_table = mem::rip(split + layout::kSplitTableLea, 3, 7);

    s.get_user_cmd = first_call(client, cm, 0x180, [](uintptr_t t) {
        uint8_t body[0x60];
        return mem::read(t, body, sizeof body) && contains(body, sizeof body, layout::kGetUserCmdReciprocal) &&
               contains(body, sizeof body, layout::kGetUserCmdModulus) &&
               contains(body, sizeof body, layout::kGetUserCmdStride);
    });
    if (!s.get_user_cmd) { s.why = "no call from CreateMove has GetUserCmd's ring arithmetic"; return s; }

    const uintptr_t call = s.get_user_cmd + layout::kGetUserCmdRingCall;
    if (mem::rv<uint8_t>(call) != 0xE8) { s.why = "GetUserCmd doesn't open with the ring call"; return s; }
    const uintptr_t ring = mem::rip(call, 1, 5);
    if (!inside(client, ring) || !shape_at(ring, layout::kRingBaseShape)) {
        s.why = "the ring base accessor's shape changed";
        return s;
    }
    s.ring_base = ring;
    s.why = "resolved";
    return s;
}

bool press_after_hold(bool& held_back, bool released, bool attack) {
    if (released) {
        held_back = true;
        return false;
    }
    if (!attack) {
        held_back = false;   // you let go during the hold: nothing to give back
        return false;
    }
    if (!held_back) return false;
    held_back = false;
    return true;
}

uintptr_t newest(uintptr_t ring) {
    if (!ring) return 0;
    uintptr_t best = 0;
    uint32_t best_number = 0;
    for (int i = 0; i < layout::kCommandRing; ++i) {
        const uintptr_t at = ring + (uintptr_t)i * layout::kCommandStride;
        uint32_t number = 0;
        if (!mem::read(at + layout::kCommandNumber, &number, sizeof number)) continue;
        if (number > best_number) { best_number = number; best = at; }
    }
    return best;
}

bool bind(uintptr_t entry, Command& c, const char** why) {
    const char* dummy;
    const char*& w = why ? *why : dummy;
    c = {};
    c.entry = entry;
    w = "no command";
    if (!entry || !mem::read(entry + layout::kCommandNumber, &c.number, sizeof c.number) || !c.number) return false;
    uintptr_t base = 0;
    w = "the command's base message is unreadable";
    if (!mem::read(entry + layout::kCommandMessage + layout::kMessageBase, &base, sizeof base) || !base) return false;
    uintptr_t angles = 0, buttons = 0;
    if (!mem::read(base + layout::kBaseClientTick, &c.tick, sizeof c.tick) ||
        !mem::read(base + layout::kBasePawn, &c.pawn, sizeof c.pawn) ||
        !mem::read(base + layout::kBaseViewAngles, &angles, sizeof angles))
        return false;
    mem::read(base + layout::kBaseButtons, &buttons, sizeof buttons);
    float py[2];
    w = "the view angles are unreadable";
    if (!angles || !mem::read(angles + layout::kAnglePitch, py, sizeof py)) return false;
    w = "the view angles aren't plausible";
    if (!std::isfinite(py[0]) || !std::isfinite(py[1]) || std::fabs(py[0]) > 90.5f || std::fabs(py[1]) > 360.5f)
        return false;
    c.pitch = py[0];
    c.yaw = c.bound_yaw = py[1];
    c.angles = angles;
    c.base = base;
    float fl[2];
    if (mem::read(base + layout::kBaseForward, fl, sizeof fl) && std::isfinite(fl[0]) && std::isfinite(fl[1])) {
        c.forward = fl[0];
        c.left = fl[1];
    }
    if (buttons && mem::read(buttons + layout::kButtonWords, &c.buttons, sizeof c.buttons)) c.button_msg = buttons;
    uintptr_t camera = 0;
    float xyz[3];
    if (mem::read(entry + layout::kCommandMessage + layout::kMessageCamera, &camera, sizeof camera) && camera &&
        mem::read(camera + layout::kVectorX, xyz, sizeof xyz) && std::isfinite(xyz[0]) && std::isfinite(xyz[1]) &&
        std::isfinite(xyz[2])) {
        c.eye = {xyz[0], xyz[1], xyz[2]};
        c.has_eye = true;
    }
    w = "bound";
    return true;
}

} // namespace command

bool Command::release_attack() {
    if (!(buttons & 1)) return true;
    if (!writable || !button_msg) return false;
    const uint64_t want = buttons & ~1ull;
    uint64_t back = 0;
    if (!mem::write(button_msg + layout::kButtonWords, &want, sizeof want) ||
        !mem::read(button_msg + layout::kButtonWords, &back, sizeof back) || back != want)
        return false;
    buttons = want;
    released = true;
    return true;
}

namespace {
// Clears `bits` in a uint64 and reads it back.
bool clear_bits(uintptr_t at, uint64_t bits) {
    uint64_t v = 0;
    if (!mem::read(at, &v, sizeof v)) return false;
    if (!(v & bits)) return true;
    v &= ~bits;
    uint64_t back = 0;
    return mem::write(at, &v, sizeof v) && mem::read(at, &back, sizeof back) && back == v;
}
// The movement keys in a held plane become `want`, read back.
bool put_keys(uintptr_t at, uint64_t want) {
    uint64_t v = 0;
    if (!mem::read(at, &v, sizeof v)) return false;
    const uint64_t next = (v & ~layout::kPlanarKeys) | want;
    if (next == v) return true;
    uint64_t back = 0;
    return mem::write(at, &next, sizeof next) && mem::read(at, &back, sizeof back) && back == next;
}
bool set_bits32(uintptr_t at, uint32_t bits) {
    uint32_t v = 0;
    if (!mem::read(at, &v, sizeof v)) return false;
    if ((v & bits) == bits) return true;
    v |= bits;
    uint32_t back = 0;
    return mem::write(at, &v, sizeof v) && mem::read(at, &back, sizeof back) && back == v;
}
// Validate the complete list before any edit. A broken later entry
// must not strip earlier input or clear the command's button records.
struct Steps {
    int count = 0;
    uintptr_t at[64]{};
    bool read(uintptr_t base) {
        const uintptr_t list = base + layout::kBaseSubticks;
        if (!mem::read(list + layout::kRepeatedCount, &count, sizeof count) || count < 0 || count > 64) return false;
        if (!count) return true;
        uintptr_t elements = 0;
        if (!mem::read(list + layout::kRepeatedElements, &elements, sizeof elements) || !elements ||
            !mem::read(elements + sizeof(uintptr_t), at, count * sizeof(uintptr_t))) return false;
        for (int i = 0; i < count; ++i) if (!at[i]) return false;
        return true;
    }
};
// Holds and presses `key` in both button records. Every word is read
// before any write, so an unreadable one leaves the command as it was. The
// message record (what the server reads) is written before the native one
// (what prediction runs), and each write is read back.
bool press_planes(uintptr_t entry, uintptr_t base, uintptr_t button_msg, uint64_t key) {
    const uintptr_t words[4] = {button_msg + layout::kButtonWords, button_msg + layout::kButtonWords + 8,
                                entry + layout::kCommandNativeButtons, entry + layout::kCommandNativeButtons + 8};
    const uintptr_t has[3] = {entry + layout::kCommandMessage + layout::kMessageHasBits,
                              base + layout::kBaseHasBits, button_msg + layout::kButtonHasBits};
    uint64_t v[4];
    uint32_t h = 0;
    for (int i = 0; i < 4; ++i) if (!mem::read(words[i], &v[i], sizeof v[i])) return false;
    for (uintptr_t at : has) if (!mem::read(at, &h, sizeof h)) return false;
    for (int i = 0; i < 4; ++i) {
        const uint64_t next = v[i] | key;
        uint64_t back = 0;
        if (!mem::write(words[i], &next, sizeof next) || !mem::read(words[i], &back, sizeof back) || back != next)
            return false;
    }
    return true;
}
} // namespace

Command::Input Command::input(uint64_t key) const {
    if (!key || !entry || !base || !button_msg) return Input::Unknown;
    for (uintptr_t at : {entry + layout::kCommandNativeButtons, button_msg + layout::kButtonWords}) {
        uint64_t planes[3];
        if (!mem::read(at, planes, sizeof planes)) return Input::Unknown;
        if ((planes[0] | planes[1] | planes[2]) & key) return Input::Active;
    }
    Steps steps;
    if (!steps.read(base)) return Input::Unknown;
    for (int i = 0; i < steps.count; ++i) {
        uint64_t mask = 0;
        if (!mem::read(steps.at[i] + layout::kSubtickButton, &mask, sizeof mask)) return Input::Unknown;
        if (mask & key) return Input::Active;
    }
    return Input::Idle;
}

bool Command::released_only(uint64_t key) const {
    if (!key || !entry || !base || !button_msg) return false;
    bool changed = false;
    for (uintptr_t at : {entry + layout::kCommandNativeButtons, button_msg + layout::kButtonWords}) {
        uint64_t planes[3];
        if (!mem::read(at, planes, sizeof planes)) return false;
        if ((planes[0] | planes[2]) & key) return false;
        changed |= (planes[1] & key) != 0;
    }
    if (!changed) return false;
    Steps steps;
    if (!steps.read(base)) return false;
    for (int i = 0; i < steps.count; ++i) {
        uint64_t mask = 0;
        if (!mem::read(steps.at[i] + layout::kSubtickButton, &mask, sizeof mask) || (mask & key)) return false;
    }
    return true;
}

bool Command::press_key(uint64_t key) {
    if (!writable || !base || !entry || !button_msg || !key) return false;
    if (!press_planes(entry, base, button_msg, key)) return false;
    return set_bits32(entry + layout::kCommandMessage + layout::kMessageHasBits, layout::kMessageHasBase) &&
           set_bits32(base + layout::kBaseHasBits, layout::kBaseHasButtons) &&
           set_bits32(button_msg + layout::kButtonHasBits, layout::kButtonHasHeldPressed) &&
           mem::read(button_msg + layout::kButtonWords, &buttons, sizeof buttons);
}

bool Command::press_attack() { return press_key(layout::kAttackKey); }
bool Command::press_reload() { return press_key(layout::kReloadKey); }

bool Command::press_ability(int slot) {
    if (!writable || !base || !entry || !button_msg || slot < 0 || slot > 3) return false;
    if (!press_planes(entry, base, button_msg, layout::kAbilityKey[slot])) return false;
    return set_bits32(entry + layout::kCommandMessage + layout::kMessageExecute, 1u << slot) &&
           set_bits32(entry + layout::kCommandMessage + layout::kMessageHasBits,
                      layout::kMessageHasBase | layout::kMessageHasExecute) &&
           set_bits32(base + layout::kBaseHasBits, layout::kBaseHasButtons) &&
           set_bits32(button_msg + layout::kButtonHasBits, layout::kButtonHasHeldPressed) &&
           mem::read(button_msg + layout::kButtonWords, &buttons, sizeof buttons);
}

bool Command::holds_ability(int slot) const {
    return slot >= 0 && slot < 4 && (buttons & layout::kAbilityKey[slot]) != 0;
}

bool Command::hold_ability(int slot) {
    if (slot < 0 || slot > 3) return false;
    if (!hold_key(layout::kAbilityKey[slot])) return false;
    // The message's own request to cast it.
    uint32_t exec = 0, back = 0;
    const uintptr_t at = entry + layout::kCommandMessage + layout::kMessageExecute;
    if (!mem::read(at, &exec, sizeof exec)) return false;
    if (exec & (1u << slot)) {
        exec &= ~(1u << slot);
        if (!mem::write(at, &exec, sizeof exec) || !mem::read(at, &back, sizeof back) || back != exec) return false;
    }
    return true;
}

bool Command::hold_attack() {
    const bool had = (buttons & 1) != 0;
    if (!hold_key(1)) return false;
    if (had) released = true;
    return true;
}

bool Command::hold_key(uint64_t key) {
    if (!writable || !base || !entry || !key) return false;
    Steps steps;
    if (!steps.read(base)) return false;
    // Every plane of both button records: held, pressed, released.
    for (int i = 0; i < 3; ++i) {
        if (!clear_bits(entry + layout::kCommandNativeButtons + i * 8, key)) return false;
        if (button_msg && !clear_bits(button_msg + layout::kButtonWords + i * 8, key)) return false;
    }
    // The subtick steps' edges.
    for (int i = 0; i < steps.count; ++i) {
        const uintptr_t step = steps.at[i];
        if (!clear_bits(step + layout::kSubtickButton, key)) return false;
    }
    if (button_msg) mem::read(button_msg + layout::kButtonWords, &buttons, sizeof buttons);
    return true;
}

namespace {
uint64_t movement_keys(float f, float l) {
    return (f > 0 ? layout::kForwardKey : f < 0 ? layout::kBackKey : 0) |
           (l > 0 ? layout::kLeftKey : l < 0 ? layout::kRightKey : 0);
}
} // namespace

Command::Move Command::completed_move() const {
    if (!button_msg || !(forward || left) || (buttons & layout::kPlanarKeys) != movement_keys(forward, left))
        return {};
    return {number, pawn, yaw, forward, left};
}

bool Command::set_move(float f, float l) {
    if (!writable || !base || !entry || !std::isfinite(f) || !std::isfinite(l) || std::fabs(f) > 1 || std::fabs(l) > 1)
        return false;
    Steps steps;
    if (!steps.read(base)) return false;
    // The keys: the game moves on an axis only while its key is held, by the
    // amount in forwardmove/leftmove (measured live, features/developer/
    // movetest.cpp: the value alone, or the key alone, moved nothing). So
    // each axis's key is held by its sign, the others let go, in the held
    // plane of both records; the edge planes lose every movement key.
    const uint64_t want = movement_keys(f, l);
    if (!put_keys(entry + layout::kCommandNativeButtons, want) ||
        (button_msg && !put_keys(button_msg + layout::kButtonWords, want)))
        return false;
    for (int i = 1; i < 3; ++i) {
        if (button_msg && !clear_bits(button_msg + layout::kButtonWords + i * 8, layout::kPlanarKeys)) return false;
        if (!clear_bits(entry + layout::kCommandNativeButtons + i * 8, layout::kPlanarKeys)) return false;
    }
    if (button_msg && !mem::read(button_msg + layout::kButtonWords, &buttons, sizeof buttons)) return false;
    // Their subtick steps: no analog delta, no key edge.
    for (int i = 0; i < steps.count; ++i) {
        const uintptr_t step = steps.at[i];
        const float zero[2] = {0, 0};
        float back[2] = {1, 1};
        if (!mem::write(step + layout::kSubtickAnalog, zero, sizeof zero) ||
            !mem::read(step + layout::kSubtickAnalog, back, sizeof back) || back[0] != 0 || back[1] != 0)
            return false;
        if (!clear_bits(step + layout::kSubtickButton, layout::kPlanarKeys)) return false;
    }
    // The move, then the has-bits that make the serializer send it.
    const float v[2] = {f, l};
    float back[2];
    if (!mem::write(base + layout::kBaseForward, v, sizeof v) || !mem::read(base + layout::kBaseForward, back, sizeof back) ||
        back[0] != f || back[1] != l)
        return false;
    // A movement-only command can start with no held buttons at all.
    if (button_msg && (!set_bits32(button_msg + layout::kButtonHasBits, layout::kButtonHasHeld) ||
                       !set_bits32(base + layout::kBaseHasBits, layout::kBaseHasButtons))) return false;
    if (!set_bits32(base + layout::kBaseHasBits, layout::kBaseHasForward | layout::kBaseHasLeft) ||
        !set_bits32(entry + layout::kCommandMessage + layout::kMessageHasBits, layout::kMessageHasBase))
        return false;
    forward = f;
    left = l;
    move_yaw = yaw;
    moved = true;
    return true;
}

bool Command::set_move_at(float from_yaw, float f, float l) {
    if (wrap180(yaw - from_yaw) != 0) rebase_move(from_yaw, yaw, f, l);
    return set_move(f, l);
}

bool Command::set_tick(int t) {
    if (!writable || !base) return false;
    int32_t back = 0;
    if (!mem::write(base + layout::kBaseClientTick, &t, sizeof t) ||
        !mem::read(base + layout::kBaseClientTick, &back, sizeof back) || back != t)
        return false;
    tick = t;   // not `wrote`: the watchdog checks written angles
    return true;
}

bool Command::set_angles(float p, float y) {
    if (!writable || !entry || !base || !angles || !std::isfinite(p) || !std::isfinite(y)) return false;
    // The game leaves a zero pitch or yaw out of the message by clearing its
    // has-bit, and a zero vector out entirely: a component written over a
    // zero would never reach the server. Mark both present first.
    if (!set_bits32(angles + layout::kAngleHasBits, layout::kAngleHasPitchYaw) ||
        !set_bits32(base + layout::kBaseHasBits, layout::kBaseHasViewAngles) ||
        !set_bits32(entry + layout::kCommandMessage + layout::kMessageHasBits, layout::kMessageHasBase))
        return false;
    y = wrap180(y);
    if (bound_yaw > 180 && y < 0) y += 360;   // the game's [0, 360)
    const float v[2] = {p < -89 ? -89.f : p > 89 ? 89.f : p, y};
    float back[2];
    if (!mem::write(angles + layout::kAnglePitch, v, sizeof v) || !mem::read(angles + layout::kAnglePitch, back, sizeof back) ||
        back[0] != v[0] || back[1] != v[1])
        return false;
    pitch = v[0];
    yaw = v[1];
    wrote = true;
    wrote_pitch = v[0];
    wrote_yaw = v[1];
    return true;
}

} // namespace gk::game
