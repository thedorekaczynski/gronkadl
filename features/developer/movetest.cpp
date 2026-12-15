// features/developer/movetest.cpp - which command input actually moves the
// player, measured on the live game. Stone Form's first live flight wrote
// forwardmove/leftmove (read back) for 76 commands and Ivy didn't move, so
// what the game moves on is measured rather than assumed.
//
// From outside: write a variant number into <config folder>\movetest.request
// (tools/live.ps1 movetest <n>). For 32 commands the command is edited that
// way, then the pawn's planar speed is logged: before, the most during, and
// along the yaw. Stand still with nothing pressed. Variants:
//   1  forwardmove = 1 and its has-bits, nothing else touched
//   2  Command::set_move(1, 0)
//   3  IN_FORWARD held in both button records, and forwardmove = 1
//   4  IN_FORWARD held in both button records only
//   5  set_move(0, 1): left      6  set_move(0.5, 0): half forward
//   7  set_move(0.7, -0.7): forward and right
// Measured (Haze in the hideout): 1 no move, 2 (which then lets every
// movement key go) no move, 3 moves at 302 u/s, 4 no move. The game moves an
// axis only while its key is held, by the amount written.
#include "core/clock.h"
#include "core/log.h"
#include "core/mem.h"
#include "game/command.h"
#include "game/fields.h"
#include "game/layout.h"
#include "game/world.h"
#include "platform/config.h"
#include "platform/events.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace gk::developer {
namespace {

namespace L = game::layout;
namespace f = game::fields;

constexpr int kCommands = 32;
constexpr uint64_t kForward = 8;   // IN_FORWARD

struct Test {
    int variant = 0;     // 0: none running
    int left = 0;        // commands still to edit
    int after = 0;       // commands still to watch after
    float before = 0, most = 0, along = 0, side = 0;
    int wrote = 0;
} g;
double g_next_check = 0;
float g_pair[2] = {};

int requested() {
    const std::string path = std::string(config::folder()) + "\\movetest.request";
    HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return 0;
    char buf[8] = {};
    DWORD n = 0;
    ReadFile(h, buf, sizeof buf - 1, &n, nullptr);
    CloseHandle(h);
    DeleteFileA(path.c_str());
    // "f,l": set_move(f, l), any pair.
    if (strchr(buf, ',')) {
        g_pair[0] = (float)atof(buf);
        g_pair[1] = (float)atof(strchr(buf, ',') + 1);
        return 8;
    }
    const int v = atoi(buf);
    return v >= 1 && v <= 7 ? v : -1;
}

bool or_bits(uintptr_t at, uint64_t bits) {
    uint64_t v = 0;
    if (!mem::read(at, &v, sizeof v)) return false;
    v |= bits;
    return mem::write(at, &v, sizeof v);
}

bool forward_only(game::Command& c) {
    const float one[2] = {1, 0};
    uint32_t bits = 0, msg = 0;
    if (!c.base || !mem::write(c.base + L::kBaseForward, one, sizeof one)) return false;
    mem::read(c.base + L::kBaseHasBits, &bits, 4);
    bits |= L::kBaseHasForward | L::kBaseHasLeft;
    mem::read(c.entry + L::kCommandMessage + L::kMessageHasBits, &msg, 4);
    msg |= L::kMessageHasBase;
    return mem::write(c.base + L::kBaseHasBits, &bits, 4) &&
           mem::write(c.entry + L::kCommandMessage + L::kMessageHasBits, &msg, 4);
}

bool hold_forward(game::Command& c) {
    bool ok = or_bits(c.entry + L::kCommandNativeButtons, kForward);
    if (c.button_msg) ok = or_bits(c.button_msg + L::kButtonWords, kForward) && ok;
    return ok;
}

void on_command(game::Command& c) {
    const double now = gk::now();
    const game::World& w = game::world::for_command();
    if (!g.variant) {
        if (now < g_next_check) return;
        g_next_check = now + .5;
        const int v = requested();
        if (v < 0) GK_WARN("[movetest] a variant is 1 to 7");
        if (v <= 0) return;
        if (!w.local.entity) { GK_WARN("[movetest] no local pawn"); return; }
        g = {};
        g.variant = v;
        g.left = kCommands;
        g.after = 20;
        const V3 vel = mem::rv<V3>(w.local.entity + f::entity::velocity);
        g.before = std::hypot(vel.x, vel.y);
        GK_INFO("[movetest] variant %d (%.2f, %.2f): game's move %.2f/%.2f, keys %llx", v, g_pair[0], g_pair[1],
                c.forward, c.left, (unsigned long long)c.buttons);
    }
    if (!w.local.entity) { g = {}; return; }
    const V3 vel = mem::rv<V3>(w.local.entity + f::entity::velocity);
    const float speed = std::hypot(vel.x, vel.y);
    const float yaw = c.yaw * 3.14159265f / 180;
    if (speed > g.most) {
        g.most = speed;
        g.along = vel.x * std::cos(yaw) + vel.y * std::sin(yaw);
        g.side = -vel.x * std::sin(yaw) + vel.y * std::cos(yaw);   // left of the yaw
    }
    if (g.left > 0) {
        --g.left;
        bool ok = false;
        switch (g.variant) {
        case 1: ok = forward_only(c); break;
        case 2: ok = c.set_move(1, 0); break;
        case 3: ok = hold_forward(c) && forward_only(c); break;
        case 4: ok = hold_forward(c); break;
        case 5: ok = c.set_move(0, 1); break;
        case 6: ok = c.set_move(.5f, 0); break;
        case 7: ok = c.set_move(.7f, -.7f); break;
        case 8: ok = c.set_move(g_pair[0], g_pair[1]); break;
        }
        g.wrote += ok;
        return;
    }
    if (--g.after > 0) return;
    GK_INFO("[movetest] variant %d: %d of %d commands written; speed %.0f before, %.0f at most (%.0f forward, %.0f "
            "left): %s",
            g.variant, g.wrote, kCommands, g.before, g.most, g.along, g.side, g.most > g.before + 50 ? "MOVED" : "no move");
    g = {};
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::late);

} // namespace
} // namespace gk::developer
