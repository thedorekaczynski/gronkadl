// ui/art.h - pictures from the game art atlas (assets/game_art.png, from
// tools/game_art.py), usable wherever an Icon goes: a row, a card's title,
// a page in the page column, a menu item.
//
//   ui::Icon i = ui::art::icon(cell.x, cell.y, cell.w, cell.h, ui::art::Look::Glyph);
//   ui::toggle(setting, i);
//
// The atlas ships inside the binary (assets.rc) and is uploaded on first use.
// Where it can't be (no resource, a renderer that failed), an art Icon draws
// nothing and the row keeps its layout.
#pragma once
#include "ui/ui.h"
namespace gk::gfx { class Renderer; }

namespace gk::ui::art {

enum class Look : uint8_t {
    Glyph,     // white on transparent (ability icons): takes the row's colour, like a font icon
    Picture,   // its own colours (portraits, cards): only the row's opacity
};

// The Icon for an atlas cell, in atlas pixels. The same cell gives the same
// Icon. UI thread.
Icon icon(int x, int y, int w, int h, Look look);
bool is_art(Icon i);
// Draws an art Icon filling `at` with renderer `r`: for drawing over the
// world (ESP), whose renderer isn't the menu's. A glyph takes `tint`; a
// picture only its alpha. False when there's no atlas. Render thread.
bool draw(gfx::Renderer& r, Rect at, Icon i, Color tint, float radius = 0);

} // namespace gk::ui::art

namespace gk::ui::detail {
// Draws an art Icon at the size the icon font `f` stands for. False when `i`
// isn't art (the caller draws a glyph).
bool draw_art(Point center, Icon i, Color c, int f);
} // namespace gk::ui::detail
