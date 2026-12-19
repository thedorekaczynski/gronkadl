// The frame, inside the game's own Present.
//
// Present and ResizeBuffers are found through a throwaway swap chain: their
// code lives in dxgi.dll and is shared by every swap chain in the process, so
// detouring the functions catches the game's real one on its next frame.
//
// Two renderers draw each frame, world first: the world overlay (ESP,
// markers) in screen pixels, then the HUD panels and the menu in the UI's
// logical units. Each restores the game's pipeline state after it draws.
//
// Everything here runs on the game's render thread. A fault while drawing
// stops our drawing for the rest of the session and is logged with its
// stack; the game's own Present always runs.
#include "app/app.h"
#include "app/hooks.h"
#include "core/clock.h"
#include "core/crash.h"
#include "core/log.h"
#include "gfx/gpu_timer.h"
#include "gfx/renderer.h"
#include "platform/events.h"
#include "platform/notice.h"
#include "platform/probe.h"
#include "ui/menu.h"
#include "ui/profile.h"
#include "ui/prefs.h"
#include "ui/theme.h"
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>
#include <atomic>
#include <memory>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace gk::app {
namespace {
using Microsoft::WRL::ComPtr;
using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using ResizeFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
PresentFn o_present = nullptr;
ResizeFn o_resize = nullptr;
std::atomic<bool> g_installed{false};

Probe p_overlay{"App", "Overlay"};
Probe p_cost{"App", "Frame cost"};
Probe p_draw{"App", "Draw calls"};

// What the first Present bound: the game's device, its window, our renderers.
struct Bound {
    IDXGISwapChain* chain = nullptr;   // compared, never called or owned
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11RenderTargetView> rtv;
    HWND hwnd = nullptr;
    int w = 0, h = 0;
    std::unique_ptr<gfx::Renderer> world, menu;
    bool world_ok = false;
    int world_fonts = -1;      // the UI font generation baked into the world renderer
    double last_present = 0;
    gfx::GpuTimer gpu;         // our draw calls, on the GPU
};
Bound* g = nullptr;            // render thread; unload frees it after the drain
std::atomic<HWND> g_hwnd{nullptr};
bool g_failed = false;         // drawing faulted: stay out of every later frame
IDXGISwapChain* g_refused = nullptr;   // a chain bind() gave up on
double g_refused_at = 0;
double g_cost_ms = 0;

DXGI_FORMAT view_format(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default: return f;
    }
}

bool make_rtv(IDXGISwapChain* sc) {
    ComPtr<ID3D11Texture2D> back;
    if (FAILED(sc->GetBuffer(0, IID_PPV_ARGS(&back))) || !back) return false;
    D3D11_TEXTURE2D_DESC d{};
    back->GetDesc(&d);
    D3D11_RENDER_TARGET_VIEW_DESC v{};
    v.Format = view_format(d.Format);
    v.ViewDimension = d.SampleDesc.Count > 1 ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D;
    if (FAILED(g->dev->CreateRenderTargetView(back.Get(), &v, &g->rtv))) {
        GK_ERROR("[overlay] no render target view on the back buffer (format %d)", (int)d.Format);
        return false;
    }
    if ((int)d.Width != g->w || (int)d.Height != g->h)
        GK_INFO("[overlay] back buffer %ux%u, format %d", d.Width, d.Height, (int)d.Format);
    g->w = (int)d.Width;
    g->h = (int)d.Height;
    p_overlay.set("%dx%d, window %p", g->w, g->h, (void*)g->hwnd);
    return true;
}

void unbind() {
    if (!g) return;
    delete g;
    g = nullptr;
}

bool bind(IDXGISwapChain* sc) {
    auto b = std::make_unique<Bound>();
    if (FAILED(sc->GetDevice(IID_PPV_ARGS(&b->dev))) || !b->dev) {
        GK_ERROR("[overlay] the swap chain's device is not D3D11; the overlay needs the game on DirectX 11");
        return false;
    }
    b->dev->GetImmediateContext(&b->ctx);
    DXGI_SWAP_CHAIN_DESC d{};
    sc->GetDesc(&d);
    b->chain = sc;
    b->hwnd = d.OutputWindow;
    b->menu = std::make_unique<gfx::Renderer>();
    if (!b->menu->init(b->dev.Get(), b->ctx.Get())) {
        GK_ERROR("[overlay] menu renderer failed: %s", b->menu->error());
        return false;
    }
    b->world = std::make_unique<gfx::Renderer>();
    b->world_ok = b->world->init(b->dev.Get(), b->ctx.Get());
    if (!b->world_ok) GK_ERROR("[overlay] world renderer failed: %s; the menu still works", b->world->error());
    if (!b->gpu.init(b->dev.Get())) GK_WARN("[overlay] no GPU timestamp queries: Frame cost shows the CPU only");
    g = b.release();
    if (!make_rtv(sc)) { unbind(); return false; }
    ui_input().poll = g->hwnd;
    if (g_hwnd.load() != g->hwnd) {
        input_attach(g->hwnd);
        g_hwnd.store(g->hwnd);
    }
    GK_INFO("[overlay] bound: window %p, device %p, %dx%d", (void*)g->hwnd, (void*)g->dev.Get(), g->w, g->h);
    return true;
}

