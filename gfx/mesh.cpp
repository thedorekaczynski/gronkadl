// gfx/mesh.cpp - see mesh.h. The file format is tools/hero_models.py's GHM2:
//
//   char magic[4] "GHM2"; uint32 vertices, indices, bones, frames; float fps; uint32 reserved[2]
//   Vertex[vertices]      position (3 floats), normal (4 snorm8), joints (4 uint16), weights (4 unorm8)
//   uint32[indices]       triangles
//   float[frames][bones][12]   each joint's 3x4 posed matrix per frame of the idle loop
#include "gfx/mesh.h"
#include "gfx/renderer.h"
#include "gfx/state.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace gk::gfx {

using Microsoft::WRL::ComPtr;

namespace {

// Skinned in the vertex shader between two neighbouring frames, turned about
// the vertical axis (and a little pitch, a camera just above the waist),
// projected orthographically: the hero's height in px is the scale.
constexpr char kShader[] = R"(
cbuffer View:register(b0){
    float4 rot;     // cos yaw, sin yaw, cos pitch, sin pitch
    float4 place;   // clip scale x, clip scale y, clip x of the feet, clip y of the feet
    float4 color;   // rgb: lit, a tint on the vertex colours; flat, the colour; a = 1 flat, 0 lit
    float4 covered; // flat preview below anim.w, zero alpha hides the covered part
    float4 anim;    // palette row of frame A, of frame B, the blend between them
};
Buffer<float4> palette:register(t0);
struct In{float3 pos:POSITION;float4 n:NORMAL;uint4 j:BLENDINDICES;float4 w:BLENDWEIGHT;float4 c:COLOR;};
struct Out{float4 pos:SV_POSITION;float3 n:NORMAL;float4 c:COLOR;};
float3x4 bone(uint at,uint j){uint i=at+j*3;return float3x4(palette.Load(i),palette.Load(i+1),palette.Load(i+2));}
float3 turn(float3 p){
    float x=p.x*rot.x+p.z*rot.y,z=-p.x*rot.y+p.z*rot.x;
    return float3(x,p.y*rot.z-z*rot.w,p.y*rot.w+z*rot.z);}
Out hero(In i){
    float3x4 m=0;uint a=(uint)anim.x,b=(uint)anim.y;
    [unroll] for(int k=0;k<4;++k) m+=i.w[k]*lerp(bone(a,i.j[k]),bone(b,i.j[k]),anim.z);
    float3 p=mul(m,float4(i.pos,1));p.y-=.5;p=turn(p);p.y+=.5;
    Out o;o.pos=float4(p.x*place.x+place.z,p.y*place.y+place.w,saturate(.5-p.z*.18),1);
    o.n=turn(mul((float3x3)m,i.n.xyz));o.c=i.c;return o;}
float4 pixel(Out i):SV_TARGET{
    if(i.c.a<.5)discard;   // an alpha-tested material's cut-out part
    if(color.a>.5) {
        if(anim.w>=0 && i.pos.y>=anim.w) {
            if(covered.a<.5)discard;
            return float4(covered.rgb,1);
        }
        return float4(color.rgb,1);
    }
    float3 n=normalize(i.n);
    float key=max(0,dot(n,normalize(float3(-.45,.6,1))));
    float fill=max(0,dot(n,normalize(float3(.85,.1,-.5))));
    float rim=pow(1-saturate(abs(n.z)),3);
    float3 c=i.c.rgb*color.rgb*(.3+.75*key+.2*fill)+rim*float3(.22,.26,.34);
    return float4(saturate(c),1);}
)";

#pragma pack(push, 1)
// GHM3 (tools/hero_models.py VERTEX): the colour is the vertex's material at
// its UV, alpha under half cut out. A GHM2 file is the same less the colour.
struct SkinVertex { float pos[3]; int8_t normal[4]; uint16_t joint[4]; uint8_t weight[4]; uint8_t color[4]; };
#pragma pack(pop)
static_assert(sizeof(SkinVertex) == 32, "tools/hero_models.py VERTEX");
constexpr size_t kGhm2Vertex = 28;
constexpr uint8_t kNoColor[4] = {168, 173, 184, 255};   // a GHM2 file's vertices: tools/hero_models.py GREY

