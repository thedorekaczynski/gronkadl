// game/command: the newest command in a ring, binding and writing one, and
// the resolver: over code built here, and over the installed client.dll
// mapped as an image (not run).
#include "game/command.h"
#include "game/layout.h"
#include "features/combat/sidestep.h"
#include "tools/tests/test.h"
#include <windows.h>
#include <cmath>
#include <cstring>
#include <vector>

using namespace gk;
using namespace gk::game;
using namespace gk::test;

namespace {

namespace L = gk::game::layout;

template <class T> void put(std::vector<uint8_t>& b, size_t at, T v) { memcpy(&b[at], &v, sizeof v); }
template <class T> T get(const std::vector<uint8_t>& b, size_t at) { T v{}; memcpy(&v, &b[at], sizeof v); return v; }
void put_bytes(std::vector<uint8_t>& b, size_t at, std::initializer_list<int> bytes) {
    for (int v : bytes) b[at++] = (uint8_t)v;
}
void put_call(std::vector<uint8_t>& b, size_t at, size_t target) {
    b[at] = 0xE8;
    put<int32_t>(b, at + 1, (int32_t)((intptr_t)target - (intptr_t)(at + 5)));
}

// A command the way the game lays it out: CUserCmd in the ring, its inline
// message pointing at a base message, which points at the angles and buttons.
struct FakeCommand {
    std::vector<uint8_t> ring = std::vector<uint8_t>((size_t)L::kCommandRing * L::kCommandStride);
    std::vector<uint8_t> base = std::vector<uint8_t>(0x88), angles = std::vector<uint8_t>(0x28),
                         buttons = std::vector<uint8_t>(0x30), camera = std::vector<uint8_t>(0x28);
    uintptr_t entry(int slot) { return (uintptr_t)ring.data() + (size_t)slot * L::kCommandStride; }
    void number(int slot, uint32_t n) { put(ring, (size_t)slot * L::kCommandStride + L::kCommandNumber, n); }
    void wire(int slot) {
        put(ring, (size_t)slot * L::kCommandStride + L::kCommandMessage + L::kMessageBase, (uintptr_t)base.data());
        put(ring, (size_t)slot * L::kCommandStride + L::kCommandMessage + L::kMessageCamera, (uintptr_t)camera.data());
        put<float>(camera, L::kVectorX, 100.f);
        put<float>(camera, L::kVectorX + 4, -20.f);
        put<float>(camera, L::kVectorX + 8, 164.f);
        put(base, L::kBaseViewAngles, (uintptr_t)angles.data());
        put(base, L::kBaseButtons, (uintptr_t)buttons.data());
        put<int32_t>(base, L::kBaseClientTick, 4242);
        put<uint32_t>(base, L::kBasePawn, 0x1A2B);
        put<float>(angles, L::kAnglePitch, 12.5f);
        put<float>(angles, L::kAnglePitch + 4, -170.f);
        put<uint64_t>(buttons, L::kButtonWords, 1);   // attack held
    }
};

} // namespace

GK_TEST(80, "command: the newest command in a ring") {
    FakeCommand f;
    f.number(3, 900);
    f.number(77, 1004);
    f.number(149, 1003);
    const uintptr_t got = command::newest((uintptr_t)f.ring.data());
    check(got == f.entry(77), "the highest number wins, wherever it sits", "slot %d",
          got ? (int)((got - (uintptr_t)f.ring.data()) / L::kCommandStride) : -1);
    FakeCommand empty;
    check(command::newest((uintptr_t)empty.ring.data()) == 0, "an empty ring has none");
    check(command::newest(0) == 0, "nor does no ring");
}

