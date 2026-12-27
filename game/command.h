// game/command.h - the command the game just built, on the game's thread.
//
// CCitadelInput::CreateMove builds each input tick's command into a ring of
// 150. The app hooks CreateMove (app/command.cpp), lets the game build the
// command first, then binds the newest one here and emits on_command, where
// features edit it before anything reads it. Prediction and the server then
// both see the edit.
//
//   void aim(game::Command& c) {
//       if (c.attack()) c.set_angles(pitch, yaw);
//   }
//   GK_SUBSCRIBE(game::on_command, aim, ev::order::combat);
//
// Everything here reads and writes through the guarded helpers and needs no
// running game, so gk_tests checks it over a ring built in memory, and runs
// resolve() over the installed client.dll mapped as an image.
#pragma once
#include "core/base.h"
#include "core/mem.h"
#include "platform/event.h"
#include <cstdint>

namespace gk::game {

namespace command {

// Where the seam is, found once from CreateMove's body.
struct Seam {
    uintptr_t create_move = 0;   // CCitadelInput::CreateMove(this, uint32 split, char)
    uintptr_t split_table = 0;   // split index -> input context, a table in .data
    uintptr_t get_user_cmd = 0;  // GetUserCmd(context, number): found to find the next one
    uintptr_t ring_base = 0;     // input context -> the ring (the game's code: called, not read)
    const char* why = "not resolved";
    explicit operator bool() const { return ring_base != 0; }
};
// Finds CreateMove by signature, then follows its calls and checks each by
// shape (game/layout.h). Reads only.
Seam resolve(mem::Module client);

// The entry with the highest command number in a ring, or 0.
uintptr_t newest(uintptr_t ring);

// A shot held back takes its press with it: Command::hold_attack clears the
// attack from every plane and subtick step, and with the key still down the
// game sends only "held" from then on, while the gun fires on a press. Run
// after every feature has had a command: true when this one should press
// the attack again, the first command after a hold that still carries your
// attack. `held_back` is kept from command to command. Pure.
bool press_after_hold(bool& held_back, bool released, bool attack);

} // namespace command

// One command, bound for the length of one CreateMove call.
struct Command {
    uint32_t number = 0;         // the native command number (CUserCmd+8)
    int tick = 0;                // client tick
    uint32_t pawn = 0;           // the pawn handle it moves
    float pitch = 0, yaw = 0;    // the view angles the game built
    V3 eye{};                    // camera_pos: where the shot leaves from
    bool has_eye = false;
    uint64_t buttons = 0;        // first bitplane of the held buttons
    bool attack() const { return (buttons & 1) != 0; }

    // Writes the view angles and reads them back. Pitch is clamped to
    // [-89, 89]. Yaw is written in the game's own range: this build keeps
    // it in [0, 360), so a yaw bound above 180 gets one there.
    // False if not finite, if the readback differs, or if writing is stopped
    // (see writable).
    bool set_angles(float pitch, float yaw);

    // Moves the player: forward and left in [-1, 1], relative to the yaw the
    // command carries. The game moves an axis only while its key is held, by
    // the amount in forwardmove/leftmove (measured live), so this holds each
    // axis's key by its sign and writes the amounts; what was pressed is
    // replaced (other keys let go, subtick key presses and analog deltas
    // cleared). Read back. A failed write can leave part of it done, so
    // callers stop writing on false.
    bool set_move(float forward, float left);
    // Keep a movement direction chosen at a different view angle.
    bool set_move_at(float from_yaw, float forward, float left);
    // The completed movement of the preceding command, for actions that
    // sample it before accepting this command's direction.
    struct Move {
        uint32_t number = 0, pawn = 0;
        float yaw = 0, forward = 0, left = 0;
        bool precedes(const Command& c) const {
            return pawn && pawn == c.pawn && number + 1 == c.number && (forward || left);
        }
    } previous;
    Move completed_move() const;
    float move_yaw = 0;           // yaw at the last successful set_move
    float forward = 0, left = 0;   // the move the game built (keys), or what was written
    // Presses ability slot 0-3 in this command, as a key press would. The
    // game decides whether it casts. Read back.
    bool press_ability(int slot);
    // Holds back a press of ability slot 0-3 in this command: its key out of
    // every bitplane of both button records and of the subtick steps, and
    // its bit out of the message's execute_ability_indices. Read back.
    bool hold_ability(int slot);
    // Whether this command holds ability slot 0-3's key (the held plane, as
    // the game built it or as written since).
    bool holds_ability(int slot) const;
    bool ability_input = false;    // current ability input owns this command's aim
    bool defended = false;         // another assist already covered this command
    bool moved = false;            // set_move wrote this call
    // Presses the primary attack (IN_ATTACK) in this command, held and as a
    // new press, in both button records. The game decides whether it fires.
    // Read back.
    bool press_attack();
    // Presses reload (IN_RELOAD) the same way: held and as a new press, in
    // both button records. Read back.
    bool press_reload();
    // A button (layout's k*Key) held and pressed this command, in both
    // records, with the has-bits that make them count. Read back.
    bool press_key(uint64_t key);
    // A held key, any transition in either record, or a subtick edge
    // belongs to the player. An unreadable record cannot establish idle.
    enum class Input { Unknown, Idle, Active };
    Input input(uint64_t key) const;
    // Only the release edge of a key: the changed plane of either record,
    // not held, not in the third plane, in no subtick step. A command right
    // after one that pressed the key can carry this from the press alone.
    bool released_only(uint64_t key) const;
    // Writes the command's client tick (CBaseUserCmdPB client_tick), read
    // back: the tick the server rewinds other players to for this command's
    // shots (game/lagcomp). The game sets it on every command, so its
    // has-bit is already on.
    bool set_tick(int tick);
    // Takes the primary attack out of this command (hold fire), read back.
    // Only the protobuf's first bitplane. True when
    // there was nothing to take.
    bool release_attack();
    // Holds back the primary attack entirely: its bit out of every bitplane
    // of both button records and of the subtick steps, so neither the held
    // state nor a press edge reaches the server. Read back.
    bool hold_attack();
    // The same for any button (layout's k*Key).
    bool hold_key(uint64_t key);

    // Set by the app: false once the watchdog saw writes being undone.
    bool writable = true;
    // What was written this call, for the watchdog.
    bool wrote = false;
    float wrote_pitch = 0, wrote_yaw = 0;
    bool released = false;       // release_attack() took the attack out
    uintptr_t angles = 0;        // the CMsgQAngle written to
    uintptr_t button_msg = 0;    // the CInButtonStatePB, 0 when absent
    uintptr_t entry = 0;         // the CUserCmd
    uintptr_t base = 0;          // its CBaseUserCmdPB
    float bound_yaw = 0;         // the yaw as the game built it: its range
};

namespace command {
// Binds the command at `entry` (a CUserCmd in the ring). False, with `why`,
// when a pointer is unreadable or the values are not plausible.
bool bind(uintptr_t entry, Command& out, const char** why = nullptr);
} // namespace command

// Game thread: the command CreateMove just built. Subscribers edit it in
// place; a fault switches the subscriber off like any other.
inline Event<Command&> on_command{"command"};

} // namespace gk::game