// A small arrow, for when the game has hidden the system cursor.
void draw_cursor(gfx::Renderer& r) {
    if (!ui::menu_visible() || !ui::prefs::take_input.get()) return;
    CURSORINFO ci{sizeof ci};
    if (GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING)) return;
    const Point p = ui_input().mouse;
    r.set_layer(gfx::kLayerTop);
    const Point a = p, b = {p.x, p.y + 16}, c = {p.x + 11.5f, p.y + 11.5f};
    r.triangle(a, b, c, rgb(0xffffff));
    const Point edge[3] = {a, b, c};
    r.polyline(edge, 3, rgb(0x111214), 1.2f, true);
}

void draw_frame() {
    Bound& b = *g;
    switch (input_take_request()) {
    case MenuRequest::Toggle: ui::toggle_menu(); break;
    case MenuRequest::Close: ui::show_menu(false); break;
    case MenuRequest::None: break;
    }
    const float w = (float)b.w, h = (float)b.h;
    ev::frame.emit({w, h, now()});
    if (b.world_ok) {
        const int gen = ui::font_generation();
        if (gen != b.world_fonts) { b.world->set_fonts(ui::font_specs(), 1); b.world_fonts = gen; }
        b.world->begin(w, h, 1);
        b.world->set_layer(0);
        ev::draw_world.emit(*b.world);
    }
    ui::begin(*b.menu, ui_input(), now(), w, h);
    ev::draw_hud.emit(*b.menu);
    ui::draw_menu();
    draw_cursor(*b.menu);
    ui::end();
    b.gpu.begin(b.ctx.Get());
    if (b.world_ok) b.world->render(b.rtv.Get());
    b.menu->render(b.rtv.Get());
    b.gpu.end(b.ctx.Get());
    ui::profile::rendered(b.menu->stats(), b.world_ok ? b.world->stats().batches : 0);
}

// Handles error-severity exceptions (access violations, C++ exceptions);
// breakpoints and the like go on to a debugger.
int frame_filter(unsigned long code, unsigned long* out) {
    *out = code;
    return (code >> 30) == 3 ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
}
// No objects in here: __try needs a frame without unwinding.
bool guarded_frame(unsigned long* code) {
    __try { draw_frame(); return true; }
    __except (frame_filter(GetExceptionCode(), code)) { return false; }
}

void on_present(IDXGISwapChain* sc) {
    const double t = now();
    if (g && g->chain != sc) {
        // Another swap chain. Follow it only once ours has gone quiet: the
        // game recreated its own (a device reset, a mode change).
        if (t - g->last_present < 2) return;
        GK_INFO("[overlay] the bound swap chain went quiet; binding the new one");
        unbind();
    }
    if (!g) {
        if (sc == g_refused && t - g_refused_at < 2) return;
        if (!bind(sc)) { g_refused = sc; g_refused_at = t; return; }
    }
    g->last_present = t;
    if (!g->rtv && !make_rtv(sc)) return;
    unsigned long code = 0;
    if (!guarded_frame(&code)) {
        g_failed = true;
        GK_ERROR("[overlay] exception 0x%08lX while drawing; the overlay is off until it is loaded again", code);
        notice::post(notice::Kind::Bad, "The overlay hit an error and stopped drawing. Details are in the log.");
        return;
    }
    // What we cost, beside what the game's frame is: the CPU time in this hook
    // (its average and the worst of the last second), the GPU time of our
    // draws, and the time between the game's frames.
    const double ms = (now() - t) * 1000;
    g_cost_ms = g_cost_ms ? g_cost_ms * .95 + ms * .05 : ms;
    static double worst = 0, worst_shown = 0, window_at = 0, last_t = 0, frame_ms = 0;
    worst = ms > worst ? ms : worst;
    if (t - window_at >= 1) { worst_shown = worst; worst = 0; window_at = t; }
    if (last_t > 0 && t - last_t < .5) {
        const double f = (t - last_t) * 1000;
        frame_ms = frame_ms ? frame_ms * .95 + f * .05 : f;
    }
    last_t = t;
    char gpu[32] = "unmeasured";
    if (g->gpu.ms() >= 0) snprintf(gpu, sizeof gpu, "%.2f ms", g->gpu.ms());
    p_cost.set("ours: CPU %.2f ms (worst %.2f in the last second), GPU %s; the game: %.0f FPS", g_cost_ms, worst_shown,
               gpu, frame_ms > 0 ? 1000 / frame_ms : 0);
    const gfx::Renderer::Stats menu = g->menu->stats();
    if (g->world_ok) {
        const gfx::Renderer::Stats world = g->world->stats();
        p_draw.set("world %zu vertices in %zu batches; menu %zu in %zu", world.vertices, world.batches, menu.vertices,
                   menu.batches);
    } else {
        p_draw.set("menu %zu vertices in %zu batches", menu.vertices, menu.batches);
    }
}

