#include "gfx/blur.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>

namespace gk::gfx {
using Microsoft::WRL::ComPtr;

namespace {
// A full-screen triangle from the vertex id; no vertex buffer.
// `shrink` box-filters `down` x `down` source texels into one: at 2 the
// output texel's centre is the corner of a 2x2 block, so one bilinear tap
// averages it exactly; at 4, four such taps.
// `gauss` takes pairs of taps between texels, weighted so one bilinear
// fetch gives both texels' share (half the fetches of a plain loop).
constexpr char kShader[] = R"(
cbuffer P : register(b0) { float2 texel; float2 dir; float sigma; float radius; float straight; float down; };
Texture2D src : register(t0); SamplerState smp : register(s0);
struct V { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
V vertex(uint id : SV_VertexID) {
    V o; float2 uv = float2((id << 1) & 2, id & 2);
    o.uv = uv; o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1); return o;
}
float4 shrink(V i) : SV_TARGET {
    if (down < 3) return src.Sample(smp, i.uv);
    float2 o = texel;
    return .25 * (src.Sample(smp, i.uv + float2(-o.x, -o.y)) + src.Sample(smp, i.uv + float2(o.x, -o.y)) +
                  src.Sample(smp, i.uv + float2(-o.x, o.y)) + src.Sample(smp, i.uv + float2(o.x, o.y)));
}
float g(float x) { return exp(-x * x / (2 * sigma * sigma)); }
float4 gauss(V i) : SV_TARGET {
    float4 sum = src.Sample(smp, i.uv); float total = 1;
    [loop] for (float k = 1; k <= radius; k += 2) {
        float w1 = g(k), w2 = g(k + 1), w = w1 + w2;
        float2 d = dir * texel * (k + w2 / w);
        sum += (src.Sample(smp, i.uv + d) + src.Sample(smp, i.uv - d)) * w;
        total += 2 * w;
    }
    float4 c = sum / total;
    if (straight > .5) c.rgb = c.a > 1e-4 ? c.rgb / c.a : 0;
    return c;
}
)";

struct Params { float texel[2], dir[2], sigma, radius, straight, down; };

struct Target {
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11ShaderResourceView> srv;
    int w = 0, h = 0;
    bool make(ID3D11Device* dev, int width, int height) {
        if (w == width && h == height && tex) return true;
        tex.Reset(); rtv.Reset(); srv.Reset();
        D3D11_TEXTURE2D_DESC d{};
        d.Width = (UINT)width; d.Height = (UINT)height; d.MipLevels = d.ArraySize = 1;
        // 16-bit float: a wide soft gradient blurred in 8 bits bands visibly.
        d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(dev->CreateTexture2D(&d, nullptr, &tex)) || FAILED(dev->CreateRenderTargetView(tex.Get(), nullptr, &rtv)) ||
            FAILED(dev->CreateShaderResourceView(tex.Get(), nullptr, &srv))) {
            tex.Reset(); rtv.Reset(); srv.Reset(); w = h = 0;
            return false;
        }
        w = width; h = height;
        return true;
    }
};
} // namespace

// ---- Blur -----------------------------------------------------------------------------------
struct Blur::Impl {
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> shrink, gauss;
    ComPtr<ID3D11Buffer> cb;
    ComPtr<ID3D11SamplerState> smp;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11BlendState> opaque;
    bool ready = false;
    Target slots[kSlots][2];