GK_TEST(81, "command: binding and writing one") {
    FakeCommand f;
    f.number(5, 321);
    f.wire(5);
    Command c;
    const char* why = "";
    const bool ok = command::bind(f.entry(5), c, &why);   // taken before it is reported, like every result here
    check(ok, "a laid-out command binds", "%s", why);
    check(c.number == 321 && c.tick == 4242 && c.pawn == 0x1A2B, "number, tick and pawn come through");
    check(c.pitch == 12.5f && c.yaw == -170.f && c.attack(), "angles and the attack button come through",
          "%.1f / %.1f", c.pitch, c.yaw);
    check(c.has_eye && c.eye.x == 100 && c.eye.y == -20 && c.eye.z == 164, "and the eye the shot leaves from");

    const bool wrote = c.set_angles(120, 270);
    float back[2];
    memcpy(back, &f.angles[L::kAnglePitch], sizeof back);
    check(wrote && back[0] == 89 && back[1] == -90, "a write lands, pitch clamped and yaw wrapped", "%.1f / %.1f",
          back[0], back[1]);
    check(c.wrote && c.wrote_pitch == 89 && c.wrote_yaw == -90, "and is recorded for the watchdog");

    check(!c.set_angles(NAN, 0), "a non-finite angle is refused");

    uint64_t plane = 0;
    const bool released = c.release_attack();
    memcpy(&plane, &f.buttons[L::kButtonWords], sizeof plane);
    check(released && plane == 0 && !c.attack() && c.released, "hold fire takes the attack out, read back");
    check(c.release_attack(), "and taking it again is a no-op");

    // A yaw the game keeps in [0, 360) gets one there.
    put<float>(f.angles, L::kAnglePitch + 4, 350.f);
    Command wide;
    command::bind(f.entry(5), wide);
    const bool wrote_wide = wide.set_angles(0, -10);
    memcpy(back, &f.angles[L::kAnglePitch], sizeof back);
    check(wrote_wide && back[1] == 350, "a yaw bound above 180 is written in [0, 360)", "%.1f", back[1]);

    float before[2];
    memcpy(before, &f.angles[L::kAnglePitch], sizeof before);
    c.writable = false;
    check(!c.set_angles(0, 0), "nothing is written once writing is stopped");
    memcpy(back, &f.angles[L::kAnglePitch], sizeof back);
    check(back[0] == before[0] && back[1] == before[1], "and the command is left as it was");

    // Each result is taken before it is reported: `why` must be the call's.
    put<float>(f.angles, L::kAnglePitch, 400.f);
    bool bound = command::bind(f.entry(5), c, &why);
    check(!bound, "implausible angles don't bind", "%s", why);
    put<uintptr_t>(f.ring, 5 * L::kCommandStride + L::kCommandMessage + L::kMessageBase, 0);
    bound = command::bind(f.entry(5), c, &why);
    check(!bound, "nor does a command with no base message", "%s", why);
}

GK_SIM_TEST(87, "command: a player owns every transition of the parry key") {
    FakeCommand f;
    f.number(0, 1);
    f.wire(0);
    Command c;
    using Input = Command::Input;
    constexpr uint64_t key = 1ull << 42;
    check(command::bind(f.entry(0), c) && c.input(key) == Input::Idle, "another key is independent");
    for (int i = 0; i < 3; ++i) {
        for (bool native : {true, false}) {
            auto& storage = native ? f.ring : f.buttons;
            const size_t at = (native ? L::kCommandNativeButtons : L::kButtonWords) + 8 * i;
            put(storage, at, key | 1);
            const auto before = storage;
            check(c.input(key) == Input::Active && storage == before, "preserve each plane of both records");
            put<uint64_t>(storage, at, 1);
        }
    }
    std::vector<uint8_t> step(0x38);
    put(step, L::kSubtickButton, key);
    uintptr_t elements[] = {2, (uintptr_t)step.data(), 0};
    put<int32_t>(f.base, L::kBaseSubticks + L::kRepeatedCount, 1);
    put(f.base, L::kBaseSubticks + L::kRepeatedElements, (uintptr_t)elements);
    check(c.input(key) == Input::Active, "a subtick edge alone owns the key");
    put<int32_t>(f.base, L::kBaseSubticks + L::kRepeatedCount, 2);
    const auto before = f.buttons;
    check(c.input(key) == Input::Unknown && !c.hold_attack() && f.buttons == before,
          "invalid second step leaves previous input alone");
    check(!c.set_move(1, 0) && f.buttons == before && !c.moved, "invalid list stops movement before edits");
    put<int32_t>(f.base, L::kBaseSubticks + L::kRepeatedCount, 65);
    check(c.input(key) == Input::Unknown, "out of bounds count");
    c.button_msg = 0;
    check(c.input(key) == Input::Unknown, "missing record");
}

