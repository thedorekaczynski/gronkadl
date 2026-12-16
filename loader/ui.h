// loader/ui.h - an immediate-mode control kit for the loader's window: each
// frame the screens call these with an id and a box; hover, press, focus and
// every eased value live here between frames, keyed by the id.
#pragma once
#include "loader/paint.h"
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gk::loader {

struct Input {
    float mx = -1e6f, my = -1e6f;   // DIPs in the window's card
    bool down = false;              // the left button is held
    bool pressed = false;           // went down this frame
    bool released = false;          // came up this frame
    float wheel = 0;                // notches this frame, up positive
    bool ctrl = false, shift = false;
    std::vector<uint32_t> keys;     // virtual keys pressed this frame
    std::wstring chars;             // printable characters typed this frame
};

enum class Cursor : uint8_t { Arrow, Hand, IBeam };
enum class Style : uint8_t { Primary, Outline, Quiet, Danger };
enum class Edit : uint8_t { None, Changed, Commit, Cancel };

// A control's corners: buttons, fields, steppers. Boxes of rows take 10, the card 12.
inline constexpr float kRadius = 8;

uint32_t hash_id(std::string_view s, uint32_t seed = 2166136261u);

class Ui {
public:
    explicit Ui(Paint& p) : p(p) {}
    Paint& p;
    Input in;
    float dt = 1 / 60.f;
    double time = 0;
    bool reduced = false;           // reduced motion: values jump to their targets
    Color accent = rgb(0xef3b3b);
    Cursor cursor = Cursor::Arrow;
    bool blocked = false;           // an overlay takes the pointer

    void frame(float dt_);          // before drawing
    void finish();                  // after: clears this frame's input
    bool animating() const { return moving_; }
    void keep_animating() { moving_ = true; }

    uint32_t id(std::string_view s) const { return hash_id(s); }
    uint32_t id(std::string_view s, size_t i) const { return hash_id(s, (uint32_t)(2166136261u ^ (i * 16777619u))); }

    // An eased value: starts at `target` the first time it's asked for
    // (or at `from` when given) and moves towards it. Higher speed is faster.
    float ease(uint32_t id, float target, float speed = 14.f);
    float ease_from(uint32_t id, float from, float target, float speed = 14.f);

    bool over(const Rect& r) const { return !blocked && r.has(in.mx, in.my); }
    // A clickable box: true when pressed and released inside it.
    bool press(uint32_t id, const Rect& r, bool enabled = true);
    float hover(uint32_t id, const Rect& r, bool enabled = true);   // 0..1, eased
    bool is_active(uint32_t id) const { return active_ == id; }

    bool button(uint32_t id, const Rect& r, std::wstring_view label, Style s, bool enabled = true, int icon = -1);
    bool icon_button(uint32_t id, const Rect& r, Icon i, bool enabled = true, float size = 16, Color tint = pal::dim,
                     float radius = kRadius);
    // A label for whatever is under the pointer at `r`, shown after a short
    // rest; drawn by tips() once the frame's controls are drawn.
    void tip(uint32_t id, const Rect& r, std::wstring_view text);
    void tips();
    bool toggle(uint32_t id, const Rect& r, bool& v);
    bool stepper(uint32_t id, const Rect& r, int& v, int lo, int hi, int step, std::wstring_view unit);
    Edit field(uint32_t id, const Rect& r, std::wstring& s, std::wstring_view placeholder, size_t max = 120,
               const Font& f = {13});
    void focus(uint32_t id, bool select_all = true);
    bool focused(uint32_t id) const { return focus_ == id; }
    void blur() { focus_ = 0; }

    // A scrolling region: wheel over `view` scrolls; returns the offset.
    float scroll(uint32_t id, const Rect& view, float content);
    void scroll_to_end(uint32_t id);
    void scrollbar(uint32_t id, const Rect& view, float content);

private:
    struct Scroll { float at = 0, target = 0, max = 0; };
    std::unordered_map<uint32_t, float> values_;
    std::unordered_map<uint32_t, Scroll> scrolls_;
    uint32_t active_ = 0, focus_ = 0;
    bool moving_ = false;
    size_t caret_ = 0, anchor_ = 0;
    float caret_blink_ = 0, field_scroll_ = 0;
    bool focus_select_ = false;
    uint32_t tip_id_ = 0, tip_seen_ = 0;   // the tip under the pointer: last frame's, this frame's
    double tip_since_ = 0;
    Rect tip_rect_{};
    std::wstring tip_text_;
};

} // namespace gk::loader
