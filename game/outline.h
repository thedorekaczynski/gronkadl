#pragma once
// game/outline - the game's own outline pass for heroes (docs/chams.md).
//
// Every frame each player pawn asks one function in client.dll how it is
// outlined: a mode, a colour, an edge width and how far up its fill
// reaches. The pawn's update hands that answer to the outline manager
// (CCitadelOutlineManager), which draws it with the game's own outline
// shaders. The function is found as the one that reads the console
// variable citadel_player_outline_enemies (by name), and checked by its one
// caller, which sets the width's and the fill's defaults (4 and -1) just
// before the call. The app hooks it (app/outline.cpp) and hands each answer
// to `on_decide`, on the game's main thread.
#include "core/base.h"
#include "core/mem.h"
#include "platform/event.h"
#include <cstdint>

namespace gk::game::outline {

// The modes, as seen drawn in a match.
enum Mode : uint32_t {
    None = 0,
    Visible = 1,      // an edge, where the pawn is in sight
    Through = 2,      // the pawn filled with the colour, through walls and in sight
    Suppressed = 3,   // nothing drawn (the local player's)
};

struct Look {
    uint32_t mode = None;
    uint32_t rgba = 0;   // r, g, b, a bytes, red the lowest
    float width = 4;     // the edge
    // How far up the fill reaches, 0 to 1. Below 0 the outline manager fills
    // to the pawn's health over its maximum (the game's own default).
    float fill = -1;
};

// A colour as the outline stores it.
uint32_t pack(Color c);

struct Found {
    uintptr_t decide = 0;   // uint32_t (pawn, uint32_t* rgba, float* width, float* fill)
    uintptr_t caller = 0;   // the pawn's outline update that calls it
    char why[160] = "";
    explicit operator bool() const { return decide != 0; }
};
Found locate(mem::Module client);

// The fill's material. The outline pass fills with
// materials/dev/glow_health_color.vmat (shader outline_buffer), whose
// constants draw the part below the fill line at 0.2 alpha and the part
// above it at none. Its handle lives in a slot of the client's material
// precache table, found by the material's name: the table's code stores the
// name, then the slot's address 0x10 further on.
uintptr_t fill_slot(mem::Module client, char* why, size_t n);
// The same material's text with the part below the line at `alpha` over
// the scene dimmed by 1 - alpha (the shader adds the colour times its alpha
// to the scene times its brightness), so 1 is one flat colour; the part
// above the line as the game's.
void fill_text(float alpha, char* out, size_t n);
// Puts a made material's handle (game/material) in the fill slot, or the
// game's own back with 0. False when the slot isn't known.
bool use_fill(uintptr_t handle);

// The game's main thread, each pawn each frame: the game's answer in
// `look`. A subscriber that changes it sets `changed`.
struct Ask {
    uintptr_t pawn = 0;
    Look look;
    bool changed = false;
};
inline Event<Ask&> on_decide{"outline"};

} // namespace gk::game::outline
