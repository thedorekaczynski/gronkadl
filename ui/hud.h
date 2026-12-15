// ui/hud.h - what is drawn on the game screen, outside the menu: floating
// panels (the keybinds list, the spectator list) and notifications. Call
// from ev::draw_hud.
//
// Everything here is placed the same way: while the menu is open, drag it by
// any part. It snaps to the screen's edges and centre lines and to the other
// HUD items' edges, with a guide line showing what it lined up with; hold Alt
// to place it freely. Positions are settings, so they save with the config.
// A position of -1 means the item's default spot.
#pragma once
#include "platform/settings.h"
#include "ui/ui.h"
#include <span>

namespace gk::ui {

struct PanelRow {
    const char* label;            // left
    const char* value;            // right
    const char* detail = nullptr; // faint, just left of the value
    bool on = true;               // lit or dimmed: the colour eases between them
};

struct PanelLook {
    // Shown in place of rows while the menu is open, so an empty panel can
    // still be placed; with the menu closed an empty panel is not drawn.
    const char* empty = nullptr;
    float home_y = .38f;          // its default spot: at the left, this far down the screen; when
                                  // taken, the first free spot below it (then the next column)
    float pulse = 0;              // 0..1: the edge lights in the accent (something new arrived)
};

// A small titled card sized to its rows.
void panel(const char* title, Icon icon, std::span<const PanelRow> rows, cfg::Int& x, cfg::Int& y,
           const PanelLook& look);
inline void panel(const char* title, Icon icon, std::span<const PanelRow> rows, cfg::Int& x, cfg::Int& y,
                  const char* empty = nullptr) {
    panel(title, icon, rows, x, y, PanelLook{empty});
}

// A card the person can resize: while the menu is open a grip at its bottom
// right corner drags the body's size, kept in `w` and `h`.
struct PanelSize {
    cfg::Int* w = nullptr;
    cfg::Int* h = nullptr;
    Point min{120, 40}, max{1600, 1200};
};

// A titled card whose body the caller draws (a script's panel): `key` tells
// cards with the same title apart, `body` is the body's size (taken from
// `size` when it is given). Returns the body on screen, or an empty rect when
// the card isn't drawn (no body and the menu closed). Draw into it on
// kLayerHud, Front channel, as this leaves them.
Rect panel_body(uint64_t key, const char* title, Icon icon, Point body, cfg::Int& x, cfg::Int& y,
                const PanelLook& look, const PanelSize* size = nullptr);

// The pointer, when it is over `r` on the game screen: only while the menu
// is open (the game owns the mouse otherwise) and nothing of the menu covers
// it. For hover readouts on HUD items.
bool hud_pointer(Rect r, Point& at);

// A readout beside the pointer, above everything on the HUD: a title, then
// label / value rows (a value may be tinted).
struct ReadoutRow {
    const char* label;
    const char* value;
    Color tint{};
    bool tinted = false;
};
void readout(Point at, const char* title, std::span<const ReadoutRow> rows);

// The notification stack: platform/notice posts, shown for `seconds` each
// (problems twice as long). The newest sits at the stack's anchor; older ones
// are pushed away from it. Placed in the right half, cards line up on their
// right edges; in the bottom half, the stack grows upward.
void notices(cfg::Int& x, cfg::Int& y, float seconds);

} // namespace gk::ui
