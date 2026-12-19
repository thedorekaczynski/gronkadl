#include "gfx/renderer_impl.h"
#include "gfx/state.h"
#include <d3dcompiler.h>
#include <array>
#include <cstring>

namespace gk::gfx {

namespace {
// One shader for everything. A quad knows its rect-local position, half size,
// corner radius and stroke; the pixel shader evaluates the rounded-rect SDF.
// Modes: 0 shape (fill or ring), 1 text (R8 coverage), 2 image, 3 shadow,
// 4 arc. The shadow is the SDF passed through a Gaussian's CDF, which is what
// a blurred rounded rect looks like, rather than a linear ramp. An arc is the
// exact distance to a circle's arc with round ends (the arc turned so its
// middle points down +y, then folded): one quad, no segments, so a
// translucent arc has no seams; its middle angle and half sweep ride in uv.
constexpr char kShader[] = R"(
cbuffer Screen : register(b0) { float2 screen; float2 pad; };
struct In  { float2 pos:POSITION; float2 uv:TEXCOORD0; float4 color:COLOR; float2 local:TEXCOORD1; float2 halfSize:TEXCOORD2; float3 params:TEXCOORD3; };
struct Out { float4 pos:SV_POSITION; float2 uv:TEXCOORD0; float4 color:COLOR; float2 local:TEXCOORD1; float2 halfSize:TEXCOORD2; float3 params:TEXCOORD3; };
Out vertex(In i) {
    Out o; o.pos = float4(i.pos.x / screen.x * 2 - 1, 1 - i.pos.y / screen.y * 2, 0, 1);
    o.uv = i.uv; o.color = i.color; o.local = i.local; o.halfSize = i.halfSize; o.params = i.params; return o;
}
Texture2D image : register(t0); SamplerState smp : register(s0);
float erf_(float x) { return tanh(1.2027606 * x + 0.0889 * x * x * x); }
float4 pixel(Out i) : SV_TARGET {
    float4 c = i.color; float mode = i.params.y;
    // Coverage is blended in gamma space, so light text on the dark UI reads
    // heavier than its cut: an exponent a little above 1 brings it back.
    if (mode > .5 && mode < 1.5) { c.a *= pow(saturate(image.Sample(smp, i.uv).r), 1.12); return c; }
    if (mode > 3.5) {
        float th = 1.5707963 - i.uv.x, cs = cos(th), sn = sin(th);
        float2 p = float2(i.local.x * cs - i.local.y * sn, i.local.x * sn + i.local.y * cs);
        p.x = abs(p.x);
        float2 sc = float2(sin(i.uv.y), cos(i.uv.y));
        float ra = i.halfSize.x, rb = i.halfSize.y;
        float d = ((sc.y * p.x > sc.x * p.y) ? length(p - sc * ra) : abs(length(p) - ra)) - rb;
        float aa = max(fwidth(d), .5);
        c.a *= 1 - smoothstep(-aa * .5, aa * .5, d); return c;
    }
    float r = min(i.params.x, min(i.halfSize.x, i.halfSize.y));
    float2 q = abs(i.local) - i.halfSize + r;
    float d = length(max(q, 0)) + min(max(q.x, q.y), 0) - r;
    if (mode > 2.5) { float sigma = max(i.params.z, .5) * .5; c.a *= .5 - .5 * erf_(d / (sigma * 1.41421)); return c; }
    float aa = max(fwidth(d), .5);
    float cover = 1 - smoothstep(-aa * .5, aa * .5, d);
    if (mode > 1.5) { float4 t = image.Sample(smp, i.uv) * c; if (i.params.x > 0) t.a *= cover; return t; }
    if (i.params.z > 0) cover *= smoothstep(-i.params.z - aa * .5, -i.params.z + aa * .5, d);
    c.a *= cover; return c;
}
)";
} // namespace

Renderer::Renderer() : d_(std::make_unique<Impl>(*this)) {}
Renderer::~Renderer() = default;
bool Renderer::ready() const { return d_->ready; }
const char* Renderer::error() const { return d_->error.c_str(); }
Renderer::Stats Renderer::stats() const { return d_->stats; }

