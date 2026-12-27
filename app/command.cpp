// app/command.cpp - CreateMove, on the game's thread.
//
// The game builds its command first; then the newest command in the ring is
// bound (game/command.h) and handed to game::on_command. The edit is left in
// place, so prediction and the server see the same angles.
//
// A watchdog checks that writes survive: at the next call, the previous
// command (while its slot still holds it) is read back. Three reverted
// commands mean something is putting the game's angles back behind us, and
// writing stops, said in the log and on the Developer page: silent aim
// silently not working is the worst way for it to fail.
//
// With nothing subscribed, the hook only reads the newest command four times
// a second for the probe, so the seam can be checked in a match before any
// feature writes through it.
#include "app/app.h"
#include "app/hooks.h"
#include "core/clock.h"
#include "core/log.h"
#include "game/camera.h"
#include "game/command.h"
#include "game/angles.h"
#include "game/engine.h"
#include "game/layout.h"
#include "platform/notice.h"
#include "platform/probe.h"
#include <atomic>

namespace gk::app {
namespace {

using CreateMoveFn = void(__fastcall*)(void*, uint32_t, char);
using RingFn = uintptr_t(__fastcall*)(void*);

game::command::Seam g_seam;
CreateMoveFn o_create_move = nullptr;
std::atomic<bool> g_installed{false};
bool g_tried = false;
Probe p_seam{"Commands", "Seam"};
Probe p_live{"Commands", "Newest"};
Probe p_counts{"Commands", "Counts"};

// Game thread only.
thread_local bool g_inside = false;
long g_calls = 0, g_bound = 0, g_writes = 0, g_reverted = 0;
bool g_stopped = false;
double g_next_probe = 0;
struct Written { uintptr_t entry, angles; uint32_t number; float pitch, yaw; bool live; } g_last{};
bool g_held_back = false;   // a feature held your shot back on the last command (press_after_hold)

int filter(unsigned long code) { return (code >> 30) == 3 ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH; }

// The ring for split slot 0. The context comes from the game's own table; the
// ring accessor is the game's code (it would allocate a missing ring, but
// CreateMove has just built a command in it).
uintptr_t ring() {
    const uintptr_t context = mem::rv<uintptr_t>(g_seam.split_table);
    if (!context) return 0;
    __try { return ((RingFn)g_seam.ring_base)((void*)context); }
    __except (filter(GetExceptionCode())) { return 0; }
}

void watch() {
    if (!g_last.live) return;
    g_last.live = false;
    uint32_t number = 0;
    float back[2];
    if (!mem::read(g_last.entry + game::layout::kCommandNumber, &number, sizeof number) || number != g_last.number)
        return;   // the slot holds a newer command now
    if (!mem::read(g_last.angles + game::layout::kAnglePitch, back, sizeof back)) return;
    if (back[0] == g_last.pitch && back[1] == g_last.yaw) return;
    if (++g_reverted >= 3 && !g_stopped) {
        g_stopped = true;
        GK_ERROR("[command] %ld written commands were put back before they were sent; writing stopped", g_reverted);
        notice::post(notice::Kind::Bad, "Command writes are being undone, so writing stopped. Details are in the log.");
    }
}

void on_command() {
    ++g_calls;
    watch();
    const bool wanted = !game::on_command.subscribers().empty();
    const double t = now();
    const bool probe = t >= g_next_probe;
    if (!wanted && !probe) return;
    game::Command c;
    const char* why = "";
    const bool ok = game::command::bind(game::command::newest(ring()), c, &why);
    if (ok) {
        ++g_bound;
        if (wanted) {
            static game::Command::Move last_move;
            c.previous = last_move;
            c.writable = !g_stopped;
            game::on_command.emit(c);
            // A shot a feature held back fires once the hold ends, while
            // you still hold the key: its press goes back in.
            if (game::command::press_after_hold(g_held_back, c.released, c.attack())) c.press_attack();
            // A turn after a movement edit must preserve its world direction too.
            const float move_yaw = c.moved ? c.move_yaw : c.bound_yaw;
            const bool rebased = !c.wrote || !(c.forward || c.left) || game::wrap180(c.yaw - move_yaw) == 0 ||
                                 c.set_move_at(move_yaw, c.forward, c.left);
            last_move = rebased ? c.completed_move() : game::Command::Move{};
            if (c.wrote) {
                ++g_writes;
                g_last = {c.entry, c.angles, c.number, c.wrote_pitch, c.wrote_yaw, true};
            }
        }
    }
    if (probe) {
        g_next_probe = t + .25;
        if (ok) p_live.set("#%u, tick %d, %.1f / %.1f%s", c.number, c.tick, c.pitch, c.yaw, c.attack() ? ", attacking" : "");
        else p_live.set("not bound: %s", why);
        p_counts.set("%ld calls, %ld bound, %ld written, %ld reverted%s", g_calls, g_bound, g_writes, g_reverted,
                     g_stopped ? "; writing stopped" : "");
    }
}

void __fastcall create_move_hook(void* self, uint32_t split, char a3) {
    hooks::InFlight in;
    o_create_move(self, split, a3);
    // Slot 0 is the local player: CreateMove's first instruction sends every
    // other index down another path. g_inside: a subscriber that ever drove
    // input would land back here.
    if (split != 0 || g_inside) return;
    g_inside = true;
    game::camera::bind(self);   // Steer camera turns this input's view
    on_command();
    game::camera::bind(nullptr);
    g_inside = false;
}

} // namespace

bool command_install() {
    if (g_installed.load()) return true;
    if (g_tried) return false;   // resolving scans all of client.dll: once, not on a timer
    const mem::Module client = game::engine::client();
    if (!client) return false;
    g_tried = true;
    g_seam = game::command::resolve(client);
    if (!g_seam) {
        p_seam.set("not hooked: %s", g_seam.why);
        GK_WARN("[command] no CreateMove seam: %s", g_seam.why);
        return false;
    }
    if (!hooks::create((void*)g_seam.create_move, (void*)&create_move_hook, (void**)&o_create_move, "CreateMove")) {
        p_seam.set("not hooked: MinHook refused (the log has why)");
        return false;
    }
    g_installed = true;
    const auto rel = [&](uintptr_t a) { return (unsigned long long)(a - client.base); };
    p_seam.set("CreateMove client+0x%llX, ring client+0x%llX", rel(g_seam.create_move), rel(g_seam.ring_base));
    GK_INFO("[command] hooked CreateMove client+0x%llX (split table client+0x%llX, GetUserCmd client+0x%llX, ring "
            "client+0x%llX)",
            rel(g_seam.create_move), rel(g_seam.split_table), rel(g_seam.get_user_cmd), rel(g_seam.ring_base));
    return true;
}

bool command_installed() { return g_installed.load(); }

} // namespace gk::app