GK_SIM_TEST(87, "command: a press holds and presses the key in both records, or changes nothing") {
    FakeCommand f;
    f.number(0, 1);
    f.wire(0);
    Command c;
    constexpr uint64_t key = 1ull << 42;
    std::vector<uint8_t> step(0x38);
    put(step, L::kSubtickButton, uint64_t(8));
    uintptr_t elements[] = {2, (uintptr_t)step.data(), 0};
    put<int32_t>(f.base, L::kBaseSubticks + L::kRepeatedCount, 1);
    put(f.base, L::kBaseSubticks + L::kRepeatedElements, (uintptr_t)elements);
    check(command::bind(f.entry(0), c), "binds");
    c.writable = true;
    const auto step_before = step;
    check(c.press_key(key), "the press writes");
    bool planes = true;
    for (int i = 0; i < 2; ++i)
        planes = planes && (get<uint64_t>(f.ring, L::kCommandNativeButtons + 8 * i) & key) &&
                 (get<uint64_t>(f.buttons, L::kButtonWords + 8 * i) & key);
    check(planes, "held and pressed planes of both records");
    check(!(get<uint64_t>(f.ring, L::kCommandNativeButtons + 16) & key) &&
              !(get<uint64_t>(f.buttons, L::kButtonWords + 16) & key), "the third plane untouched");
    check(get<uint64_t>(f.buttons, L::kButtonWords) & 1, "the attack already held stays");
    check((get<uint32_t>(f.ring, L::kCommandMessage + L::kMessageHasBits) & L::kMessageHasBase) &&
              (get<uint32_t>(f.base, L::kBaseHasBits) & L::kBaseHasButtons) &&
              (get<uint32_t>(f.buttons, L::kButtonHasBits) & L::kButtonHasHeldPressed) == L::kButtonHasHeldPressed,
          "the has-bits that make them count");
    check(step == step_before && get<int32_t>(f.base, L::kBaseSubticks + L::kRepeatedCount) == 1,
          "subtick steps left as they were");
    check(get<int32_t>(f.base, L::kBaseClientTick) == 4242, "client tick left as it was");

    FakeCommand g;
    g.number(0, 1);
    g.wire(0);
    Command d;
    check(command::bind(g.entry(0), d), "binds again");
    d.writable = true;
    d.base = 0x10;   // unreadable has-bits
    const auto ring = g.ring;
    const auto buttons = g.buttons;
    check(!d.press_key(key) && g.ring == ring && g.buttons == buttons, "an unreadable record leaves both untouched");
}

GK_SIM_TEST(87, "command: a bare release edge is told apart from held keys and taps") {
    FakeCommand f;
    f.number(0, 1);
    f.wire(0);
    Command c;
    constexpr uint64_t key = 1ull << 42;
    check(command::bind(f.entry(0), c) && !c.released_only(key), "an idle key is no release");
    put(f.ring, L::kCommandNativeButtons + 8, key);
    check(c.released_only(key), "the changed plane alone, native record");
    put<uint64_t>(f.ring, L::kCommandNativeButtons + 8, 0);
    put(f.buttons, L::kButtonWords + 8, key | 1);
    check(c.released_only(key), "the changed plane alone, message record");
    put(f.ring, L::kCommandNativeButtons, key);
    check(!c.released_only(key), "held in the other record is a press");
    put<uint64_t>(f.ring, L::kCommandNativeButtons, 0);
    put(f.buttons, L::kButtonWords + 16, key);
    check(!c.released_only(key), "the third plane is no bare release");
    put<uint64_t>(f.buttons, L::kButtonWords + 16, 0);
    std::vector<uint8_t> step(0x38);
    put(step, L::kSubtickButton, key);
    uintptr_t elements[] = {2, (uintptr_t)step.data(), 0};
    put<int32_t>(f.base, L::kBaseSubticks + L::kRepeatedCount, 1);
    put(f.base, L::kBaseSubticks + L::kRepeatedElements, (uintptr_t)elements);
    check(!c.released_only(key), "a subtick step is the player's tap");
    put<uint64_t>(step, L::kSubtickButton, 1);
    check(c.released_only(key), "a step for another key leaves it a bare release");
}