bool Renderer::init(ID3D11Device* device, ID3D11DeviceContext* context) {
    Impl& m = *d_;
    m.dev = device; m.ctx = context;
    ComPtr<ID3DBlob> v, p, errors;
    if (FAILED(D3DCompile(kShader, sizeof kShader - 1, nullptr, nullptr, nullptr, "vertex", "vs_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &v, &errors)) ||
        FAILED(D3DCompile(kShader, sizeof kShader - 1, nullptr, nullptr, nullptr, "pixel", "ps_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &p, &errors))) {
        m.error = errors ? std::string((const char*)errors->GetBufferPointer(), errors->GetBufferSize()) : "shader compilation failed";
        return false;
    }
    const D3D11_INPUT_ELEMENT_DESC attrs[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 3, DXGI_FORMAT_R32G32B32_FLOAT, 0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    if (FAILED(m.dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &m.vs)) ||
        FAILED(m.dev->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &m.ps)) ||
        FAILED(m.dev->CreateInputLayout(attrs, 6, v->GetBufferPointer(), v->GetBufferSize(), &m.layout))) {
        m.error = "shader objects"; return false;
    }
    D3D11_BUFFER_DESC cb{}; cb.ByteWidth = 16; cb.Usage = D3D11_USAGE_DYNAMIC; cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    D3D11_BLEND_DESC b{}; auto& rt = b.RenderTarget[0]; rt.BlendEnable = TRUE;
    rt.SrcBlend = D3D11_BLEND_SRC_ALPHA; rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA; rt.BlendOp = D3D11_BLEND_OP_ADD;
    rt.SrcBlendAlpha = D3D11_BLEND_ONE; rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA; rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    D3D11_RASTERIZER_DESC rs{}; rs.FillMode = D3D11_FILL_SOLID; rs.CullMode = D3D11_CULL_NONE; rs.ScissorEnable = TRUE; rs.DepthClipEnable = TRUE;
    D3D11_DEPTH_STENCIL_DESC z{}; z.DepthEnable = FALSE; z.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO; z.DepthFunc = D3D11_COMPARISON_ALWAYS;
    D3D11_SAMPLER_DESC s{}; s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; s.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(m.dev->CreateBuffer(&cb, nullptr, &m.constants)) || FAILED(m.dev->CreateBlendState(&b, &m.blend)) ||
        FAILED(m.dev->CreateRasterizerState(&rs, &m.raster)) || FAILED(m.dev->CreateDepthStencilState(&z, &m.depth)) ||
        FAILED(m.dev->CreateSamplerState(&s, &m.sampler))) {
        m.error = "pipeline state"; return false;
    }
    {   // 1x1 white: images with no texture and shapes before any font exists
        const uint8_t px[4] = {255, 255, 255, 255};
        D3D11_TEXTURE2D_DESC td{}; td.Width = td.Height = 1; td.MipLevels = td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_IMMUTABLE; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA sd{px, 4, 0};
        ComPtr<ID3D11Texture2D> t;
        if (FAILED(m.dev->CreateTexture2D(&td, &sd, &t)) || FAILED(m.dev->CreateShaderResourceView(t.Get(), nullptr, &m.white))) {
            m.error = "white texture"; return false;
        }
    }
    for (Layer& l : m.layers) for (Stream& s2 : l.ch) { s2.mesh.reserve(8192); s2.batches.reserve(64); }
    m.ready = true;
    return true;
}

// ---- frame ------------------------------------------------------------------------
void Renderer::begin(float w, float h, float scale) {
    width_ = w; height_ = h; scale_ = scale > 0 ? scale : 1; layer_ = 0; channel_ = Channel::Front;
    for (Layer& l : d_->layers) {
        for (Stream& s : l.ch) { s.mesh.clear(); s.batches.clear(); }
        l.clips.clear();
        l.clips.push_back({0, 0, w / scale_, h / scale_});
    }
}
void Renderer::set_layer(int i) { layer_ = i >= 0 && i < kLayers ? i : 0; }
void Renderer::set_channel(Channel c) { channel_ = c; }
void Renderer::push_clip(Rect r) { auto& c = d_->L().clips; c.push_back(intersect(c.back(), r)); }
void Renderer::pop_clip() { auto& c = d_->L().clips; if (c.size() > 1) c.pop_back(); }
Rect Renderer::clip() const { return d_->layers[layer_].clips.back(); }

Renderer::Mark Renderer::mark() const {
    const Layer& l = d_->layers[layer_];
    return {{l.ch[0].mesh.size(), l.ch[1].mesh.size()}, layer_};
}
void Renderer::fade_since(const Mark& m, float a) {
    if (a >= 1.f) return;
    for (int c = 0; c < 2; ++c) {
        auto& mesh = d_->layers[m.layer].ch[c].mesh;
        for (size_t i = m.at[c]; i < mesh.size(); ++i) mesh[i].color.a *= a;
    }
}
void Renderer::shift_since(const Mark& m, float dx, float dy) {
    if (dx == 0 && dy == 0) return;
    for (int c = 0; c < 2; ++c) {
        auto& mesh = d_->layers[m.layer].ch[c].mesh;
        for (size_t i = m.at[c]; i < mesh.size(); ++i) { mesh[i].pos.x += dx * scale_; mesh[i].pos.y += dy * scale_; }
    }
}

void Renderer::scale_since(const Mark& m, Point origin, float k) {
    if (std::fabs(k - 1.f) < 1e-4f) return;
    const float ox = origin.x * scale_, oy = origin.y * scale_;
    for (int c = 0; c < 2; ++c) {
        auto& mesh = d_->layers[m.layer].ch[c].mesh;
        for (size_t i = m.at[c]; i < mesh.size(); ++i) {
            Vertex& v = mesh[i];
            v.pos = {ox + (v.pos.x - ox) * k, oy + (v.pos.y - oy) * k};
            // Keep the SDF in step: local coordinates, half size, radius and
            // stroke are physical lengths too.
            if (v.mode != (float)ModeText) { v.local = v.local * k; v.half = v.half * k; v.radius *= k; v.stroke *= k; }
        }
    }
}

// ---- emission (physical pixels) ------------------------------------------------------
void Renderer::Impl::emit(const Vertex* v, ID3D11ShaderResourceView* tex) {
    if (!tex) tex = font_view ? font_view.Get() : white.Get();
    Stream& s = S();
    const UINT start = (UINT)s.mesh.size();
    s.mesh.insert(s.mesh.end(), v, v + 6);
    const float k = r.scale_;
    Rect c = L().clips.back(); c = {c.x * k, c.y * k, c.w * k, c.h * k};
    if (!s.batches.empty()) {
        Batch& b = s.batches.back();
        if (b.texture == tex && !memcmp(&b.clip, &c, sizeof c)) { b.count += 6; return; }
    }
    s.batches.push_back({start, 6, tex, c});
}
bool Renderer::Impl::culled(Rect p) const {
    const float k = r.scale_;
    Rect c = layers[r.layer_].clips.back(); c = {c.x * k, c.y * k, c.w * k, c.h * k};
    return p.w <= 0 || p.h <= 0 || c.w <= 0 || c.h <= 0 || p.x >= c.r() || p.y >= c.b() || p.r() <= c.x || p.b() <= c.y;
}
void Renderer::Impl::sdf(Rect p, Color c, float radius, float stroke, float mode, ID3D11ShaderResourceView* tex, Rect uv,
                         float grow, const Color* corners) {
    const Rect q{p.x - grow, p.y - grow, p.w + 2 * grow, p.h + 2 * grow};
    if (culled(q)) return;
    const float hw = p.w * .5f, hh = p.h * .5f;
    auto v = [&](float x, float y, int corner) {
        const float px = q.x + q.w * x, py = q.y + q.h * y;
        const float u = uv.x + uv.w * ((px - p.x) / (p.w > 0 ? p.w : 1)), w = uv.y + uv.h * ((py - p.y) / (p.h > 0 ? p.h : 1));
        return Vertex{{px, py}, {u, w}, corners ? corners[corner] : c, {px - (p.x + hw), py - (p.y + hh)}, {hw, hh}, radius, mode, stroke};
    };
    const Vertex six[6] = {v(0, 0, 0), v(1, 0, 1), v(1, 1, 2), v(0, 0, 0), v(1, 1, 2), v(0, 1, 3)};
    emit(six, tex);
}

// ---- shapes ---------------------------------------------------------------------------
void Renderer::rect(Rect r, Color c, float radius, float stroke) {
    if (c.a <= .001f) return;
    const float k = scale_;
    d_->sdf({r.x * k, r.y * k, r.w * k, r.h * k}, c, radius * k, stroke * k, ModeShape, nullptr, {0, 0, 1, 1}, 1);
}
void Renderer::gradient(Rect r, Color tl, Color tr, Color br, Color bl, float radius) {
    const Color k4[4] = {tl, tr, br, bl};
    const float k = scale_;
    d_->sdf({r.x * k, r.y * k, r.w * k, r.h * k}, tl, radius * k, 0, ModeShape, nullptr, {0, 0, 1, 1}, 0, k4);
}
void Renderer::shadow(Rect r, float radius, float blur, Color c, Point offset) {
    if (c.a <= .001f) return;
    const float k = scale_;
    const Rect p{(r.x + offset.x) * k, (r.y + offset.y) * k, r.w * k, r.h * k};
    d_->sdf(p, c, radius * k, blur * k, ModeShadow, nullptr, {0, 0, 1, 1}, blur * k * 1.6f);
}
void Renderer::circle(Point c, float radius, Color col, float stroke) {
    rect({c.x - radius, c.y - radius, radius * 2, radius * 2}, col, radius, stroke);
}
void Renderer::line(Point a, Point b, Color color, float thickness) {
    const float k = scale_;
    const float ax = a.x * k, ay = a.y * k, bx = b.x * k, by = b.y * k;
    float t = thickness * k;
    if (t < 1) { color.a *= t; t = 1; }
    const float dx = bx - ax, dy = by - ay;
    float len = std::sqrt(dx * dx + dy * dy);
    // Too short to have a direction: a dot, with a unit basis (a non-unit one
    // scales the quad but not the SDF and draws a huge soft disc).
    float ux = 1, uy = 0;
    if (len >= .01f) { ux = dx / len; uy = dy / len; } else len = 0;
    const float nx = -uy, ny = ux, hx = len * .5f + t * .5f, hy = t * .5f, mx = (ax + bx) * .5f, my = (ay + by) * .5f, g = 1.f;
    const Rect bounds{std::min(ax, bx) - t - g, std::min(ay, by) - t - g, std::fabs(dx) + 2 * (t + g), std::fabs(dy) + 2 * (t + g)};
    if (d_->culled(bounds)) return;
    auto v = [&](float lx, float ly) { return Vertex{{mx + ux * lx + nx * ly, my + uy * lx + ny * ly}, {}, color, {lx, ly}, {hx, hy}, hy, ModeShape, 0}; };
    const float X = hx + g, Y = hy + g;
    const Vertex six[6] = {v(-X, -Y), v(X, -Y), v(X, Y), v(-X, -Y), v(X, Y), v(-X, Y)};
    d_->emit(six, nullptr);
}
void Renderer::arc(Point c, float radius, float a0, float sweep, Color col, float thickness) {
    if (col.a <= .001f || std::fabs(sweep) < 1e-4f || radius <= 0) return;
    if (sweep < 0) { a0 += sweep; sweep = -sweep; }
    sweep = std::min(sweep, 6.2831853f);
    const float k = scale_;
    const float cx = c.x * k, cy = c.y * k, R = radius * k;
    float t = thickness * k;
    if (t < 1) { col.a *= t; t = 1; }
    const float ext = R + t * .5f + 1;
    const Rect q{cx - ext, cy - ext, 2 * ext, 2 * ext};
    if (d_->culled(q)) return;
    const float mid = a0 + sweep * .5f, half = sweep * .5f;
    auto v = [&](float x, float y) {
        const float px = q.x + q.w * x, py = q.y + q.h * y;
        return Vertex{{px, py}, {mid, half}, col, {px - cx, py - cy}, {R, t * .5f}, 0, ModeArc, 0};
    };
    const Vertex six[6] = {v(0, 0), v(1, 0), v(1, 1), v(0, 0), v(1, 1), v(0, 1)};
    d_->emit(six, nullptr);
}
void Renderer::polyline(const Point* p, int n, Color c, float thickness, bool closed) {
    for (int i = 0; i + 1 < n; ++i) line(p[i], p[i + 1], c, thickness);
    if (closed && n > 2) line(p[n - 1], p[0], c, thickness);
}
void Renderer::triangle(Point a, Point b, Point c, Color col) {
    const float k = scale_;
    auto v = [&](Point p) { return Vertex{{p.x * k, p.y * k}, {}, col, {0, 0}, {1e5f, 1e5f}, 0, ModeShape, 0}; };
    const Vertex six[6] = {v(a), v(b), v(c), v(c), v(c), v(c)};
    d_->emit(six, nullptr);
}

// ---- submission ---------------------------------------------------------------------
void Renderer::render(ID3D11RenderTargetView* target) {
    Impl& m = *d_;
    if (!m.ready) return;
    m.upload.clear();
    for (Layer& l : m.layers) for (Stream& s : l.ch) m.upload.insert(m.upload.end(), s.mesh.begin(), s.mesh.end());
    m.stats = {m.upload.size(), 0};
    if (m.upload.empty()) return;
    if (m.upload.size() > m.capacity) {
        m.capacity = (UINT)m.upload.size() + 16384;
        m.vertices.Reset();
        D3D11_BUFFER_DESC b{}; b.ByteWidth = m.capacity * sizeof(Vertex); b.Usage = D3D11_USAGE_DYNAMIC;
        b.BindFlags = D3D11_BIND_VERTEX_BUFFER; b.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(m.dev->CreateBuffer(&b, nullptr, &m.vertices))) { m.capacity = 0; return; }
    }
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(m.ctx->Map(m.vertices.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return;
    memcpy(map.pData, m.upload.data(), m.upload.size() * sizeof(Vertex));
    m.ctx->Unmap(m.vertices.Get(), 0);
    if (FAILED(m.ctx->Map(m.constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return;
    const float screen[4] = {width_, height_, 0, 0};
    memcpy(map.pData, screen, sizeof screen);
    m.ctx->Unmap(m.constants.Get(), 0);

    SavedState saved(m.ctx.Get());
    m.ctx->OMSetRenderTargets(1, &target, nullptr);
    m.ctx->OMSetBlendState(m.blend.Get(), nullptr, 0xffffffff);
    m.ctx->OMSetDepthStencilState(m.depth.Get(), 0);
    m.ctx->RSSetState(m.raster.Get());
    const D3D11_VIEWPORT viewport{0, 0, width_, height_, 0, 1};
    m.ctx->RSSetViewports(1, &viewport);
    m.ctx->IASetInputLayout(m.layout.Get());
    const UINT stride = sizeof(Vertex), zero = 0;
    ID3D11Buffer* vb = m.vertices.Get();
    m.ctx->IASetVertexBuffers(0, 1, &vb, &stride, &zero);
    m.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m.ctx->VSSetShader(m.vs.Get(), nullptr, 0); m.ctx->PSSetShader(m.ps.Get(), nullptr, 0);
    m.ctx->GSSetShader(nullptr, nullptr, 0); m.ctx->HSSetShader(nullptr, nullptr, 0); m.ctx->DSSetShader(nullptr, nullptr, 0);
    ID3D11Buffer* cbuf = m.constants.Get(); m.ctx->VSSetConstantBuffers(0, 1, &cbuf);
    ID3D11SamplerState* smp = m.sampler.Get(); m.ctx->PSSetSamplers(0, 1, &smp);
    UINT base = 0;
    for (Layer& l : m.layers) {
        for (Stream& s : l.ch) {
            for (const Batch& b : s.batches) {
                const D3D11_RECT c{(LONG)std::floor(b.clip.x), (LONG)std::floor(b.clip.y),
                                   (LONG)std::ceil(b.clip.r()), (LONG)std::ceil(b.clip.b())};
                if (c.right <= c.left || c.bottom <= c.top) continue;
                m.ctx->RSSetScissorRects(1, &c);
                ID3D11ShaderResourceView* t = b.texture;
                m.ctx->PSSetShaderResources(0, 1, &t);
                m.ctx->Draw(b.count, base + b.start);
                ++m.stats.batches;
                ++m.stats.draws[&l - m.layers];
            }
            base += (UINT)s.mesh.size();
        }
    }
}

} // namespace gk::gfx
