// gfx/gpu_timer.h - how long the GPU spends on what we draw, from D3D11
// timestamp queries. Each frame's pair is read back a few frames later
// (never waited on), so measuring costs nothing the game would notice.
#pragma once
#include <d3d11.h>
#include <wrl/client.h>

namespace gk::gfx {

class GpuTimer {
public:
    bool init(ID3D11Device* dev);
    void begin(ID3D11DeviceContext* ctx);
    void end(ID3D11DeviceContext* ctx);
    // The latest finished measurement in ms; -1 until one has come back.
    double ms() const { return ms_; }

private:
    void collect(ID3D11DeviceContext* ctx);
    static constexpr int kRing = 4;
    struct Set {
        Microsoft::WRL::ComPtr<ID3D11Query> disjoint, start, stop;
        bool pending = false;
    };
    Set ring_[kRing];
    int next_ = 0;
    bool ok_ = false, open_ = false;
    double ms_ = -1;
};

} // namespace gk::gfx
