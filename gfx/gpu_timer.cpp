#include "gfx/gpu_timer.h"

namespace gk::gfx {

bool GpuTimer::init(ID3D11Device* dev) {
    const D3D11_QUERY_DESC disjoint{D3D11_QUERY_TIMESTAMP_DISJOINT, 0}, stamp{D3D11_QUERY_TIMESTAMP, 0};
    for (Set& s : ring_)
        if (FAILED(dev->CreateQuery(&disjoint, &s.disjoint)) || FAILED(dev->CreateQuery(&stamp, &s.start)) ||
            FAILED(dev->CreateQuery(&stamp, &s.stop)))
            return ok_ = false;
    return ok_ = true;
}

// Whatever has finished, without flushing or waiting.
void GpuTimer::collect(ID3D11DeviceContext* ctx) {
    constexpr UINT kNoFlush = D3D11_ASYNC_GETDATA_DONOTFLUSH;
    for (int k = 1; k <= kRing; ++k) {   // oldest first, so the newest result wins
        Set& s = ring_[(next_ + k) % kRing];
        if (!s.pending) continue;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d{};
        UINT64 a = 0, b = 0;
        if (ctx->GetData(s.disjoint.Get(), &d, sizeof d, kNoFlush) != S_OK ||
            ctx->GetData(s.start.Get(), &a, sizeof a, kNoFlush) != S_OK ||
            ctx->GetData(s.stop.Get(), &b, sizeof b, kNoFlush) != S_OK)
            continue;
        s.pending = false;
        if (!d.Disjoint && d.Frequency && b >= a) ms_ = (double)(b - a) * 1000.0 / (double)d.Frequency;
    }
}

void GpuTimer::begin(ID3D11DeviceContext* ctx) {
    open_ = false;
    if (!ok_) return;
    collect(ctx);
    Set& s = ring_[next_];
    if (s.pending) return;   // the GPU is 4 frames behind: skip this one rather than wait
    ctx->Begin(s.disjoint.Get());
    ctx->End(s.start.Get());
    open_ = true;
}

void GpuTimer::end(ID3D11DeviceContext* ctx) {
    if (!open_) return;
    Set& s = ring_[next_];
    ctx->End(s.stop.Get());
    ctx->End(s.disjoint.Get());
    s.pending = true;
    next_ = (next_ + 1) % kRing;
    open_ = false;
}

} // namespace gk::gfx
