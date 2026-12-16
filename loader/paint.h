// loader/paint.h - what the loader's window is drawn with: Direct2D shapes,
// DirectWrite text in Geist (embedded), the G mark at its true geometry, and
// line icons. Everything is in DIPs; the device context carries the DPI.
#pragma once
#include <d2d1_3.h>
#include <dwrite_3.h>
#include <wrl/client.h>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

namespace gk::loader {
using Microsoft::WRL::ComPtr;

struct Color { float r = 0, g = 0, b = 0, a = 0; };
constexpr Color rgb(uint32_t hex, float a = 1) {
    return {((hex >> 16) & 255) / 255.f, ((hex >> 8) & 255) / 255.f, (hex & 255) / 255.f, a};
}
constexpr Color white(float a) { return {1, 1, 1, a}; }
constexpr Color with_alpha(Color c, float a) { return {c.r, c.g, c.b, c.a * a}; }
Color mix(Color a, Color b, float t);

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    float r() const { return x + w; }
    float b() const { return y + h; }
    float cx() const { return x + w / 2; }
    float cy() const { return y + h / 2; }
    bool has(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
    Rect inset(float dx, float dy) const { return {x + dx, y + dy, w - 2 * dx, h - 2 * dy}; }
    Rect inset(float d) const { return inset(d, d); }
};

enum class Weight : int { Regular = 400, Medium = 500, SemiBold = 600 };
struct Font {
    float size = 13;
    Weight weight = Weight::Regular;
    bool mono = false;   // hashes only: the system's Consolas
};
enum class Align : uint8_t { Left, Center, Right };

enum class Icon : uint8_t {
    Sliders, Minus, Close, ChevronRight, Check, Plus, Folder, Copy, Download, Warning,
};

// The palette: graphite and white lines, one accent.
namespace pal {
inline constexpr Color bg = rgb(0x0d0e10);
inline constexpr Color line = white(0.08f);
inline constexpr Color line_strong = white(0.16f);
inline constexpr Color ink = rgb(0xeceef2);
inline constexpr Color dim = rgb(0x8e929c);
inline constexpr Color faint = rgb(0x5d616b);
inline constexpr Color hover = white(0.04f);
inline constexpr Color press = white(0.07f);
inline constexpr Color warn = rgb(0xf0b44a);
// The load's outcome: the check and its ring, the X and its ring.
inline constexpr Color ok = rgb(0x22c55e);
inline constexpr Color bad = rgb(0xef4444);
} // namespace pal

class Paint {
public:
    // Fonts from the exe's resources; false when DirectWrite can't take them.
    bool init(ID2D1Factory1* d2d, IDWriteFactory5* dw);
    void begin(ID2D1DeviceContext* dc);
    void end();
    ID2D1DeviceContext* dc() const { return dc_; }

    void fill(const Rect& r, Color c);
    void fill_round(const Rect& r, float radius, Color c);
    void stroke_round(const Rect& r, float radius, Color c, float width = 1);
    void line(float x0, float y0, float x1, float y1, Color c, float width = 1);
    void fill_circle(float cx, float cy, float radius, Color c);
    void stroke_circle(float cx, float cy, float radius, Color c, float width = 1);
    // An arc from angle a0 to a1 (radians, clockwise from 12 o'clock).
    void arc(float cx, float cy, float radius, float a0, float a1, Color c, float width = 1);
    void dashed_round(const Rect& r, float radius, Color c, float width = 1);
    // Open strokes through n points (x, y pairs), round caps and joins, drawn
    // only along their first `progress` (0..1) of length: a line drawing itself.
    void polyline(const float* xy, int n, float progress, Color c, float width);

    // The G, `size` DIPs across its ink, centred on (cx, cy).
    void mark(float cx, float cy, float size, Color c);
    void icon(Icon i, float cx, float cy, float size, Color c, float width = 1.4f);

    // One line (or wrapped, when `wrap`) of text in a box.
    void text(std::wstring_view s, const Rect& r, const Font& f, Color c, Align a = Align::Left, bool wrap = false);
    float measure(std::wstring_view s, const Font& f);
    // Height of wrapped text at a width.
    float measure_height(std::wstring_view s, const Font& f, float width);
    // One line of text: the x of the caret before character `i`, and the
    // character boundary nearest `x`.
    float caret_x(std::wstring_view s, const Font& f, size_t i);
    size_t hit_index(std::wstring_view s, const Font& f, float x);

    // A soft drop shadow for a rounded box (the window).
    void shadow(const Rect& r, float radius, float blur, float dy, float opacity);

    void push_clip(const Rect& r);
    void pop_clip();

    ID2D1Factory1* factory() const { return d2d_; }

private:
    IDWriteTextFormat* format(const Font& f);
    IDWriteTextLayout* layout(std::wstring_view s, const Font& f, float width, Align a, bool wrap);
    ID2D1SolidColorBrush* brush(Color c);
    ID2D1PathGeometry* icon_path(Icon i);

    ID2D1Factory1* d2d_ = nullptr;
    IDWriteFactory5* dw_ = nullptr;
    ID2D1DeviceContext* dc_ = nullptr;
    ComPtr<ID2D1SolidColorBrush> brush_;
    ID2D1Device* brush_device_ = nullptr;
    ComPtr<IDWriteFontCollection1> geist_;
    ComPtr<IDWriteInMemoryFontFileLoader> loader_;
    ComPtr<IDWriteTypography> tabular_;
    ComPtr<ID2D1PathGeometry> mark_;
    ComPtr<ID2D1StrokeStyle1> round_, dash_;
    std::unordered_map<uint32_t, ComPtr<IDWriteTextFormat>> formats_;
    std::unordered_map<std::wstring, ComPtr<IDWriteTextLayout>> layouts_;
    std::unordered_map<int, ComPtr<ID2D1PathGeometry>> icons_;
    ID2D1Device* shadow_device_ = nullptr;
    ComPtr<ID2D1Effect> shadow_fx_;
    ComPtr<ID2D1Bitmap1> shadow_src_;
    Rect shadow_rect_{};
    float shadow_dpi_ = 0;
};

} // namespace gk::loader