struct Header { char magic[4]; uint32_t vertices, indices, bones, frames; float fps; uint32_t reserved[2]; };
static_assert(sizeof(Header) == 32, "GHM header");

// Drawn at twice the size and sampled down: each pixel is the mean of four.
constexpr int kSupersample = 2;

// What the reading thread hands over.
struct Read {
    std::string path;
    std::atomic<bool> done{false};
    bool ok = false;
    std::string status;
    Header h{};
    std::vector<SkinVertex> vertex;
    std::vector<uint32_t> index;
    std::vector<float> palette;
    float reach = 0;
};

void read_file(Read& out) {
    auto fail = [&](const char* why) { out.status = why; out.ok = false; };
    std::ifstream file(std::filesystem::path((const char8_t*)out.path.c_str()), std::ios::binary | std::ios::ate);
    if (!file) return fail("no mesh file (tools/hero_models.py --apply exports them)");
    const auto bytes = (uint64_t)file.tellg();
    file.seekg(0);
    Header& h = out.h;
    file.read((char*)&h, sizeof h);
    // Bounds well past the largest hero (~310k triangles, ~600 joints, 150
    // frames) and the exact length, so a cut or foreign file is refused
    // before anything is allocated from its counts.
    const bool colored = file && !memcmp(h.magic, "GHM3", 4);
    const size_t stride = colored ? sizeof(SkinVertex) : kGhm2Vertex;
    if (!file || (!colored && memcmp(h.magic, "GHM2", 4)) || !h.vertices || h.vertices > 4000000 || !h.indices ||
        h.indices % 3 || h.indices > 12000000 || !h.bones || h.bones > 4096 || !h.frames || h.frames > 1024 ||
        !(h.fps > 0 && h.fps <= 240) ||
        bytes != sizeof h + (uint64_t)h.vertices * stride + (uint64_t)h.indices * 4 + (uint64_t)h.frames * h.bones * 48)
        return fail("not a hero mesh, or cut short: export it again");
    out.vertex.resize(h.vertices);
    out.index.resize(h.indices);
    out.palette.resize((size_t)h.frames * h.bones * 12);
    if (colored) {
        file.read((char*)out.vertex.data(), out.vertex.size() * sizeof(SkinVertex));
    } else {
        // Read as they are, then spread out into the coloured layout, grey.
        std::vector<uint8_t> raw((size_t)h.vertices * kGhm2Vertex);
        file.read((char*)raw.data(), raw.size());
        for (size_t i = 0; i < out.vertex.size(); ++i) {
            memcpy(&out.vertex[i], &raw[i * kGhm2Vertex], kGhm2Vertex);
            memcpy(out.vertex[i].color, kNoColor, 4);
        }
    }
    file.read((char*)out.index.data(), out.index.size() * sizeof(uint32_t));
    file.read((char*)out.palette.data(), out.palette.size() * sizeof(float));
    if (!file) return fail("the mesh file could not be read");
    for (float f : out.palette)
        if (!std::isfinite(f)) return fail("a joint's matrix is not a number");
    for (uint32_t i : out.index)
        if (i >= h.vertices) return fail("a triangle points past the vertices");
    // The first frame skinned here: checks every joint and position, and
    // gives the reach a turning hero is fitted to.
    float reach = 0;
    for (const SkinVertex& v : out.vertex) {
        float x = 0, z = 0;
        for (int k = 0; k < 4; ++k) {
            if (v.joint[k] >= h.bones) return fail("a vertex names a joint the mesh lacks");
            const float* b = &out.palette[(size_t)v.joint[k] * 12];
            const float w = v.weight[k] / 255.f;
            x += w * (b[0] * v.pos[0] + b[1] * v.pos[1] + b[2] * v.pos[2] + b[3]);
            z += w * (b[8] * v.pos[0] + b[9] * v.pos[1] + b[10] * v.pos[2] + b[11]);
        }
        if (!std::isfinite(x) || !std::isfinite(z)) return fail("a vertex is not a number");
        reach = std::fmax(reach, std::sqrt(x * x + z * z));
    }
    out.reach = std::fmax(reach, .05f);
    char s[96];
    snprintf(s, sizeof s, "%u triangles, a %u-frame idle", h.indices / 3, h.frames);
    out.status = s;
    out.ok = true;
}

} // namespace

