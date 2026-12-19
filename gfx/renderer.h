// gfx/renderer.h - our 2D renderer: D3D11, one SDF shader, DirectWrite text.
//
// Every shape is a quad carrying its own local coordinates, half size, corner
// radius and stroke, so rounded rects, rings, capsules and soft shadows are
// exact and anti-aliased at any size with no tessellation. Text is baked by
// DirectWrite (grayscale, four sub-pixel phases) into an R8 atlas at the
// physical size it is drawn at. Images live in RGBA atlases.
//
// Coordinates are LOGICAL units; `scale` maps them to pixels. Drawing goes into
// layers (drawn in order: page, popovers, tooltips) and, inside a layer, two
// channels: what is drawn into Back appears under what is drawn into Front
// whatever the order of the calls, so a card can paint its background after
// it has laid out its rows.
#pragma once
#include "core/base.h"
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;
struct ID3D11ShaderResourceView;

namespace gk::gfx {

// Drawn in order. The UI's use: 0 the game overlay (ESP), 1 the menu, 2..5
// popovers by depth, 6 tooltips, 7 anything that must be on top.
enum : int { kLayers = 16, kLayerTop = kLayers - 1 };
enum class Channel : uint8_t { Back = 0, Front = 1 };

// ---- fonts ----------------------------------------------------------------------
enum class Weight : uint16_t { Regular = 400, Medium = 500, SemiBold = 600, Bold = 700 };
struct FontSpec {
    const char* family = "Figtree"; // "Figtree" and "Icons" are embedded; anything else is a system font
    Weight weight = Weight::Regular;
    float size = 13;                // logical units
    bool tabular = false;           // digits share one advance (values that change)
    // Code points beyond Latin-1 to bake (an icon font's glyphs).
    std::span<const uint32_t> extra{};
};
using FontId = int;

struct TextMetrics { float width, height, baseline; };

// ---- images -----------------------------------------------------------------------
using ImageId = int;   // 0 = none
struct ImageInfo { int w = 0, h = 0; };

struct Vertex {
    Point pos, uv;
    Color color;
    Point local, half;
    float radius, mode, stroke;
};

class Renderer {
public:
    Renderer();
    ~Renderer();
    Renderer(const Renderer&) = delete;

    bool init(ID3D11Device* device, ID3D11DeviceContext* context);
    bool ready() const;
    const char* error() const;

    // Fonts are baked at `bake` physical pixels per logical unit. The menu calls
    // this again when its scale changes so text stays 1:1 with the screen.
    bool set_fonts(std::span<const FontSpec> specs, float bake);
    // Grows by one each time the fonts are baked.
    uint64_t fonts_version() const;
    // A copy of a font's layout data (null for a font that isn't there): it
    // measures exactly as text_width does, on any thread, for as long as it
    // is held, whatever the renderer does meanwhile.
    std::shared_ptr<const class TextMeasure> measure(FontId f) const;
    int font_count() const;
    float font_height(FontId f) const;     // ascent + descent, logical
    float font_baseline(FontId f) const;   // top to baseline, logical
    float font_size(FontId f) const;

    // Images: decoded RGBA, packed into atlases on first use.
    ImageId add_image(const uint8_t* rgba, int w, int h);
    ImageId add_png(std::span<const uint8_t> png);
    ImageInfo image_info(ImageId id) const;

    // ---- frame ----
    void begin(float width_px, float height_px, float scale);
    float scale() const { return scale_; }
    float width() const { return width_ / scale_; }    // logical
    float height() const { return height_ / scale_; }
    void render(ID3D11RenderTargetView* target);

    void set_layer(int layer);
    int layer() const { return layer_; }
    void set_channel(Channel c);
    Channel channel() const { return channel_; }

    void push_clip(Rect r);
    void pop_clip();
    Rect clip() const;

