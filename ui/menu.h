// ui/menu.h - the UI's frame, for the app (and the harness).
//
//   ui::begin(renderer, input, now(), width_px, height_px);
//   ... the game overlay draws here (layer 0) ...
//   ui::draw_menu();
//   ui::end();
//   renderer.render(target);
#pragma once
#include "core/base.h"
#include "gfx/input.h"
#include "gfx/renderer.h"

namespace gk::ui {

// Starts a frame: picks the scale (screen height and menu.scale), bakes fonts
// when it changes, drains input.
void begin(gfx::Renderer& r, gfx::Input& in, double time, float width_px, float height_px);
void draw_menu();
void end();

bool menu_visible();
void show_menu(bool visible);
void toggle_menu();
// Opens the menu on "Category/Page[/Tab]" (as menu.page keeps it); a name it
// lacks falls back as a saved page would. Render thread.
void open_page(const char* where);
// The menu window (logical units), and whether a point is over the menu or one
// of its popovers: the app keeps those clicks from the game.
Rect menu_rect();
bool menu_covers(Point p);
// The cursor the UI wants (an IDC_* resource id).
const wchar_t* cursor();
// Logical units per pixel of this frame.
float scale();
// How far the page shown last frame runs past its area (logical units; 0 when
// it fits without scrolling).
float content_overflow();

} // namespace gk::ui
