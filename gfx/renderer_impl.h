// gfx/renderer_impl.h - the renderer's private state, shared by renderer.cpp
// (shapes, submission), text.cpp (fonts) and images.cpp (atlases).
#pragma once
#include "gfx/renderer.h"
#include <d3d11.h>
#include <dwrite_3.h>
#include <wrl/client.h>
#include <string>
#include <unordered_map>

namespace gk::gfx {
using Microsoft::WRL::ComPtr;

enum : int { ModeShape = 0, ModeText = 1, ModeImage = 2, ModeShadow = 3, ModeArc = 4 };

// Text is baked at four horizontal sub-pixel phases, so glyphs keep their
// fractional positions instead of snapping to whole pixels one by one (which
// is what makes small UI text look unevenly spaced).
constexpr int kPhases = 4;
// Latin-1 plus the symbols UI text uses, in the unused control slots 1..31.
int glyph_slot(uint32_t cp);
uint32_t slot_codepoint(int slot);

struct GlyphImage { Rect uv{}; float left = 0, top = 0, w = 0, h = 0; };
struct Glyph { float advance = 0; GlyphImage ph[kPhases]; };
struct Font {
    FontSpec spec;
    float bake = 1;             // physical px per logical unit
    float em = 0;               // physical em size
    float baseline = 0, height = 0;   // logical
    float tab_advance = 0;      // physical, for tabular digits
    float design_to_px = 0;     // physical px per design unit
    const std::unordered_map<uint16_t, int16_t>* kern = nullptr;   // slot pair -> design units
    Glyph glyph[256];
    std::unordered_map<uint32_t, Glyph> extra;   // code points beyond the slots
    const Glyph* find(uint32_t cp) const {
        if (cp >= 256 || cp < 32) {
            if (auto it = extra.find(cp); it != extra.end()) return &it->second;
        }
        return &glyph[glyph_slot(cp)];
    }
};

struct Batch { UINT start, count; ID3D11ShaderResourceView* texture; Rect clip; };
struct Stream { std::vector<Vertex> mesh; std::vector<Batch> batches; };
struct Layer { Stream ch[2]; std::vector<Rect> clips; };

struct Atlas {
    static constexpr int kSize = 2048;
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11ShaderResourceView> view;
    int x = 1, y = 1, row = 0;
};
struct ImageSlot { int atlas = -1; Rect uv{}; int w = 0, h = 0; };

struct Face {
    ComPtr<IDWriteFontFace> face;
    std::unordered_map<uint16_t, int16_t> kern;
    bool kern_done = false;
};

struct Renderer::Impl {
    Renderer& r;
    explicit Impl(Renderer& owner) : r(owner) {}

    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11Buffer> vertices, constants;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11DepthStencilState> depth;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11ShaderResourceView> font_view;
    ComPtr<ID3D11ShaderResourceView> white;   // 1x1 white for untextured batches
    UINT capacity = 0;
    bool ready = false;
    std::string error;

    Layer layers[kLayers];
    std::vector<Vertex> upload;
    Stats stats{};

    // fonts
    ComPtr<IDWriteFactory5> dwrite;
    ComPtr<IDWriteInMemoryFontFileLoader> memory_loader;
    std::unordered_map<std::string, Face> faces;   // "family/weight"
    std::vector<Font> fonts;
    uint64_t fonts_version = 0;
    Face* face_for(const FontSpec& spec);
    void compute_kerning(Face& f);

    // images
    std::vector<Atlas> atlases;
    std::vector<ImageSlot> images;   // index = ImageId - 1

    Layer& L() { return layers[r.layer_]; }
    Stream& S() { return L().ch[(int)r.channel_]; }
    void emit(const Vertex* v, ID3D11ShaderResourceView* tex);
    bool culled(Rect phys) const;
    void sdf(Rect p, Color c, float radius, float stroke, float mode, ID3D11ShaderResourceView* tex, Rect uv,
             float grow, const Color* corners = nullptr);
    void glyph(const Glyph& g, float x, float baseline, float k, Color color);
};

} // namespace gk::gfx
