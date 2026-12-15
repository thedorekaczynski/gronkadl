// gfx/state.h - everything our drawing changes on the device context, put
// back as it was when the scope ends: the game draws after us. Used by the
// renderer's submission and by the mesh stage's offscreen pass.
#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <array>

namespace gk::gfx {

struct SavedState {
    template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    ID3D11DeviceContext* c;
    Ptr<ID3D11InputLayout> il; Ptr<ID3D11Buffer> vb, vcb, pcb, ib;
    Ptr<ID3D11VertexShader> v; Ptr<ID3D11PixelShader> p; Ptr<ID3D11GeometryShader> g;
    Ptr<ID3D11HullShader> h; Ptr<ID3D11DomainShader> d;
    std::array<ID3D11ClassInstance*, 256> vi{}, pi{}, gi{}, hi{}, di{};
    UINT vn = 256, pn = 256, gn = 256, hn = 256, dn = 256;
    Ptr<ID3D11ShaderResourceView> tex, vtex; Ptr<ID3D11SamplerState> samp;
    Ptr<ID3D11BlendState> blend; Ptr<ID3D11DepthStencilState> depth; Ptr<ID3D11RasterizerState> raster;
    ID3D11RenderTargetView* targets[8]{}; Ptr<ID3D11DepthStencilView> ds;
    UINT stride = 0, offset = 0, mask = 0, stencil = 0, nvp = 16, nsc = 16, ib_offset = 0; float factor[4]{};
    DXGI_FORMAT ib_format{};
    D3D11_PRIMITIVE_TOPOLOGY topology{}; D3D11_VIEWPORT vp[16]{}; D3D11_RECT sc[16]{};

    explicit SavedState(ID3D11DeviceContext* context) : c(context) {
        c->IAGetInputLayout(&il); c->IAGetVertexBuffers(0, 1, &vb, &stride, &offset); c->IAGetPrimitiveTopology(&topology);
        c->IAGetIndexBuffer(&ib, &ib_format, &ib_offset);
        c->VSGetShader(&v, vi.data(), &vn); c->PSGetShader(&p, pi.data(), &pn); c->GSGetShader(&g, gi.data(), &gn);
        c->HSGetShader(&h, hi.data(), &hn); c->DSGetShader(&d, di.data(), &dn);
        c->VSGetConstantBuffers(0, 1, &vcb); c->PSGetConstantBuffers(0, 1, &pcb);
        c->VSGetShaderResources(0, 1, &vtex);
        c->PSGetShaderResources(0, 1, &tex); c->PSGetSamplers(0, 1, &samp);
        c->OMGetBlendState(&blend, factor, &mask); c->OMGetDepthStencilState(&depth, &stencil);
        c->RSGetState(&raster); c->RSGetViewports(&nvp, vp); c->RSGetScissorRects(&nsc, sc);
        c->OMGetRenderTargets(8, targets, &ds);
    }
    ~SavedState() {
        c->IASetInputLayout(il.Get()); ID3D11Buffer* b = vb.Get(); c->IASetVertexBuffers(0, 1, &b, &stride, &offset);
        c->IASetPrimitiveTopology(topology);
        c->IASetIndexBuffer(ib.Get(), ib_format, ib_offset);
        c->VSSetShader(v.Get(), vi.data(), vn); c->PSSetShader(p.Get(), pi.data(), pn); c->GSSetShader(g.Get(), gi.data(), gn);
        c->HSSetShader(h.Get(), hi.data(), hn); c->DSSetShader(d.Get(), di.data(), dn);
        b = vcb.Get(); c->VSSetConstantBuffers(0, 1, &b); b = pcb.Get(); c->PSSetConstantBuffers(0, 1, &b);
        auto vt = vtex.Get(); c->VSSetShaderResources(0, 1, &vt);
        auto t = tex.Get(); c->PSSetShaderResources(0, 1, &t); auto s = samp.Get(); c->PSSetSamplers(0, 1, &s);
        c->OMSetBlendState(blend.Get(), factor, mask); c->OMSetDepthStencilState(depth.Get(), stencil);
        c->RSSetState(raster.Get()); c->RSSetViewports(nvp, vp); c->RSSetScissorRects(nsc, sc);
        c->OMSetRenderTargets(8, targets, ds.Get());
        for (auto t2 : targets) if (t2) t2->Release();
        for (auto* list : {&vi, &pi, &gi, &hi, &di}) for (auto x : *list) if (x) x->Release();
    }
    SavedState(const SavedState&) = delete;
    SavedState& operator=(const SavedState&) = delete;
};

} // namespace gk::gfx
