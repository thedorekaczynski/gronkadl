// ui/internal.h - the UI engine's state, shared by the ui/*.cpp files only.
//
// Immediate mode: widgets are function calls each frame; what persists between
// frames is keyed by a hash of the widget's label and the ID stack (animation
// values, scroll positions, which popover is open, which field has focus).
#pragma once
#include "ui/ui.h"
#include "gfx/input.h"
#include "gfx/renderer.h"
#include <cstdarg>
#include <unordered_map>
#include <vector>

namespace gk::ui {
// Frame entry points, for the shell and the harness.
void begin_frame(gfx::Renderer& r, gfx::Input& in, double time);
void end_frame();
}

namespace gk::ui::detail {

using gfx::Renderer;

// ---- ids -----------------------------------------------------------------------------
uint64_t hash(const void* data, size_t n, uint64_t seed);
uint64_t id_of(const char* s);
uint64_t id_of(int i);
// The visible part of a label: everything before "##".
const char* shown_end(const char* s);
bool icontains(const char* hay, const char* needle);

// ---- interaction -----------------------------------------------------------------------
struct Press { bool hovered = false, held = false, pressed = false, clicked = false, right = false, double_click = false; };
// Press inside makes `id` active; release inside the same element is a click.
Press behave(uint64_t id, Rect r, bool allow_disabled = false);
bool mouse_in(Rect r);
bool blocked();   // under an open popover, or inside begin_disabled

// ---- motion -----------------------------------------------------------------------------
// First-order approach: state colours and opacities. `tau` is the time
// constant (s); the value settles in about 3 tau.
float ease(uint64_t key, float target, float tau);
float ease_bool(uint64_t key, bool on, float tau = 0);
// Critically damped spring: positions and sizes that move (plates, knobs,
// scroll). Smooth start and stop, no overshoot.
float spring(uint64_t key, float target, float response = .11f);
// A spring for a screen position: it springs the distance from `origin` (the
// window, the control) so moving the window carries the highlight with it
// instead of leaving it to chase its new place.
float spring_from(uint64_t key, float origin, float target, float response = .11f);
void snap(uint64_t key, float value);
// A value kept between frames under `key` (a scroll target, a highlight):
// what snap() last stored, or `first` the first time. Not ease(key, x, 0),
// which jumps to x every frame.
float held(uint64_t key, float first);
// Ease-out cubic of a 0..1 progress.
inline float out_cubic(float t) { t = clamp01(t); const float u = 1 - t; return 1 - u * u * u; }

// ---- layers ----------------------------------------------------------------------------------
enum : int { kLayerHud = 0, kLayerMenu = 1, kLayerPopover = 10, kLayerTooltip = 14 };

// ---- popovers ----------------------------------------------------------------------------
constexpr int kMaxPopovers = 4;
struct Layout {
    float x = 0, w = 0, y = 0;   // the current column: rows go at (x, y) and are w wide
    Rect clip{};                 // hit clip
    Color bg{};                  // what rows sit on (label fades blend into it)
};
// A row's label is drawn late: gear() may still claim room beside the control.
struct PendingLabel {
    bool set = false;
    char text[128]{};
    Point at{};
    float maxw = 0, lit = 1;
    Color bg{};
    Icon icon = Icon::None;
    Point icon_at{};
    float hover = 0;
    float alpha = 1;              // the opacity when the row was laid out (disabled rows)
    // An unbound switch, hovered: a faint key after the label that opens
    // its key menu, drawn only when the label's room (after any gear or
    // swatch took theirs) still holds it.
    cfg::Var* hint = nullptr;
    uint64_t hint_id = 0;
    Rect row{};
    const char* help = nullptr;
    uint64_t id = 0;
};
struct Popover {
    uint64_t id = 0;
    uint64_t opened = 0;         // frame
    double t0 = 0;
    Rect rect{}, prev{};         // this frame's (being built) and last frame's
    Point origin{};              // where it grows from (its anchor)
    bool seen = false;
    // while drawing it
    Layout saved{};
    int saved_layer = 0;
    gfx::Renderer::Mark mark{};
    Rect box{};
    float width = 0;
};

// ---- text editing -------------------------------------------------------------------------
struct Edit {
    uint64_t id = 0;              // the field these buffers belong to
    char buf[256]{};              // live text
    char restore[256]{};          // what Esc goes back to
    char undo[256]{};             // Ctrl+Z swaps this with buf
    int undo_caret = 0;
    double last_edit = -1;
    int caret = 0, anchor = 0;    // byte offsets; anchor != caret is a selection
    float scroll = 0;
    double blink = 0;             // last edit/move, so the caret stays solid while typing
    bool selecting = false;       // mouse drag selection
};

// ---- the value clipboard (right-click Copy / Paste) ---------------------------------------
struct ValueClip { cfg::Type type{}; size_t size = 0; unsigned char bytes[cfg::Text::kCap]{}; char text[96]{}; };

// ---- per-row recording, for the harness ----------------------------------------------------
struct Item { uint64_t id; Rect rect, clip; char kind; bool cut; char label[48]; const cfg::Var* var = nullptr; };

struct Card {
    bool open = false, shown = false, titled = false, title_match = false;
    float top = 0, x = 0, w = 0;
    int col = 0;
    char title[96]{};
    char tag[48]{};               // quiet, at the title's right
    char prefix[48]{};            // the page, when search shows cards from several pages
    int pills = 0;
};

struct Ctx {
    Renderer* r = nullptr;
    gfx::Input* in = nullptr;
    double time = 0, last_time = 0;
    float dt = 1.f / 60;
    uint64_t frame = 0;