struct Mesh::Impl {
    // Loading: `want` is the path asked for, `path` the one held or being read.
    std::mutex lock;
    std::string want, path;
    std::thread reader;
    std::shared_ptr<Read> reading;
    bool closed = false;
    State state = State::Empty;
    std::string status = "no mesh";

    // The pipeline, built once per device.
    ID3D11Device* dev = nullptr;
    bool pipeline = false, pipeline_failed = false;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11DepthStencilState> depth;

    // The mesh on the GPU.
    ComPtr<ID3D11Buffer> vb, ib, palette;
    ComPtr<ID3D11ShaderResourceView> palette_view;
    UINT count = 0, bones = 0, frames = 0;
    float fps = 30, reach = 0;

    // The target.
    ComPtr<ID3D11Texture2D> target, depth_tex;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11DepthStencilView> dsv;
    int tw = 0, th = 0;

    void drop_mesh() {
        vb.Reset(); ib.Reset(); palette.Reset(); palette_view.Reset();
        count = bones = frames = 0;
    }
    // A new device (the game's was reset): nothing of the old one is kept.
    void forget_device() {
        drop_mesh();
        vs.Reset(); ps.Reset(); layout.Reset(); constants.Reset(); raster.Reset(); depth.Reset();
        target.Reset(); depth_tex.Reset(); rtv.Reset(); srv.Reset(); dsv.Reset();
        tw = th = 0;
        pipeline = pipeline_failed = false;
        dev = nullptr;
        if (state == State::Ready) { state = State::Empty; path.clear(); }
    }

    void start_read() {   // with `lock` held
        reading = std::make_shared<Read>();
        reading->path = path = want;
        state = State::Loading;
        status = "reading the mesh";
        auto job = reading;
        reader = std::thread([job] { read_file(*job); job->done.store(true, std::memory_order_release); });
    }

    // Takes a finished read, and starts the next one asked for.
    void poll(ID3D11Device* device) {
        std::lock_guard<std::mutex> g(lock);
        if (reading && reading->done.load(std::memory_order_acquire)) {
            reader.join();
            auto got = std::move(reading);
            if (got->path == want) {
                if (!got->ok) { state = State::Failed; status = got->status; }
                else if (upload(device, *got)) { state = State::Ready; status = got->status; }
                else state = State::Failed;
            }
        }
        if (!reading && !closed && !want.empty() && want != path) start_read();
    }

    bool upload(ID3D11Device* device, const Read& r) {
        drop_mesh();
        D3D11_BUFFER_DESC vd{}; vd.ByteWidth = (UINT)(r.vertex.size() * sizeof(SkinVertex));
        vd.Usage = D3D11_USAGE_IMMUTABLE; vd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_BUFFER_DESC id{}; id.ByteWidth = (UINT)(r.index.size() * sizeof(uint32_t));
        id.Usage = D3D11_USAGE_IMMUTABLE; id.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_BUFFER_DESC pd{}; pd.ByteWidth = (UINT)(r.palette.size() * sizeof(float));
        pd.Usage = D3D11_USAGE_IMMUTABLE; pd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA v{r.vertex.data(), 0, 0}, i{r.index.data(), 0, 0}, p{r.palette.data(), 0, 0};
        D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
        sv.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
        sv.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        sv.Buffer.NumElements = (UINT)(r.palette.size() / 4);
        if (FAILED(device->CreateBuffer(&vd, &v, &vb)) || FAILED(device->CreateBuffer(&id, &i, &ib)) ||
            FAILED(device->CreateBuffer(&pd, &p, &palette)) ||
            FAILED(device->CreateShaderResourceView(palette.Get(), &sv, &palette_view))) {
            drop_mesh();
            status = "the mesh could not be put on the GPU";
            return false;
        }
        count = r.h.indices; bones = r.h.bones; frames = r.h.frames; fps = r.h.fps; reach = r.reach;
        return true;
    }

