// gfx/blur.h - a Gaussian blur of a texture on the GPU: depth of field and
// frosted glass.
//
// Two passes (across, then down) at 1, 1/2 or 1/4 of the source's size,
// after a box downsample. Each use keeps its own textures (a slot), so
// several blurred images can be drawn in one frame: the result stays valid
// until that slot runs again.
//
// Something drawn over transparent black (an offscreen layer) holds
// premultiplied colour; `straight` turns the result back into straight alpha,
// which is what Renderer::texture blends.
#pragma once
#include <memory>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11ShaderResourceView;
struct ID3D11RenderTargetView;

namespace gk::gfx {

class Blur {
public:
    Blur();
    ~Blur();
    Blur(const Blur&) = delete;

    bool init(ID3D11Device* device, ID3D11DeviceContext* context);
    bool ready() const;

    struct Result { ID3D11ShaderResourceView* view = nullptr; int w = 0, h = 0; };
    // `sigma` in pixels of the source; `down` 1, 2 or 4.
    Result run(int slot, ID3D11ShaderResourceView* source, int w, int h, float sigma, int down, bool straight);

    static constexpr int kSlots = 4;

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

// A texture you draw into with a Renderer and then sample: an offscreen layer.
class Offscreen {
public:
    Offscreen();
    ~Offscreen();
    Offscreen(const Offscreen&) = delete;
    // (Re)creates it at w x h pixels when the size changed. BGRA, 8 bits.
    bool size(ID3D11Device* device, int w, int h);
    void clear(ID3D11DeviceContext* context, float r = 0, float g = 0, float b = 0, float a = 0);
    ID3D11RenderTargetView* target() const;
    ID3D11ShaderResourceView* view() const;
    int width() const;
    int height() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

} // namespace gk::gfx
