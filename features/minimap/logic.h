// features/minimap/logic.h - what one enemy's row on the game's minimap
// should say this update. Pure: no game memory, no settings.
//
// Only facts the client has right now change a row:
//   - dead by the player's data (or a networked pawn with no life): the row
//     says so (health 0), so the game draws its own death marker where it
//     would show the hero at all; the row isn't made visible;
//   - alive and networked: shown, at the pawn's position now, with its health
//     put back if the row still says dead (the server's row lags a respawn);
//   - alive but not networked: left to the game.
// A hero the client doesn't have is left alone.
#pragma once
#include <cstdint>

namespace gk::minimap {

struct Seen {
    bool found = false;        // a hero with the row's entity index
    int8_t living = -1;        // the player's data: 1 alive, 0 dead, -1 unread
    bool alive = false;        // the pawn: life state alive with health (as last networked)
    bool dormant = true;       // the pawn isn't networked right now
    int health = 0, max_health = 0;
    bool placed = false;       // its position now, as a row's bytes
    uint8_t x = 0, y = 0;
};

struct Edit {
    bool show = false;
    bool move = false;
    uint8_t x = 0, y = 0;
    bool set_health = false;
    uint8_t health = 0;
    bool any() const { return show || move || set_health; }
};

Edit decide(bool visible, uint8_t row_health, const Seen& s);

// Health as a row's byte, the way the game reads it (0..255 of the
// maximum): at least 1 while there is any, so it never reads as dead.
uint8_t health_byte(int health, int max_health);

} // namespace gk::minimap