    bool build(ID3D11Device* device) {
        if (pipeline) return true;
        if (pipeline_failed) return false;
        pipeline_failed = true;
        ComPtr<ID3DBlob> v, p, err;
        if (FAILED(D3DCompile(kShader, sizeof kShader - 1, nullptr, nullptr, nullptr, "hero", "vs_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &v, &err)) ||
            FAILED(D3DCompile(kShader, sizeof kShader - 1, nullptr, nullptr, nullptr, "pixel", "ps_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &p, &err))) {
            status = "the mesh shader did not compile: ";
            if (err) status.append((const char*)err->GetBufferPointer(), std::min<size_t>(err->GetBufferSize(), 120));
            return false;
        }
        const D3D11_INPUT_ELEMENT_DESC attrs[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R8G8B8A8_SNORM, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"BLENDINDICES", 0, DXGI_FORMAT_R16G16B16A16_UINT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"BLENDWEIGHT", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 28, D3D11_INPUT_PER_VERTEX_DATA, 0}};
        D3D11_BUFFER_DESC cb{}; cb.ByteWidth = 80; cb.Usage = D3D11_USAGE_DYNAMIC;
        cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER; cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        D3D11_RASTERIZER_DESC rs{}; rs.FillMode = D3D11_FILL_SOLID; rs.CullMode = D3D11_CULL_NONE; rs.DepthClipEnable = TRUE;
        D3D11_DEPTH_STENCIL_DESC ds{}; ds.DepthEnable = TRUE;
        ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; ds.DepthFunc = D3D11_COMPARISON_LESS;
        if (FAILED(device->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs)) ||
            FAILED(device->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &ps)) ||
            FAILED(device->CreateInputLayout(attrs, 5, v->GetBufferPointer(), v->GetBufferSize(), &layout)) ||
            FAILED(device->CreateBuffer(&cb, nullptr, &constants)) ||
            FAILED(device->CreateRasterizerState(&rs, &raster)) ||
            FAILED(device->CreateDepthStencilState(&ds, &depth))) {
            status = "the mesh pipeline could not be made";
            return false;
        }
        pipeline_failed = false;
        pipeline = true;
        return true;
    }

    bool ensure_target(ID3D11Device* device, int w, int h) {
        if (target && tw == w && th == h) return true;
        target.Reset(); depth_tex.Reset(); rtv.Reset(); srv.Reset(); dsv.Reset();
        tw = w; th = h;
        D3D11_TEXTURE2D_DESC t{}; t.Width = (UINT)w; t.Height = (UINT)h; t.MipLevels = t.ArraySize = 1;
        t.Format = DXGI_FORMAT_R8G8B8A8_UNORM; t.SampleDesc.Count = 1;
        t.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&t, nullptr, &target)) ||
            FAILED(device->CreateRenderTargetView(target.Get(), nullptr, &rtv)) ||
            FAILED(device->CreateShaderResourceView(target.Get(), nullptr, &srv))) { target.Reset(); return false; }
        t.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; t.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        if (FAILED(device->CreateTexture2D(&t, nullptr, &depth_tex)) ||
            FAILED(device->CreateDepthStencilView(depth_tex.Get(), nullptr, &dsv))) { target.Reset(); return false; }
        return true;
    }
};

Mesh::Mesh() : d_(std::make_unique<Impl>()) {}
Mesh::~Mesh() { wait(); }

void Mesh::load(const char* path) {
    std::lock_guard<std::mutex> g(d_->lock);
    d_->want = path ? path : "";
    if (d_->want.empty()) { d_->state = State::Empty; d_->status = "no mesh"; d_->path.clear(); }
}