GK_TEST(87, "command: holding the attack back takes it out of every plane and subtick step") {
    FakeCommand f;
    f.number(5, 321);
    f.wire(5);
    const size_t at = (size_t)5 * L::kCommandStride;
    constexpr uint64_t W = 8, attack = 1;
    // Held and pressed in both records, and a subtick step pressing it with W.
    for (int i = 0; i < 2; ++i) {
        put<uint64_t>(f.buttons, L::kButtonWords + i * 8, attack | W);
        put<uint64_t>(f.ring, at + L::kCommandNativeButtons + i * 8, attack | W);
    }
    std::vector<uint8_t> step(0x38);
    put<uint64_t>(step, L::kSubtickButton, attack | W);
    uintptr_t elements[2] = {1, (uintptr_t)step.data()};
    put<int32_t>(f.base, L::kBaseSubticks + L::kRepeatedCount, 1);
    put<uintptr_t>(f.base, L::kBaseSubticks + L::kRepeatedElements, (uintptr_t)elements);
    Command c;
    check(command::bind(f.entry(5), c) && c.attack(), "it binds with the attack held");
    check(c.hold_attack() && !c.attack() && c.released, "held back, read back");
    bool gone = true, kept = true;
    for (int i = 0; i < 3; ++i) {
        uint64_t pb = 0, native = 0;
        memcpy(&pb, &f.buttons[L::kButtonWords + i * 8], 8);
        memcpy(&native, &f.ring[at + L::kCommandNativeButtons + i * 8], 8);
        gone &= !(pb & attack) && !(native & attack);
        if (i < 2) kept &= (pb & W) && (native & W);
    }
    uint64_t sub = 0;
    memcpy(&sub, &step[L::kSubtickButton], 8);
    check(gone && !(sub & attack), "no plane of either record and no subtick step keeps it");
    check(kept && (sub & W), "W stays wherever it was");
    check(c.hold_attack(), "a second hold is a no-op");
    c.writable = false;
    check(!c.hold_attack(), "nothing is written once writing is stopped");
}

GK_SIM_TEST(87, "command: opposing input during simulated movement returns to the current physical keys") {
    // A fresh fake command on each tick. The simulated interval is supplied
    // by the test, so this checks key replacement and release in isolation.
    combat::sidestep::Way ways[8];
    combat::sidestep::ways(0, ways);
    constexpr uint64_t other = 1;
    for (int end : {1, 3, 6, 8}) {
        for (int release : {0, 2, 5, 10}) {
            FakeCommand f;
            int bad = -1;
            for (int i = 0; i < 10; ++i) {
                const uint64_t held = other | (i < release ? L::kForwardKey : 0);
                const size_t native = size_t(i) * L::kCommandStride + L::kCommandNativeButtons;
                f.number(i, 500 + i);
                f.wire(i);
                put(f.buttons, L::kButtonWords, held);
                put(f.ring, native, held);
                put(f.base, L::kBaseForward, i < release ? 1.f : 0.f);
                Command c;
                const bool override_move = i < end;
                const bool ok = command::bind(f.entry(i), c) &&
                                (!override_move || c.set_move(ways[4].forward, ways[4].left));
                uint64_t a = 0, b = 0;
                memcpy(&a, &f.buttons[L::kButtonWords], sizeof a);
                memcpy(&b, &f.ring[native], sizeof b);
                const auto expected = override_move ? other | L::kBackKey : held;
                const float forward = override_move ? -1.f : (i < release ? 1.f : 0.f);
                if (!ok || a != expected || b != expected || c.forward != forward ||
                    c.left != 0 || c.moved != override_move) {
                    bad = i;
                    break;
                }
            }
            check(bad < 0, "no opposing directions, no replay of a released key",
                  "end %d, physical release %d, first mismatch %d", end, release, bad);
        }
    }
}

GK_SIM_TEST(87, "command: a dash keeps its world direction through turns and opposing keys") {
    namespace ss = gk::combat::sidestep;
    for (float from : {0.f, 90.f, 179.f, 270.f}) {
        ss::Way ways[8];
        ss::ways(from, ways);
        for (int i = 0; i < 8; ++i) {
            FakeCommand f;
            f.wire(5);
            f.number(5, 321);
            put<uint64_t>(f.buttons, L::kButtonWords, L::kRightKey);
            Command c;
            check(command::bind(f.entry(5), c), "bind the command");
            check(c.set_move_at(from, ways[i].forward, ways[i].left), "turn into the command basis");
            const auto actual = ss::movement(c.move_yaw, c.forward, c.left);
            check(dot(actual, ways[i].dir) > .99999f && ss::travel_way(from, actual) == i,
                  "movement stays on the chosen side", "yaw %.0f, way %d", from, i);
            check((get<uint32_t>(f.buttons, L::kButtonHasBits) & L::kButtonHasHeld) &&
                  (get<uint32_t>(f.base, L::kBaseHasBits) & L::kBaseHasButtons),
                  "the prepared command includes the held keys before a press");
            c.previous = c.completed_move();
            ++c.number;
            check(c.previous.precedes(c), "the immediately preceding move is available");
            ++c.number;
            check(!c.previous.precedes(c), "a missing command breaks the link");
            --c.number;
            ++c.pawn;
            check(!c.previous.precedes(c), "a new pawn cannot inherit a prepared move");
        }
    }
    FakeCommand f;
    f.wire(5);
    f.number(5, 328);
    put<float>(f.angles, L::kAnglePitch + 4, 90.f);
    Command c;
    check(command::bind(f.entry(5), c) && c.set_move_at(0, 0, 1) &&
          c.forward == 1 && c.left == 0 && (c.buttons & L::kPlanarKeys) == L::kForwardKey,
          "left before a quarter turn is forward afterwards");
    check(c.set_move_at(90, 0, -1) && (c.buttons & L::kPlanarKeys) == L::kRightKey &&
          c.set_move_at(90, 0, 1) && (c.buttons & L::kPlanarKeys) == L::kLeftKey,
          "right to left replaces the key instead of combining them");
    c.buttons = L::kRightKey;
    check(!c.completed_move().pawn, "opposing keys and analog movement cannot prepare a dash");
}