    uint64_t ids[32]{}; int nid = 0;
    uint64_t active = 0;          // pressed, until release
    uint64_t focus = 0;           // keyboard focus: a field
    uint64_t pending_focus = 0;   // a field pressed this frame; focused next frame, after the
                                  // field losing focus has had its press-away commit
    uint64_t capture = 0;         // a key chip listening
    bool pointer_blocked = false;
    bool focus_seen = false, capture_seen = false;
    uint64_t last_id = 0; Rect last_rect{}; bool last_hovered = false;

    Popover pops[kMaxPopovers]; int npop = 0; int depth = 0;

    struct Anim { float v, vel; uint64_t seen; };
    std::unordered_map<uint64_t, Anim> anims;

    Layout lay;
    // two-column masonry; a page may name the column (ui::column), -1 = the shorter
    int ncols = 1; float colx[2]{}, coly[2]{}, colw = 0;
    int force_col = -1;
    // The page's scroll: where its content's top is drawn this frame, and a
    // part of it (content coordinates) to scroll into view next frame.
    float content_top = 0;
    Rect reveal{}; bool reveal_set = false;
    Card card;
    const char* filter = nullptr;
    const char* title_prefix = nullptr;
    int gear_inline = 0;
    int disabled = 0;
    float alpha = 1;
    int dstack[16]{}; int ndstack = 0;

    // the row just drawn, for gear() and tooltip()
    uint64_t row_id = 0; Rect row_rect{}, row_ctrl{};
    cfg::Var* row_var = nullptr;
    PendingLabel label;

    // tooltip
    uint64_t tip_owner = 0, tip_shown = 0; double tip_since = 0; bool tip_set = false;
    char tip[320]{}; Point tip_at{}; Rect tip_anchor{};
    float tip_alpha = 0;
    Rect tip_rect{};

    Edit edit;
    ValueClip clip;
    cfg::Var* menu_var = nullptr;     // the right-click menu's setting
    Rect menu_row{};
    Point menu_at{};
    int menu_depth = 0;
    int menu_mode = 0;                // bind mode chosen before a key exists
    double menu_value = 0;            // a number's or choice's bind value, the same
    // the colour picker's HSV, kept while it is open so hue survives grey
    uint64_t pick_id = 0; float pick_h = 0, pick_s = 0, pick_v = 0; Color pick_last{};
    char pick_hex[16]{};
    int cursor = 0;                   // 0 arrow, 1 text, 2 hand, 3 resize-we, 4 resize-ns, 5 nwse, 6 nesw, 7 move