Mesh::State Mesh::state() const { return d_->state; }
const char* Mesh::status() const { return d_->status.c_str(); }
float Mesh::reach() const { return d_->reach; }

void Mesh::wait() {
    std::lock_guard<std::mutex> g(d_->lock);
    d_->closed = true;
    if (d_->reader.joinable()) d_->reader.join();
}

ID3D11ShaderResourceView* Mesh::render(Renderer& r, int w, int h, const MeshShot& s) {
    Impl& m = *d_;
    ID3D11Device* dev = r.device();
    ID3D11DeviceContext* ctx = r.context();
    if (!dev || !ctx) return nullptr;
    if (m.dev != dev) { m.forget_device(); m.dev = dev; }
    m.poll(dev);
    if (m.state != State::Ready || !m.build(dev)) return nullptr;
    if (!(w >= 8 && h >= 8 && w <= 4096 && h <= 4096) || !(s.height > 0)) return nullptr;
    const int k = kSupersample;
    if (!m.ensure_target(dev, w * k, h * k)) { m.status = "the mesh's target could not be made"; return nullptr; }

    SavedState saved(ctx);
    ID3D11RenderTargetView* rtv = m.rtv.Get();
    ctx->OMSetRenderTargets(1, &rtv, m.dsv.Get());
    // The background's colour with no alpha: the edges sampled down blend
    // toward it, not toward black.
    const float clear[] = {s.clear.r, s.clear.g, s.clear.b, 0};
    ctx->ClearRenderTargetView(rtv, clear);
    ctx->ClearDepthStencilView(m.dsv.Get(), D3D11_CLEAR_DEPTH, 1, 0);
    const D3D11_VIEWPORT vp{0, 0, (float)m.tw, (float)m.th, 0, 1};
    ctx->RSSetViewports(1, &vp);
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    ctx->OMSetDepthStencilState(m.depth.Get(), 0);
    ctx->RSSetState(m.raster.Get());
    ctx->GSSetShader(nullptr, nullptr, 0); ctx->HSSetShader(nullptr, nullptr, 0); ctx->DSSetShader(nullptr, nullptr, 0);
    ctx->VSSetShader(m.vs.Get(), nullptr, 0);
    ctx->PSSetShader(m.ps.Get(), nullptr, 0);
    ID3D11Buffer* cb = m.constants.Get();
    ctx->VSSetConstantBuffers(0, 1, &cb);
    ctx->PSSetConstantBuffers(0, 1, &cb);
    ID3D11ShaderResourceView* pal = m.palette_view.Get();
    ctx->VSSetShaderResources(0, 1, &pal);
    ctx->IASetInputLayout(m.layout.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11Buffer* vb = m.vb.Get();
    const UINT stride = sizeof(SkinVertex), offset = 0;
    ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    ctx->IASetIndexBuffer(m.ib.Get(), DXGI_FORMAT_R32_UINT, 0);

    // Where in the loop: two neighbouring frames and the blend between them.
    const double at = std::fmod(std::fmax(s.time, 0.0) * m.fps, (double)m.frames);
    const UINT a = (UINT)at % m.frames, b = (a + 1) % m.frames;
    const float pitch = .05f;
    const float fw = (float)w, fh = (float)h;
    const float v[20] = {std::cos(s.yaw), std::sin(s.yaw), std::cos(pitch), std::sin(pitch),
                         2 * s.height / fw, 2 * s.height / fh, 2 * s.foot.x / fw - 1, 1 - 2 * s.foot.y / fh,
                         s.color.r, s.color.g, s.color.b, s.flat ? 1.f : 0.f,
                         s.covered.r, s.covered.g, s.covered.b, s.covered.a,
                         (float)(a * m.bones * 3), (float)(b * m.bones * 3), (float)(at - std::floor(at)), s.wall * k};
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return nullptr;
    memcpy(map.pData, v, sizeof v);
    ctx->Unmap(cb, 0);
    ctx->DrawIndexed(m.count, 0, 0);
    return m.srv.Get();
}

} // namespace gk::gfx
