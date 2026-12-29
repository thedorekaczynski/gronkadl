// ui/ui.h - the component library. Everything a feature needs to put its
// settings in the menu, and nothing else: features include this, never gfx/.
//
// A feature's page is a function that draws cards of rows:
//
//   static void draw() {
//       ui::card("Targeting");
//       ui::toggle(s_enabled, ui::Icon::aim);      // label, help, default, bind: all from the setting
//       if (ui::gear()) {                          // secondary options behind a cog on that row
//           ui::slider(s_smooth);
//           ui::end_gear();
//       }
//       ui::slider(s_fov);
//       ui::choice(s_bone);                        // segmented when it fits, a dropdown when not
//       ui::card("Status");
//       ui::stat("Target", "%s", name);
//   }
//   static ui::Page page{"Combat", "Aim", "General", draw, ui::Icon::aim};
//
// Rules the library keeps so pages cannot come out inconsistent:
//   * a page is cards in one or two columns; a card is rows; a row is a label
//     and one control, right-aligned, one height
//   * help is a tooltip, never a paragraph
//   * every row bound to a setting answers right-click with the same menu:
//     key bind (switches), reset to default, copy, paste
//   * secondary options go behind a gear, never inline
//   * live readouts are stat() rows or a status() pill on the card title
#pragma once
#include "platform/settings.h"
#include "ui/theme.h"

namespace gk::gfx { class Renderer; }
#include <initializer_list>
#include <string>