    std::vector<Item> items;
};
extern Ctx g;

inline Renderer& R() { return *g.r; }
inline gfx::Input& In() { return *g.in; }
inline const Palette& C() { return colors(); }
inline const Metrics& M() { return metrics(); }
inline Color A(Color c) { c.a *= g.alpha; return c; }   // the current opacity (disabled rows)
inline float font_h(int f) { return g.r->font_height(f); }
float tw(const char* s, int f, const char* end = nullptr);

// ---- drawing helpers shared by the components ----------------------------------------------
void text(Point p, const char* s, Color c, int f, const char* end = nullptr);
// Text cut to maxw by fading its end out over `bg`; true when it was cut.
bool text_fade(Point p, const char* s, Color c, int f, float maxw, Color bg);
void icon(Point center, Icon i, Color c, int f = F_Icon);
void focus_ring(Rect r, float radius, float a);
void vfmt(char* out, size_t n, const char* fmt, va_list va);
int wrap(const char* s, int f, float maxw, const char** starts, const char** ends, int cap);

// ---- rows ----------------------------------------------------------------------------------
struct RowSpec {
    const char* label;
    const char* help = nullptr;
    Icon icon = Icon::None;
    float ctrl_w = 0;            // 0 = the standard control width
    float ctrl_h = 0;            // 0 = the standard control height
    float height = 0;            // 0 = the standard row height
    float lit = 1;               // label brightness: switches dim their label when off
    cfg::Var* var = nullptr;     // bound setting: right-click menu, search by path
    bool stacked = false;        // control on a second line, full width (sliders)
    char kind = 'r';
};
struct RowOut { uint64_t id; Rect row, label, ctrl; bool hovered; Press press; };
// Lays out a row and draws its label. False when filtered out: draw nothing.
bool row(const RowSpec& spec, RowOut& out);
void flush_label();
void record(uint64_t id, Rect r, char kind, const char* label, bool cut);
bool card_visible();
// The content area: cards go into `ncols` columns starting at (x, y).
void begin_columns(float x, float w, float y, int ncols, float gap);
void end_card();
float columns_bottom();

// ---- popovers ------------------------------------------------------------------------------
bool popover_open(uint64_t id);      // open at the current depth
void open_popover(uint64_t id, Point origin);
void close_popover();                // closes the current level and its children
void close_all_popovers();
bool any_popover();
bool over_popover(Point p);
// Places a box of size (w, h) next to `anchor`, inside the screen.
Rect place(Rect anchor, float w, float h, bool beside);
// begin_popover draws the frame and switches layout into it; returns false
// when `id` is not open. end_popover sizes the frame to what was drawn.
bool begin_popover(uint64_t id, Rect anchor, float width, bool beside = false);
void end_popover();

// ---- shared controls (controls.cpp) ------------------------------------------------------
bool switch_at(uint64_t id, Rect r, bool on, const Press& p);
// A button in `r`: its plate in `style`, the label and icon centred.
bool button_at(uint64_t id, Rect r, const char* label, Style style, Icon ic);
// `zero`: the value's text at 0 ("Off"), or null for the number. `bound`:
// the setting whose bind chip goes beside the value.
bool slider_core(uint64_t id, const RowOut& row, float* v, float lo, float hi, bool log, float step, bool integer,
                 const char* fmt, const char* zero = nullptr, cfg::Var* bound = nullptr);
// A setting's bind as a chip ending at `right`, centred on `cy` (click it
// to change the bind): its rect, or none while the setting has no bind.
Rect bind_chip(cfg::Var* var, uint64_t id, float right, float cy, Rect row);
// The value a number's or choice's bind sets, as a row in its right-click
// menu: a slider like the setting's own, or its options. True when changed.
bool bind_value(cfg::Var& var, double* value);
// `helps`: each option's tooltip in the open list (null entries have none).
// `locked`: options shown greyed and never picked (bit i: option i), each
// with `why` as its tooltip.
bool select_core(uint64_t id, Rect box, int* v, const char* const* names, int count, bool hovered,
                 const char* const* helps = nullptr, uint32_t locked = 0, const char* why = nullptr);
bool segmented_core(uint64_t id, Rect box, int* v, const char* const* names, int count);
bool color_core(uint64_t id, Rect swatch, Color* c);
void checker(Rect r, float radius);
void swatch(Rect r, Color c, float radius);
bool key_chip(uint64_t id, Rect box, int* vk, bool allow_mouse);
// Where a label's key hint goes: just after its text.
Rect key_hint_rect(const PendingLabel& l);
// The right-click menu of a setting row.
void context_menu_for(cfg::Var* var, Rect row);
void draw_context_menu();
void draw_tooltip();

// ---- text fields (field.cpp) -----------------------------------------------------------
struct FieldResult { bool changed = false, committed = false, cancelled = false, focused = false; };
FieldResult field(uint64_t id, Rect box, char* buf, size_t cap, int font, const char* placeholder, bool numeric = false,
                  float pad_left = 8);
// Focus a field from code (the slider's value box) and select its text.
void focus_field(uint64_t id, const char* text);

} // namespace gk::ui::detail
