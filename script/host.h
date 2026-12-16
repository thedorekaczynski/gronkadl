// script/host.h - Lua scripts: found in the scripts folder, run on their own
// thread, each in its own sandboxed VM (script/vm.h), allowed only what its
// header asks for (script/header.h) and the user approved.
//
// Threads. The script thread owns every VM and calls every script. What the
// menu and the HUD need crosses over in two kinds of objects:
//   View  - one script as the Scripts page lists it, immutable once
//           published; a new one replaces it when anything shown changes.
//   Box   - what a loaded script put in front of the user, shared by both
//           threads for as long as that load lives: its menu page (settings,
//           buttons, readouts) and its HUD panels (where they sit, their size,
//           the latest drawing). Settings are written by the menu and read by
//           the script, like every cfg::Var; readouts and drawings change hands
//           under the box's lock.
// The menu asks for changes (approve, reload, ...) with commands, run in
// order on the script thread.
//
// The script API itself (what Lua sees) is in docs/scripting.md.
#pragma once
#include "core/base.h"
#include "platform/settings.h"
#include "script/header.h"
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace gk::script {

// ---- what a script draws ------------------------------------------------------------

// A colour as a script names it: a theme colour (so it follows the accent and
// theme) or a fixed one.
struct Ink {
    enum Theme : uint8_t { Fixed, Text, Label, Muted, Faint, Accent, Good, Warn, Bad, Info } theme = Text;
    Color rgba{};       // Fixed only
    float alpha = 1;
};

enum class Font : uint8_t { Caption, Small, Body, Title, Heading, Display, Number };
enum class Align : uint8_t { Left, Center, Right };

struct Op {
    enum Kind : uint8_t { Text, Rect, Line, Circle, Graph, Tip } kind = Text;
    Font font = Font::Body;
    Align align = Align::Left;
    bool fill = true;              // Graph: shade under the line
    float x = 0, y = 0, w = 0, h = 0;
    float width = 1;               // Line, Graph: thickness; Rect/Circle: 0 = filled, else the stroke
    float radius = 0;              // Rect corners; Circle's radius
    Ink ink, ink2;                 // Graph: ink2 shades the fill
    uint32_t str = 0, str_len = 0; // Text: into Frame::chars. Tip: its title
    uint32_t first = 0, count = 0; // Graph: into values (and times when it has them). Tip: into rows
    bool has_times = false;
    float lo = 0, hi = 0;          // Graph: the value range shown
    uint32_t pre = 0, pre_len = 0, suf = 0, suf_len = 0;   // Graph's readout: "$" 45,463.78 " USD"
    int decimals = 2;
    enum Change : uint8_t { Percent, Difference, NoChange } change = Percent;   // Graph's "since then"
};

struct TipRow { uint32_t label, label_len, value, value_len; Ink ink; };

// A mark at a point in the world, projected on the render thread each frame.
struct Marker {
    V3 at{};
    Ink ink;
    float size = 4;
    enum Shape : uint8_t { Dot, Diamond, Ring } shape = Dot;
    float lift = 0;                // drawn this many units above `at`; the distance is still to `at`
    bool distance = false;         // the distance from you after the text
    uint32_t str = 0, str_len = 0;
};

// A circle lying flat in the world (a radius on the ground), projected on the
// render thread each frame.
struct Ring {
    V3 at{};                       // its centre
    float radius = 0;              // units
    Ink ink;
    float width = 2;               // pixels
    float fill = 0;                // 0..1: the inside shaded at this fraction of the colour's alpha
    uint32_t str = 0, str_len = 0; // a label at its nearest edge to you
};

// One panel's drawing, in body coordinates (0,0 = the body's top left).
struct PanelDraw {
    int panel = -1;                    // index into Box::panels
    uint32_t first_op = 0, ops = 0;
    // A list panel's rows (label, value, detail, on) instead of ops.
    struct Row { uint32_t label, label_len, value, value_len, detail, detail_len; bool on; };
    std::vector<Row> rows;
    double pulse_at = -1;              // gk::now() when hud.pulse was last called for it
};

struct Frame {
    std::vector<PanelDraw> panels;
    std::vector<Marker> markers;
    std::vector<Ring> rings;
    std::vector<Op> ops;
    std::vector<TipRow> tips;
    std::vector<float> values;
    std::vector<double> times;         // unix seconds, one per value of a graph that has them
    std::string chars;
    std::string_view text(uint32_t at, uint32_t len) const { return std::string_view(chars).substr(at, len); }
};

// ---- what a loaded script shows -------------------------------------------------------

struct Widget {
    enum Kind : uint8_t { Card, Setting, Button, Stat, Note } kind = Setting;
    std::string key, label, help, text;      // text: a Card's title, a Note's words, a Stat's initial value
    std::unique_ptr<cfg::Var> var;           // Setting
    std::vector<std::string> names;          // a Choice's options (var points at them)
    std::vector<const char*> name_ptrs;
    int button = -1;                         // Button: the Lua function's slot
};

struct PanelSpot {
    std::string id, title, empty;
    bool list = false, resizable = true;
    uint32_t icon = 0;                       // a ui::Icon code point
    float min_w = 120, min_h = 40, max_w = 1600, max_h = 1200;
    std::unique_ptr<cfg::Bool> shown;
    std::unique_ptr<cfg::Int> x, y, w, h;
    std::string shown_label;
};

struct Box {
    std::string file;                         // which script
    std::vector<std::unique_ptr<Widget>> widgets;   // fixed after the load
    std::vector<std::unique_ptr<PanelSpot>> panels; // fixed after the load

    // Readouts and the drawing, both ways under `mu`.
    std::mutex mu;
    std::vector<std::string> stats;           // by widget index (Stat only)
    std::shared_ptr<const Frame> frame;
    std::vector<int> clicks;                  // Button widget indices, oldest first
    std::vector<int> presses;                 // Key setting indices whose key went down
    double frame_clock = 0;                   // the script thread's now() when the frame was made

    bool has_page() const { return !widgets.empty(); }
    uint32_t settings_version() const;        // changes when any setting or panel spot does
    Widget* find(std::string_view key);
};

// ---- one script, as listed ----------------------------------------------------------------

enum class State : uint8_t {
    Off,        // switched off on the Scripts page
    Invalid,    // the header can't be read
    Waiting,    // asks for permissions not approved yet
    Denied,     // asked, and the user said no
    Running,
    Failed,     // didn't load (a syntax error, an error at the top level)
    Stopped,    // stopped after kMaxErrors errors
};

constexpr int kMaxErrors = 3;

struct View {
    std::string file;                         // "crypto.lua"
    Header header;
    State state = State::Off;
    std::string error;                        // the last error, or why it can't run
    int errors = 0;
    std::vector<Permission> unapproved;       // what approval would add (Waiting, Denied)
    bool changed_permissions = false;         // it was approved before with a different set
    bool example = false;                     // shipped with gronkadl
    bool switched_off = false;                // its own switch is off (Off may also be `all`)
    size_t memory = 0;                        // bytes in its VM
    float cost_ms = 0;                        // its calls, ms per second (averaged)
    std::vector<std::string> output;          // its last lines of print()
    std::shared_ptr<Box> box;                 // null unless loaded
};

// ---- the host -------------------------------------------------------------------------

// The switch for every script (the config's scripts.enabled). Off: none runs
// and each gets on_unload("off"); on again: each runs as its own switch says.
extern cfg::Bool all;

// The worker: on ev::startup and ev::shutdown (app/main wires them).
void start();
void stop();

// Any thread: the scripts as of now, sorted by name, and a number that grows
// whenever the list or any View in it changes.
uint64_t views(std::vector<std::shared_ptr<const View>>& out);

// Commands from the menu, by file name.
void approve(const std::string& file);    // grants exactly what it asks
void deny(const std::string& file);
void revoke(const std::string& file);     // back to Waiting
void enable(const std::string& file, bool on);
void reload(const std::string& file);
void reload_all();                        // every script read again, the folder scanned now
void restore_examples();                  // writes the shipped scripts back (overwrites changes to them)
void open_folder();                       // Explorer on the scripts folder
void click(const std::shared_ptr<Box>& box, int widget);
// Any thread: the key of a script's own key setting went down (input).
void press(const std::shared_ptr<Box>& box, int widget);

// The folder scripts live in (data folder\scripts).
std::string folder();

// 45463.776 -> "45,463.78": what fmt.number gives scripts, and the graph
// readout shows.
std::string format_number(double v, int decimals);
// Game units as metres: "7.5 m" under 10 m (after rounding), "12 m" past it.
std::string format_distance(double units);

// How the menu's fonts measure, for hud.text_width and hud.font_height: the
// render side hands a new set over whenever its fonts are baked. Until then
// an estimate is used.
struct TextMetrics {
    std::function<float(std::string_view)> width[7];   // by Font
    float height[7]{};
};
void set_text_metrics(std::shared_ptr<const TextMetrics> m);

// For the harness and tests: a host that doesn't watch the folder or start a
// thread; step() runs one pass of the loop at `now`.
void start_manual(const std::string& dir);
void step(double now);

} // namespace gk::script