GK_SIM_TEST(87, "command: moving the player holds the keys for the move") {
    FakeCommand f;
    f.number(5, 321);
    f.wire(5);
    const size_t at = (size_t)5 * L::kCommandStride;
    // W and A held: in both button records, with two subtick steps (W's
    // analog press, then A's), and the game's own move from them.
    constexpr uint64_t W = 8, A = 512, attack = 1;
    put<uint64_t>(f.buttons, L::kButtonWords, attack | W | A);
    put<uint64_t>(f.ring, at + L::kCommandNativeButtons, attack | W | A);
    std::vector<uint8_t> s1(0x38), s2(0x38);
    put<uint64_t>(s1, L::kSubtickButton, W);
    put<float>(s1, L::kSubtickAnalog, 1.f);
    put<uint64_t>(s2, L::kSubtickButton, A);
    put<float>(s2, L::kSubtickAnalog + 4, 1.f);
    uintptr_t elements[3] = {2, (uintptr_t)s1.data(), (uintptr_t)s2.data()};   // [0] is the capacity
    put<int32_t>(f.base, L::kBaseSubticks + L::kRepeatedCount, 2);
    put<uintptr_t>(f.base, L::kBaseSubticks + L::kRepeatedElements, (uintptr_t)elements);
    put<float>(f.base, L::kBaseForward, 1.f);
    put<float>(f.base, L::kBaseForward + 4, 1.f);

    Command c;
    check(command::bind(f.entry(5), c), "it binds");
    check(c.forward == 1 && c.left == 1, "the game's move comes through", "%.2f / %.2f", c.forward, c.left);
    check(!c.set_move(1.5f, 0) && !c.set_move(NAN, 0), "a move past full, or not finite, is refused");
    check(c.set_move(-.25f, .5f) && c.moved, "a move is written");
    float fl[2];
    memcpy(fl, &f.base[L::kBaseForward], sizeof fl);
    check(fl[0] == -.25f && fl[1] == .5f, "forward and left land", "%.2f / %.2f", fl[0], fl[1]);
    uint32_t base_bits = 0, msg_bits = 0;
    memcpy(&base_bits, &f.base[L::kBaseHasBits], 4);
    memcpy(&msg_bits, &f.ring[at + L::kCommandMessage + L::kMessageHasBits], 4);
    check((base_bits & (L::kBaseHasForward | L::kBaseHasLeft)) == (L::kBaseHasForward | L::kBaseHasLeft) &&
              (msg_bits & L::kMessageHasBase),
          "with the has-bits that make the serializer send it", "base %x, message %x", base_bits, msg_bits);
    // The game moves an axis only while its key is held (measured live): back
    // and left are held for (-0.25, 0.5), W and A's own presses replaced.
    uint64_t pb = 0, native = 0;
    memcpy(&pb, &f.buttons[L::kButtonWords], 8);
    memcpy(&native, &f.ring[at + L::kCommandNativeButtons], 8);
    const uint64_t held = attack | L::kBackKey | L::kLeftKey;
    check(pb == held && native == held, "each axis's key is held by its sign in both records, the attack stays",
          "%llx / %llx", (unsigned long long)pb, (unsigned long long)native);
    check(c.set_move(0, 0), "a still move writes");
    memcpy(&pb, &f.buttons[L::kButtonWords], 8);
    check(pb == attack, "and holds no movement key", "%llx", (unsigned long long)pb);
    float a1[2], a2[2];
    uint64_t b1 = 0, b2 = 0;
    memcpy(a1, &s1[L::kSubtickAnalog], 8);
    memcpy(a2, &s2[L::kSubtickAnalog], 8);
    memcpy(&b1, &s1[L::kSubtickButton], 8);
    memcpy(&b2, &s2[L::kSubtickButton], 8);
    check(a1[0] == 0 && a1[1] == 0 && a2[0] == 0 && a2[1] == 0 && !b1 && !b2,
          "and so are their subtick presses, which would add to the move");

    c.writable = false;
    check(!c.set_move(0, 0), "nothing is written once writing is stopped");
}