HRESULT STDMETHODCALLTYPE present_hook(IDXGISwapChain* sc, UINT sync, UINT flags) {
    hooks::InFlight in;
    if (!g_failed && !(flags & DXGI_PRESENT_TEST)) on_present(sc);
    return o_present(sc, sync, flags);
}

HRESULT STDMETHODCALLTYPE resize_hook(IDXGISwapChain* sc, UINT count, UINT w, UINT h, DXGI_FORMAT f, UINT flags) {
    hooks::InFlight in;
    // Every reference to the back buffer must go before the resize; the view
    // is made again at the next Present.
    if (g && g->chain == sc) g->rtv.Reset();
    return o_resize(sc, count, w, h, f, flags);
}

} // namespace

bool render_installed() { return g_installed.load(); }
HWND render_window() { return g_hwnd.load(); }

bool render_install() {
    if (g_installed.load()) return true;
    if (!GetModuleHandleA("dxgi.dll") || !GetModuleHandleA("d3d11.dll")) return false;   // not loaded yet
    static bool said_vulkan = false;
    if (GetModuleHandleA("rendersystemvulkan.dll") && !GetModuleHandleA("rendersystemdx11.dll")) {
        if (!said_vulkan) GK_ERROR("[overlay] the game runs on Vulkan; the overlay needs DirectX 11 (launch with -dx11)");
        said_vulkan = true;
        return false;
    }
    const HINSTANCE self = (HINSTANCE)&__ImageBase;
    WNDCLASSEXW wc{sizeof wc};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = self;
    wc.lpszClassName = L"gk2-probe";
    RegisterClassExW(&wc);
    HWND tmp = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 8, 8, nullptr, nullptr, self, nullptr);
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 1;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = tmp;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    ComPtr<IDXGISwapChain> sc;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    const D3D_FEATURE_LEVEL want = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = E_FAIL;
    for (D3D_DRIVER_TYPE type : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
        hr = D3D11CreateDeviceAndSwapChain(nullptr, type, nullptr, 0, &want, 1, D3D11_SDK_VERSION, &sd, &sc, &dev, nullptr, &ctx);
        if (SUCCEEDED(hr)) break;
    }
    void* present = nullptr;
    void* resize = nullptr;
    if (SUCCEEDED(hr) && sc) {
        void** vt = *(void***)sc.Get();
        present = vt[8];    // IDXGISwapChain::Present
        resize = vt[13];    // IDXGISwapChain::ResizeBuffers
    }
    sc.Reset(); ctx.Reset(); dev.Reset();
    if (tmp) DestroyWindow(tmp);
    UnregisterClassW(wc.lpszClassName, self);
    if (!present || !resize) {
        GK_ERROR("[overlay] probe swap chain failed (0x%08lX); retrying", (unsigned long)hr);
        return false;
    }
    // Before the hook: the first Present can bind (and say so) on the render
    // thread before this one gets past hooks::create.
    p_overlay.set("waiting for the first frame");
    if (!hooks::create(present, (void*)&present_hook, (void**)&o_present, "Present")) return false;
    if (!hooks::create(resize, (void*)&resize_hook, (void**)&o_resize, "ResizeBuffers")) {
        // Drawing while the game resizes needs our view gone first; without
        // this hook a resize would fail in the game. Present stays a pass-through.
        g_failed = true;
        GK_ERROR("[overlay] no ResizeBuffers hook: the overlay stays off");
    }
    g_installed.store(true);
    return true;
}

void render_release() {
    unbind();
    g_hwnd.store(nullptr);
}

} // namespace gk::app