namespace gk::ui {

// ---- pages -----------------------------------------------------------------------
// Category (a rail icon) / page (a row in the page column) / tab (the pill row
// over the content). Several Pages with the same path draw in one tab, in
// `order`. Categories: Combat, Visuals, Heroes, Interface, Developer, Settings.
enum PageFlags { Wide = 1 };   // one column of full-width cards
struct Page {
    Page(const char* category, const char* page, const char* tab, void (*draw)(), Icon icon = Icon::None,
         int flags = 0, int order = 0);
    // A page made at run time (a script's) leaves the menu when destroyed.
    // Render thread, outside the menu's drawing.
    ~Page();
    Page(const Page&) = delete;
    Page& operator=(const Page&) = delete;
    const char *category, *page, *tab;
    void (*draw)();
    Icon icon;
    int flags, order;
    // Optional, set before the menu first draws:
    const char* section = nullptr;            // a heading in the page column above the first page of a run
    bool (*pinned)(const char* page) = nullptr;   // true: listed first, under "Playing" (the hero you are)
    Page* next = nullptr;
    static Page* first();
};
// The page being drawn: one draw function can serve many pages (a page per
// hero) by asking which one it is.
const char* page_name();

// ---- cards -----------------------------------------------------------------------
// Starts a card; the previous one (if any) ends. Returns false when the whole
// card is filtered out by a search: drawing it is then skipped cheaply.
bool card(const char* title);
bool card(const char* title, const char* tag);   // a quiet tag at the title's right ("Werewolf form")
// The cards after this go in column `c` (0 left, 1 right) until the next call
// or the end of the page; -1 goes back to whichever column is shorter. With
// one column (a narrow menu) every card stacks and this changes nothing.
void column(int c);
enum class Tone { Neutral, Good, Warn, Bad, Info, Accent };

// ---- rows bound to settings --------------------------------------------------------
// All return true when the user changed the value this frame.
bool toggle(cfg::Bool& v, Icon icon = Icon::None);
// A number's slider ends at its top() (a limit something else sets) and
// shows the value that applies; a choice's locked options are greyed, carry
// the lock's reason and can't be picked.
bool slider(cfg::Float& v, Icon icon = Icon::None);
bool slider(cfg::Int& v, Icon icon = Icon::None);
bool choice(cfg::Choice& v, Icon icon = Icon::None);   // segmented if it fits, else select
bool select(cfg::Choice& v, Icon icon = Icon::None);   // always a dropdown
bool color(cfg::Color& v, Icon icon = Icon::None);
bool keybind(cfg::Key& v, Icon icon = Icon::None);
// A setting's key, as a page of binds lists it: the setting's name (and the
// value the key sets, on a slider or choice), its key (click to change;
// Backspace clears it, which removes the bind), Hold or Toggle, and a cross
// that removes it.
void bind_row(cfg::Var& target, Icon icon = Icon::None);
bool text(cfg::Text& v, const char* placeholder = nullptr, Icon icon = Icon::None);
// A switch with a colour swatch beside it (an ESP element and its colour).
bool toggle_color(cfg::Bool& on, cfg::Color& c, Icon icon = Icon::None);

// ---- rows on plain values (runtime state, not saved) -------------------------------------
bool toggle(const char* label, bool* v, const char* help = nullptr, Icon icon = Icon::None);
bool slider(const char* label, float* v, float lo, float hi, const char* fmt = "%.2f", const char* help = nullptr);
bool slider(const char* label, int* v, int lo, int hi, const char* fmt = "%d", const char* help = nullptr);
bool select(const char* label, int* v, std::initializer_list<const char*> names, const char* help = nullptr);
// Tabs across the card, picking what the rows under them show: the index in
// `v`. A view, not a setting.
bool tabs(const char* id, int* v, const char* const* names, int count);
bool select(const char* label, int* v, const char* const* names, int count, const char* help = nullptr,
            Icon icon = Icon::None);
bool input(const char* label, char* buf, size_t cap, const char* placeholder = nullptr, const char* help = nullptr);

// ---- gears -------------------------------------------------------------------------
// gear() hangs a cog on the row just drawn; true while its popover is open (or
// a search is showing the gear's rows inline). Pair with end_gear().
bool gear(const char* help = nullptr);
void end_gear();

// ---- actions -------------------------------------------------------------------------
enum class Style { Secondary, Primary, Danger, Ghost };
bool button(const char* label, Style style = Style::Secondary, const char* help = nullptr, Icon icon = Icon::None);
// A button that can have a key: right-click it to set one, and the key shows
// on it. The caller hears the key itself (it isn't a click here).
bool button(const char* label, cfg::Key& key, Style style = Style::Secondary, const char* help = nullptr,
            Icon icon = Icon::None);
// A row of buttons under one label: the index clicked, or -1.
int buttons(const char* label, std::initializer_list<const char*> names, const char* help = nullptr);

// Buttons side by side under the last row, wrapping when the card is narrow:
// the index clicked, or -1. For a card's own commands (Open folder,
// Refresh), not a setting's.
struct Action { const char* label; Icon icon = Icon::None; const char* help = nullptr; Style style = Style::Secondary; };
int actions(std::initializer_list<Action> list);

// ---- things switched on and off ----------------------------------------------------------
// A row for something the caller switches on and off (a script): its icon
// and name as any row's, a faint version beside the name, a line under it,
// plain text at the right, and the switch. Not a setting: the caller owns
// the state and acts on what item() returns.
struct Item {
    const char* id;                    // unique in the card
    Icon icon = Icon::None;
    const char* title = "";
    const char* meta = nullptr;        // beside the title, faint: "1.0"
    const char* line = nullptr;        // under it, cut with a fade (whole in the tooltip)
    const char* trouble = nullptr;     // in place of the line, in `trouble_tone`
    Tone trouble_tone = Tone::Bad;
    const char* side = nullptr;        // at the right, before the switch: "Web, Screen"
    const char* side_help = nullptr;   // its tooltip
    bool on = false;
    bool openable = false;             // clicking the row opens it
    bool open = false;                 // opened: the row stays lit while what it opened shows
    bool locked = false;               // the switch doesn't move
    bool movable = false;              // up and down arrows before the switch: a place in a list
    bool first = false, last = false;  // which way it can't move
    bool gear = false;                 // room for a gear() hung on it next
    cfg::Var* var = nullptr;           // the setting the switch shows: right-click as any bound row
    const char* help = nullptr;        // its tooltip
};
struct ItemResult { bool flipped = false, opened = false; int moved = 0; /* -1 up, +1 down */ };
ItemResult item(const Item& it);

// Under the row just drawn: what it asks for before it is switched on, a line
// each (`fresh` ones marked new), and two buttons. 0: `yes`, 1: `no`, -1:
// neither yet. The page scrolls to show it when it first appears.
struct AskLine { Icon icon = Icon::None; const char* text = ""; bool fresh = false; };
int ask(const char* id, const char* heading, const AskLine* lines, int n, const char* yes, const char* no);

// Rows drawn between these sit in under the last row's text, with a thin
// rule at their left: a row's details. The page scrolls to show them when
// they first appear.
void begin_inset(const char* id);
void end_inset();

// A line of text with a small icon before it, wrapped.
void fact(Icon icon, const char* fmt, ...);
// The last `rows` lines of output in a monospaced box, newest at the bottom.
// A line that starts with "error" is red.
void console(const std::string* lines, int n, int rows);

// ---- read-only rows --------------------------------------------------------------------
void stat(const char* label, const char* fmt, ...);
// The same with an icon before the label, in line with the rows around it,
// and a tooltip: a summary row whose gear holds what it sums up.
void stat_icon(Icon icon, const char* label, const char* help, const char* fmt, ...);
void stat_tone(const char* label, Tone tone, const char* fmt, ...);
void note(const char* fmt, ...);
void callout(Tone tone, const char* fmt, ...);
void heading(const char* text);
// A free-drawing area the width of the card; returns its rect (logical units).
Rect canvas(float height);

// A free-drawing area that takes the pointer, for things dragged about in it
// (the ESP layout's preview). Draw with `r` in logical units; the drawing is
// clipped to the area until the next row. A press inside holds the pointer
// for the area until release, wherever it goes.
struct Area {
    Rect rect{};
    gfx::Renderer* r = nullptr;    // null when the area isn't shown (filtered out)
    Point mouse{}, press_at{};
    bool hovered = false, pressed = false, held = false, released = false, right = false, double_click = false;
};
Area area(const char* id, float height);
void end_area();   // ends the clip begun by area()
// The tooltip for a part of the area being drawn (a button in it), called
// while the pointer is over `part`: it waits and shows as a row's does,
// beside the part.
void area_tooltip(Rect part, const char* fmt, ...);

// The pointer over the game itself, where neither the menu nor a popover
// covers it: for things dragged on the screen while the menu is open (ESP
// elements on heroes). `wants`: the caller has something under the pointer;
// a press then claims the pointer for `id` until release, and the cursor
// shows a move. Logical units. Call in the HUD pass, before the menu.
struct Pointer {
    Point mouse{};
    bool pressed = false, held = false, released = false;
};
Pointer screen_pointer(const char* id, bool wants);

// ---- structure -------------------------------------------------------------------------
void push_id(const char* s);
void push_id(int i);
void pop_id();
// Rows between these are drawn dimmed and take no input.
void begin_disabled(bool disabled = true);
void end_disabled();
// Rows that apply only sometimes (a mode's own settings): shown, they slide
// open and the card grows to hold them; hidden, they fold away and take no
// room. Draw them only when begin_reveal returns true, then end_reveal().
// `name` keys the animation, like a row's label.
bool begin_reveal(const char* name, bool shown);
void end_reveal();
// The tooltip for the row just drawn (overrides its help).
void tooltip(const char* fmt, ...);

// Typing into a field or capturing a key: features must not treat key presses
// as their own while this is true.
bool typing();

// The UI's clock, in seconds: the time of the frame being drawn. For
// animations, so they step with the frames (the harness steps them).
double time();

} // namespace gk::ui
