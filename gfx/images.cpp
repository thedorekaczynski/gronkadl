// Images: decoded RGBA packed into 2048x2048 atlases; drawn through the SDF
// shader, so any image can take rounded corners or a circle crop.
#include "gfx/renderer_impl.h"
#include <wincodec.h>
#include <cstring>

namespace gk::gfx {

ImageId Renderer::add_image(const uint8_t* rgba, int w, int h) {
    Impl& m = *d_;
    if (!m.ready || !rgba || w <= 0 || h <= 0 || w > Atlas::kSize - 2 || h > Atlas::kSize - 2) return 0;
    Atlas* a = m.atlases.empty() ? nullptr : &m.atlases.back();
    if (a && a->x + w + 1 > Atlas::kSize) { a->x = 1; a->y += a->row + 1; a->row = 0; }
    if (!a || a->y + h + 1 > Atlas::kSize) {
        Atlas fresh;
        D3D11_TEXTURE2D_DESC d{}; d.Width = d.Height = Atlas::kSize; d.MipLevels = d.ArraySize = 1;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(m.dev->CreateTexture2D(&d, nullptr, &fresh.tex)) ||
            FAILED(m.dev->CreateShaderResourceView(fresh.tex.Get(), nullptr, &fresh.view))) return 0;
        m.atlases.push_back(std::move(fresh));
        a = &m.atlases.back();
    }
    // Premultiplied-free straight alpha; a 1px transparent gutter around each
    // image keeps bilinear sampling from bleeding a neighbour in.
    const D3D11_BOX box{(UINT)a->x, (UINT)a->y, 0, (UINT)(a->x + w), (UINT)(a->y + h), 1};
    m.ctx->UpdateSubresource(a->tex.Get(), 0, &box, rgba, (UINT)w * 4, 0);
    ImageSlot slot;
    slot.atlas = (int)m.atlases.size() - 1; slot.w = w; slot.h = h;
    const float k = 1.f / Atlas::kSize;
    slot.uv = {a->x * k, a->y * k, w * k, h * k};
    a->x += w + 1; a->row = std::max(a->row, h);
    m.images.push_back(slot);
    return (ImageId)m.images.size();
}

ImageId Renderer::add_png(std::span<const uint8_t> png) {
    ComPtr<IWICImagingFactory> factory; ComPtr<IWICStream> stream; ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame; ComPtr<IWICFormatConverter> conv;
    UINT w = 0, h = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(png.data()), (DWORD)png.size())) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(factory->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) ||
        FAILED(conv->GetSize(&w, &h)) || !w || !h) return 0;
    std::vector<uint8_t> rgba(size_t(w) * h * 4);
    if (FAILED(conv->CopyPixels(nullptr, w * 4, (UINT)rgba.size(), rgba.data()))) return 0;
    return add_image(rgba.data(), (int)w, (int)h);
}

ImageInfo Renderer::image_info(ImageId id) const {
    if (id <= 0 || id > (int)d_->images.size()) return {};
    const ImageSlot& s = d_->images[id - 1];
    return {s.w, s.h};
}

void Renderer::image(Rect r, ImageId id, Color tint, float radius, Rect uv) {
    Impl& m = *d_;
    if (id <= 0 || id > (int)m.images.size() || tint.a <= .001f) return;
    const ImageSlot& s = m.images[id - 1];
    const Rect sub{s.uv.x + s.uv.w * uv.x, s.uv.y + s.uv.h * uv.y, s.uv.w * uv.w, s.uv.h * uv.h};
    const float k = scale_;
    m.sdf({r.x * k, r.y * k, r.w * k, r.h * k}, tint, radius * k, 0, ModeImage, m.atlases[s.atlas].view.Get(), sub, 0);
}

void Renderer::texture(Rect r, ID3D11ShaderResourceView* view, Color tint, float radius, Rect uv) {
    Impl& m = *d_;
    if (!view || tint.a <= .001f) return;
    const float k = scale_;
    m.sdf({r.x * k, r.y * k, r.w * k, r.h * k}, tint, radius * k, 0, ModeImage, view, uv, 0);
}

ID3D11Device* Renderer::device() const { return d_->dev.Get(); }
ID3D11DeviceContext* Renderer::context() const { return d_->ctx.Get(); }

} // namespace gk::gfx