    void pass(ID3D11PixelShader* ps, ID3D11ShaderResourceView* src, Target& dst, const Params& p) {
        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(ctx->Map(cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) { memcpy(m.pData, &p, sizeof p); ctx->Unmap(cb.Get(), 0); }
        ID3D11ShaderResourceView* none = nullptr;
        ctx->PSSetShaderResources(0, 1, &none);
        ctx->OMSetRenderTargets(1, dst.rtv.GetAddressOf(), nullptr);
        const D3D11_VIEWPORT vp{0, 0, (float)dst.w, (float)dst.h, 0, 1};
        ctx->RSSetViewports(1, &vp);
        ctx->PSSetShader(ps, nullptr, 0);
        ctx->PSSetShaderResources(0, 1, &src);
        ctx->Draw(3, 0);
    }
};

Blur::Blur() : d_(std::make_unique<Impl>()) {}
Blur::~Blur() = default;
bool Blur::ready() const { return d_->ready; }

bool Blur::init(ID3D11Device* device, ID3D11DeviceContext* context) {
    Impl& m = *d_;
    m.dev = device; m.ctx = context;
    ComPtr<ID3DBlob> v, s, g, err;
    const UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL3;
    if (FAILED(D3DCompile(kShader, sizeof kShader - 1, nullptr, nullptr, nullptr, "vertex", "vs_4_0", flags, 0, &v, &err)) ||
        FAILED(D3DCompile(kShader, sizeof kShader - 1, nullptr, nullptr, nullptr, "shrink", "ps_4_0", flags, 0, &s, &err)) ||
        FAILED(D3DCompile(kShader, sizeof kShader - 1, nullptr, nullptr, nullptr, "gauss", "ps_4_0", flags, 0, &g, &err)))
        return false;
    if (FAILED(device->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &m.vs)) ||
        FAILED(device->CreatePixelShader(s->GetBufferPointer(), s->GetBufferSize(), nullptr, &m.shrink)) ||
        FAILED(device->CreatePixelShader(g->GetBufferPointer(), g->GetBufferSize(), nullptr, &m.gauss)))
        return false;
    D3D11_BUFFER_DESC cb{};
    cb.ByteWidth = sizeof(Params); cb.Usage = D3D11_USAGE_DYNAMIC;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER; cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    D3D11_RASTERIZER_DESC rs{};
    rs.FillMode = D3D11_FILL_SOLID; rs.CullMode = D3D11_CULL_NONE; rs.DepthClipEnable = TRUE;
    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(device->CreateBuffer(&cb, nullptr, &m.cb)) || FAILED(device->CreateSamplerState(&sd, &m.smp)) ||
        FAILED(device->CreateRasterizerState(&rs, &m.raster)) || FAILED(device->CreateBlendState(&bd, &m.opaque)))
        return false;
    m.ready = true;
    return true;
}

Blur::Result Blur::run(int slot, ID3D11ShaderResourceView* source, int w, int h, float sigma, int down, bool straight) {
    Impl& m = *d_;
    if (!m.ready || !source || w <= 0 || h <= 0 || slot < 0 || slot >= kSlots) return {};
    down = down >= 4 ? 4 : down >= 2 ? 2 : 1;
    const int sw = std::max(1, (w + down - 1) / down), sh = std::max(1, (h + down - 1) / down);
    Target& a = m.slots[slot][0];
    Target& b = m.slots[slot][1];
    if (!a.make(m.dev, sw, sh) || !b.make(m.dev, sw, sh)) return {};

    auto* ctx = m.ctx;
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(m.vs.Get(), nullptr, 0);
    ctx->GSSetShader(nullptr, nullptr, 0); ctx->HSSetShader(nullptr, nullptr, 0); ctx->DSSetShader(nullptr, nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, m.cb.GetAddressOf());
    ctx->PSSetSamplers(0, 1, m.smp.GetAddressOf());
    ctx->RSSetState(m.raster.Get());
    ctx->OMSetBlendState(m.opaque.Get(), nullptr, 0xffffffff);
    ctx->OMSetDepthStencilState(nullptr, 0);

    // The blur is measured in the small texture's pixels.
    const float s = std::max(sigma / down, .01f);
    const float radius = std::min(std::ceil(s * 3), 63.f);
    Params p{};
    p.texel[0] = 1.f / w; p.texel[1] = 1.f / h;
    p.down = (float)down;
    m.pass(m.shrink.Get(), source, a, p);
    p.texel[0] = 1.f / sw; p.texel[1] = 1.f / sh;
    p.sigma = s; p.radius = radius;
    p.dir[0] = 1; p.dir[1] = 0;
    m.pass(m.gauss.Get(), a.srv.Get(), b, p);
    p.dir[0] = 0; p.dir[1] = 1;
    p.straight = straight ? 1.f : 0.f;
    m.pass(m.gauss.Get(), b.srv.Get(), a, p);

    ID3D11ShaderResourceView* none = nullptr;
    ctx->PSSetShaderResources(0, 1, &none);
    ID3D11RenderTargetView* no_target = nullptr;
    ctx->OMSetRenderTargets(1, &no_target, nullptr);
    return {a.srv.Get(), sw, sh};
}

// ---- Offscreen --------------------------------------------------------------------------------
struct Offscreen::Impl { Target t; };
Offscreen::Offscreen() : d_(std::make_unique<Impl>()) {}
Offscreen::~Offscreen() = default;
bool Offscreen::size(ID3D11Device* device, int w, int h) { return d_->t.make(device, std::max(1, w), std::max(1, h)); }
void Offscreen::clear(ID3D11DeviceContext* context, float r, float g, float b, float a) {
    if (!d_->t.rtv) return;
    const float c[4] = {r, g, b, a};
    context->ClearRenderTargetView(d_->t.rtv.Get(), c);
}
ID3D11RenderTargetView* Offscreen::target() const { return d_->t.rtv.Get(); }
ID3D11ShaderResourceView* Offscreen::view() const { return d_->t.srv.Get(); }
int Offscreen::width() const { return d_->t.w; }
int Offscreen::height() const { return d_->t.h; }

} // namespace gk::gfx