// CreateMove, its split-screen table read, GetUserCmd and the ring accessor,
// laid out in a buffer with real call displacements.
GK_TEST(82, "command: the resolver follows CreateMove's calls") {
    auto build = [](bool good_stride, bool good_ring) {
        std::vector<uint8_t> img(0x1000, 0xCC);
        const size_t cm = 0x100, split = 0x400, getcmd = 0x500, ring = 0x600, table = 0x800;
        put_bytes(img, cm, {0x85, 0xD2, 0x0F, 0x85, 0x10, 0x20, 0, 0, 0x48, 0x8B, 0xC4, 0x44, 0x88, 0x40, 0x18});
        put_call(img, cm + 0x38, split);
        put_call(img, cm + 0xB7, getcmd);
        put_bytes(img, split, {0x33, 0xC0, 0x83, 0xF9, 0xFF, 0x0F, 0x44, 0xC8, 0x48, 0x63, 0xC1, 0x48, 0x8D, 0x0D});
        put<int32_t>(img, split + 14, (int32_t)(table - (split + 18)));
        put_bytes(img, split + 18, {0x48, 0x8B, 0x04, 0xC1, 0xC3});
        put_bytes(img, getcmd, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x8B, 0xDA});
        put_call(img, getcmd + 8, ring);
        put_bytes(img, getcmd + 0x20, {0xB8, 0xB5, 0x81, 0x4E, 0x1B});
        put_bytes(img, getcmd + 0x2A, {0x69, 0xC2, 0x96, 0x00, 0x00, 0x00});
        put_bytes(img, getcmd + 0x38, {0x48, 0x69, 0xC0, good_stride ? 0xA8 : 0xB0, 0x00, 0x00, 0x00});
        put_bytes(img, ring, {0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x48, 0x48, 0x8D, 0x54, 0x24, 0x68, 0xE8});
        if (!good_ring) img[ring + 7] = 0x50;   // sub rsp,50h: another function
        return img;
    };
    std::vector<uint8_t> img = build(true, true);
    const uintptr_t b = (uintptr_t)img.data();
    command::Seam s = command::resolve({b, img.size()});
    check((bool)s, "a well-formed seam resolves", "%s", s.why);
    check(s.create_move == b + 0x100 && s.split_table == b + 0x800 && s.get_user_cmd == b + 0x500 &&
              s.ring_base == b + 0x600,
          "to the right four places");

    std::vector<uint8_t> other = build(false, true);
    s = command::resolve({(uintptr_t)other.data(), other.size()});
    check(!s && !s.ring_base, "another entry stride is refused", "%s", s.why);
    std::vector<uint8_t> moved = build(true, false);
    s = command::resolve({(uintptr_t)moved.data(), moved.size()});
    check(!s, "so is a ring accessor of another shape", "%s", s.why);
}

// The signature and every shape, against whatever build is installed: the
// first thing to look at after a game update.
GK_TEST(83, "command: the resolver on the installed client.dll") {
    const std::string dll = deadlock_client();
    if (dll.empty()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    HMODULE h = LoadLibraryExA(dll.c_str(), nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!h) { check(false, "client.dll maps as an image", "error %lu", GetLastError()); return; }
    const uintptr_t base = (uintptr_t)h & ~(uintptr_t)3;
    const auto* nt = (const IMAGE_NT_HEADERS64*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
    const mem::Module m{base, nt->OptionalHeader.SizeOfImage};
    const command::Seam s = command::resolve(m);
    const auto rva = [&](uintptr_t a) { return a ? (unsigned long long)(a - base) : 0ull; };
    check((bool)s, "the seam resolves", "%s", s.why);
    check(s.split_table >= base && s.split_table < base + m.size, "its split table is inside the image",
          "client+0x%llX", rva(s.split_table));
    printf("        CreateMove +0x%llX, split table +0x%llX, GetUserCmd +0x%llX, ring +0x%llX\n", rva(s.create_move),
           rva(s.split_table), rva(s.get_user_cmd), rva(s.ring_base));
    FreeLibrary(h);
}