    // A position in the current layer's draw stream, and after-the-fact edits
    // to everything drawn since: fades and slides of whole groups.
    struct Mark { size_t at[2]; int layer; };
    Mark mark() const;
    void fade_since(const Mark& m, float alpha);
    void shift_since(const Mark& m, float dx, float dy);
    // Scales everything since `m` about `origin` (logical). The SDF works in
    // quad-local coordinates, so shapes scale with their quads and stay exact.
    void scale_since(const Mark& m, Point origin, float k);

    // ---- shapes (logical units) ----
    void rect(Rect r, Color c, float radius = 0, float stroke = 0);
    // Per-corner colours: top-left, top-right, bottom-right, bottom-left.
    void gradient(Rect r, Color tl, Color tr, Color br, Color bl, float radius = 0);
    void vgradient(Rect r, Color top, Color bottom, float radius = 0) { gradient(r, top, top, bottom, bottom, radius); }
    void hgradient(Rect r, Color left, Color right, float radius = 0) { gradient(r, left, right, right, left, radius); }
    // A soft shadow under the rounded rect r: `blur` is its spread.
    void shadow(Rect r, float radius, float blur, Color c, Point offset = {0, 4});
    void circle(Point center, float radius, Color c, float stroke = 0);
    void line(Point a, Point b, Color c, float thickness = 1);
    // An arc of the circle (center, radius) with round ends, `thickness` wide,
    // from angle a0 sweeping `sweep` (radians; 0 points along +x, positive
    // turns clockwise on screen). Exact at any alpha: one shape, no segments.
    void arc(Point center, float radius, float a0, float sweep, Color c, float thickness = 1);
    void polyline(const Point* p, int n, Color c, float thickness = 1, bool closed = false);
    void triangle(Point a, Point b, Point c, Color col);      // flat fill
    void image(Rect r, ImageId id, Color tint = {1, 1, 1, 1}, float radius = 0, Rect uv = {0, 0, 1, 1});
    // A texture of someone else's (an offscreen render), drawn like an image.
    // It must stay alive until render() has run this frame.
    void texture(Rect r, ID3D11ShaderResourceView* view, Color tint = {1, 1, 1, 1}, float radius = 0, Rect uv = {0, 0, 1, 1});
    // The device and context the renderer was given, for offscreen passes.
    ID3D11Device* device() const;
    ID3D11DeviceContext* context() const;

    // ---- text ----
    // Draws from the top-left; returns the logical width drawn. `maxw` stops
    // before a glyph that would pass it.
    float text(Point p, std::string_view s, Color c, FontId f, float maxw = 1e9f);
    float text_width(std::string_view s, FontId f) const;
    // Fits `s` into maxw with an ellipsis. Returns true when it cut.
    bool text_fit(Point p, std::string_view s, Color c, FontId f, float maxw);
    void text_centered(Rect r, std::string_view s, Color c, FontId f);
    // How many bytes of `s` fit in `w`, and the x of a byte offset: text fields.
    size_t text_fit_count(std::string_view s, FontId f, float w) const;
    float text_x(std::string_view s, size_t byte_offset, FontId f) const;
    // One glyph (an icon) with its INK box centred on `center`: icons sit
    // optically centred whatever their advance and side bearings.
    void icon(Point center, uint32_t codepoint, Color c, FontId f);
    // The ink size of a glyph, logical.
    Point icon_size(uint32_t codepoint, FontId f) const;

    // Draw-call statistics of the last render, for the Developer page.
    struct Stats { size_t vertices, batches; size_t draws[kLayers]{}; };
    Stats stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
    float width_ = 0, height_ = 0, scale_ = 1;
    int layer_ = 0;
    Channel channel_ = Channel::Front;
    friend struct Impl;
};

// UTF-8 decoding shared with the text field.
uint32_t next_codepoint(const char*& p, const char* end);

// Renderer::measure's copy.
class TextMeasure {
public:
    ~TextMeasure();
    float width(std::string_view s) const;   // logical px, as Renderer::text_width
    float height() const;                    // ascent + descent, logical
    struct Data;

private:
    friend class Renderer;
    TextMeasure();
    std::unique_ptr<Data> d_;
};
} // namespace gk::gfx
