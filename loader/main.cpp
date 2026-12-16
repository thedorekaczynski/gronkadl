// loader/main.cpp - the loader's window: a borderless card with its own
// rounded corners and shadow (a premultiplied swap chain on DirectComposition,
// so the corners and the shadow are real transparency), per-monitor DPI, one
// instance, its place remembered, DLLs dropped on it.
//
//   gk_loader.exe                         the loader
//   gk_loader.exe --shots <dir> [names]   every screen and state, drawn offscreen to PNGs
//   gk_loader.exe --look [exe]            what the watcher sees of the game, and whether it is up
//   gk_loader.exe --standin <dir>         loads and unloads the build next to it in the stand-in game, twice
#include "loader/app.h"
#include "loader/paint.h"
#include "loader/screens.h"
#include "loader/ui.h"
#include <windows.h>
#include <windowsx.h>
#include <d2d1_3.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwrite_3.h>
#include <dxgi1_3.h>
#include <shellapi.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace gk::loader;
using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kClass[] = L"gronkadl.loader";
constexpr UINT kWake = WM_APP + 1;

// ---- the GPU -------------------------------------------------------------------------------
struct Gpu {
    ComPtr<ID3D11Device> d3d;
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<ID2D1Factory1> d2d;
    ComPtr<ID2D1Device> device;
    ComPtr<ID2D1DeviceContext> dc;
    ComPtr<IDWriteFactory5> dw;

    bool init() {
        const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, &d3d,
                                       nullptr, nullptr);
        if (FAILED(hr))
            hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, &d3d, nullptr, nullptr);
        if (FAILED(hr) || FAILED(d3d.As(&dxgi))) return false;
        D2D1_FACTORY_OPTIONS fo{};
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &fo, (void**)d2d.GetAddressOf())))
            return false;
        if (FAILED(d2d->CreateDevice(dxgi.Get(), &device)) ||
            FAILED(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc)))
            return false;
        return SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5), (IUnknown**)dw.GetAddressOf()));
    }
};

std::wstring lower_ext(const std::wstring& p) {
    const size_t dot = p.find_last_of(L'.');
    return dot == std::wstring::npos ? L"" : sys::lower(p.substr(dot));
}

// ---- dropping a DLL on the window ----------------------------------------------------------------
class DropTarget : public IDropTarget {
public:
    explicit DropTarget(App& app, HWND hwnd) : app_(app), hwnd_(hwnd) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == IID_IUnknown || id == IID_IDropTarget) { *out = this; AddRef(); return S_OK; }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override { const ULONG r = --refs_; if (!r) delete this; return r; }

    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD, POINTL, DWORD* effect) override {
        file_ = first_file(data);
        app_.drag_over = true;
        app_.drag_ok = !file_.empty() && lower_ext(file_) == L".dll";
        *effect = app_.drag_ok ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        InvalidateRect(hwnd_, nullptr, FALSE);
        PostMessageW(hwnd_, kWake, 0, 0);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD* effect) override {
        *effect = app_.drag_ok ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        app_.drag_over = false;
        PostMessageW(hwnd_, kWake, 0, 0);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD, POINTL, DWORD* effect) override {
        app_.drag_over = false;
        const std::wstring f = first_file(data);
        *effect = DROPEFFECT_NONE;
        if (!f.empty() && lower_ext(f) == L".dll") {
            app_.add_build(f);
            app_.page = Page::Builds;
            *effect = DROPEFFECT_COPY;
        } else if (!f.empty()) {
            app_.toast(L"Only DLL files can be added.", 2);
        }
        PostMessageW(hwnd_, kWake, 0, 0);
        return S_OK;
    }

private:
    static std::wstring first_file(IDataObject* data) {
        FORMATETC fmt{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        STGMEDIUM med{};
        if (FAILED(data->GetData(&fmt, &med))) return {};
        std::wstring out;
        if (HDROP drop = (HDROP)GlobalLock(med.hGlobal)) {
            wchar_t buf[MAX_PATH * 2];
            if (DragQueryFileW(drop, 0, buf, MAX_PATH * 2)) out = buf;
            GlobalUnlock(med.hGlobal);
        }
        ReleaseStgMedium(&med);
        return out;
    }
    App& app_;
    HWND hwnd_;
    std::wstring file_;
    ULONG refs_ = 1;
};

// ---- the window ---------------------------------------------------------------------------------
struct Window {
    App app;
    Gpu gpu;
    Paint paint;
    Ui ui{paint};
    HWND hwnd = nullptr;
    ComPtr<IDXGISwapChain1> chain;
    ComPtr<ID2D1Bitmap1> target;
    ComPtr<IDCompositionDevice> comp;
    ComPtr<IDCompositionTarget> comp_target;
    ComPtr<IDCompositionVisual> visual;
    UINT dpi = 96;
    bool dirty = true;
    LARGE_INTEGER freq{}, last{};
    bool tracking = false;
    HICON icon_big = nullptr, icon_small = nullptr;

    float scale() const { return dpi / 96.f * std::clamp(app.opts.scale, 80, 150) / 100.f; }
    int px(float dip) const { return (int)std::lround(dip * scale()); }
    SIZE size() const { return {px(kCardW + 2 * kMargin), px(kCardH + 2 * kMargin)}; }

    // A graphics call that failed, to the log, once per step.
    bool check(HRESULT hr, const wchar_t* step) {
        if (SUCCEEDED(hr)) return true;
        static std::wstring last_step;
        if (last_step != step) {
            wchar_t buf[160];
            swprintf(buf, 160, L"Drawing failed: %ls (0x%08lx)", step, (unsigned long)hr);
            app.say(2, buf);
            last_step = step;
        }
        return false;
    }

    bool make_target() {
        target.Reset();
        gpu.dc->SetTarget(nullptr);
        const SIZE s = size();
        if (!chain) {
            ComPtr<IDXGIAdapter> adapter;
            ComPtr<IDXGIFactory2> factory;
            if (!check(gpu.dxgi->GetAdapter(&adapter), L"adapter") || !check(adapter->GetParent(IID_PPV_ARGS(&factory)), L"factory"))
                return false;
            DXGI_SWAP_CHAIN_DESC1 d{};
            d.Width = (UINT)s.cx;
            d.Height = (UINT)s.cy;
            d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            d.SampleDesc.Count = 1;
            d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            d.BufferCount = 2;
            d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
            d.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
            d.Scaling = DXGI_SCALING_STRETCH;
            if (!check(factory->CreateSwapChainForComposition(gpu.d3d.Get(), &d, nullptr, &chain), L"swap chain") ||
                !check(DCompositionCreateDevice(gpu.dxgi.Get(), IID_PPV_ARGS(&comp)), L"composition device") ||
                !check(comp->CreateTargetForHwnd(hwnd, TRUE, &comp_target), L"composition target") ||
                !check(comp->CreateVisual(&visual), L"composition visual") ||
                !check(visual->SetContent(chain.Get()), L"visual content") || !check(comp_target->SetRoot(visual.Get()), L"root") ||
                !check(comp->Commit(), L"commit"))
                return false;
        } else if (!check(chain->ResizeBuffers(2, (UINT)s.cx, (UINT)s.cy, DXGI_FORMAT_B8G8R8A8_UNORM, 0), L"resize")) {
            return false;
        }
        ComPtr<IDXGISurface> surface;
        if (!check(chain->GetBuffer(0, IID_PPV_ARGS(&surface)), L"back buffer")) return false;
        const float d = 96.f * scale();
        const D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), d, d);
        return check(gpu.dc->CreateBitmapFromDxgiSurface(surface.Get(), &bp, &target), L"target bitmap");
    }

    void render() {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        const float dt = last.QuadPart ? (float)(now.QuadPart - last.QuadPart) / freq.QuadPart : 1 / 60.f;
        last = now;
        app.tick((double)now.QuadPart / freq.QuadPart);
        if (app.want_close) { PostMessageW(hwnd, WM_CLOSE, 0, 0); app.want_close = false; }
        if (IsIconic(hwnd) || !target) { ui.finish(); return; }

        ui.frame(dt);
        gpu.dc->SetTarget(target.Get());
        const float d = 96.f * scale();
        gpu.dc->SetDpi(d, d);
        gpu.dc->BeginDraw();
        gpu.dc->Clear(D2D1::ColorF(0, 0, 0, 0));
        gpu.dc->SetTransform(D2D1::Matrix3x2F::Translation(kMargin, kMargin));
        paint.begin(gpu.dc.Get());
        paint.shadow({0, 0, kCardW, kCardH}, 12, 9, 6, 0.55f);
        draw(app, ui, hwnd);
        paint.end();
        check(gpu.dc->EndDraw(), L"draw");
        check(chain->Present(1, 0), L"present");
        ui.finish();
        dirty = false;
    }

    void place() {
        RECT r;
        GetWindowRect(hwnd, &r);
        app.opts.win_x = r.left;
        app.opts.win_y = r.top;
        app.save_options();
    }

    void make_icons() {
        // The G in white on a dark rounded square, drawn for the taskbar and the title.
        ComPtr<IWICImagingFactory> wic;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return;
        for (int n : {32, 16}) {
            ComPtr<IWICBitmap> bmp;
            if (FAILED(wic->CreateBitmap(n, n, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bmp))) continue;
            ComPtr<ID2D1RenderTarget> rt;
            const D2D1_RENDER_TARGET_PROPERTIES rp = D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            if (FAILED(gpu.d2d->CreateWicBitmapRenderTarget(bmp.Get(), rp, &rt))) continue;
            ComPtr<ID2D1DeviceContext> dc;
            if (FAILED(rt.As(&dc))) continue;
            dc->BeginDraw();
            dc->Clear(D2D1::ColorF(0, 0, 0, 0));
            paint.begin(dc.Get());
            const float s = (float)n;
            paint.fill_round({0, 0, s, s}, s * 0.22f, pal::bg);
            paint.mark(s / 2, s / 2, s * 0.62f, pal::ink);
            paint.end();
            dc->EndDraw();
            std::vector<uint8_t> px((size_t)n * n * 4);
            bmp->CopyPixels(nullptr, n * 4, (UINT)px.size(), px.data());
            BITMAPV5HEADER bh{};
            bh.bV5Size = sizeof bh;
            bh.bV5Width = n;
            bh.bV5Height = -n;
            bh.bV5Planes = 1;
            bh.bV5BitCount = 32;
            bh.bV5Compression = BI_RGB;
            void* bits = nullptr;
            HDC screen = GetDC(nullptr);
            HBITMAP color = CreateDIBSection(screen, (BITMAPINFO*)&bh, DIB_RGB_COLORS, &bits, nullptr, 0);
            ReleaseDC(nullptr, screen);
            if (!color) continue;
            memcpy(bits, px.data(), px.size());
            HBITMAP mask = CreateBitmap(n, n, 1, 1, nullptr);
            ICONINFO ii{TRUE, 0, 0, mask, color};
            HICON icon = CreateIconIndirect(&ii);
            DeleteObject(color);
            DeleteObject(mask);
            (n == 32 ? icon_big : icon_small) = icon;
        }
        if (icon_big) SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)icon_big);
        if (icon_small) SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)icon_small);
    }

    LRESULT proc(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_NCHITTEST: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd, &pt);
            const float x = pt.x / scale() - kMargin, y = pt.y / scale() - kMargin;
            if (x < 0 || y < 0 || x >= kCardW || y >= kCardH) return HTTRANSPARENT;
            return is_caption(x, y) && !app.drag_over ? HTCAPTION : HTCLIENT;
        }
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                const LPCWSTR shape = ui.cursor == Cursor::Hand ? MAKEINTRESOURCEW(32649) : ui.cursor == Cursor::IBeam ? MAKEINTRESOURCEW(32513)
                                                                                                                       : MAKEINTRESOURCEW(32512);
                SetCursor(LoadCursorW(nullptr, shape));
                return TRUE;
            }
            break;
        case WM_MOUSEMOVE:
            ui.in.mx = GET_X_LPARAM(lp) / scale() - kMargin;
            ui.in.my = GET_Y_LPARAM(lp) / scale() - kMargin;
            if (!tracking) {
                TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&t);
                tracking = true;
            }
            dirty = true;
            return 0;
        case WM_MOUSELEAVE:
            tracking = false;
            if (!ui.in.down) ui.in.mx = ui.in.my = -1e6f;
            dirty = true;
            return 0;
        case WM_LBUTTONDOWN:
            SetCapture(hwnd);
            ui.in.down = true;
            ui.in.pressed = true;
            ui.in.mx = GET_X_LPARAM(lp) / scale() - kMargin;
            ui.in.my = GET_Y_LPARAM(lp) / scale() - kMargin;
            dirty = true;
            return 0;
        case WM_LBUTTONUP:
            ReleaseCapture();
            ui.in.down = false;
            ui.in.released = true;
            dirty = true;
            return 0;
        case WM_MOUSEWHEEL:
            ui.in.wheel += GET_WHEEL_DELTA_WPARAM(wp) / (float)WHEEL_DELTA;
            dirty = true;
            return 0;
        case WM_KEYDOWN:
            ui.in.keys.push_back((uint32_t)wp);
            ui.in.ctrl = GetKeyState(VK_CONTROL) < 0;
            ui.in.shift = GetKeyState(VK_SHIFT) < 0;
            dirty = true;
            return 0;
        case WM_CHAR:
            if (wp >= 32 && wp != 127) ui.in.chars.push_back((wchar_t)wp);
            dirty = true;
            return 0;
        case WM_DPICHANGED: {
            dpi = HIWORD(wp);
            const RECT* r = (const RECT*)lp;
            const SIZE s = size();
            SetWindowPos(hwnd, nullptr, r->left, r->top, s.cx, s.cy, SWP_NOZORDER | SWP_NOACTIVATE);
            make_target();
            dirty = true;
            return 0;
        }
        case WM_ACTIVATE:
            dirty = true;
            break;
        case kWake:
            dirty = true;
            return 0;
        case WM_EXITSIZEMOVE:
            place();
            return 0;
        case WM_CLOSE:
            place();
            RevokeDragDrop(hwnd);
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    static LRESULT CALLBACK thunk(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        Window* self = (Window*)GetWindowLongPtrW(h, GWLP_USERDATA);
        if (msg == WM_NCCREATE) {
            self = (Window*)((CREATESTRUCTW*)lp)->lpCreateParams;
            self->hwnd = h;
            SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)self);
        }
        return self ? self->proc(msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
    }

    int run(int show) {
        QueryPerformanceFrequency(&freq);
        if (!gpu.init() || !paint.init(gpu.d2d.Get(), gpu.dw.Get())) {
            MessageBoxW(nullptr, L"The loader couldn't start its graphics.", L"gronkadl", MB_ICONERROR);
            return 1;
        }
        WNDCLASSEXW wc{sizeof wc};
        wc.lpfnWndProc = thunk;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));   // the arrow
        wc.lpszClassName = kClass;
        RegisterClassExW(&wc);

        // Read the options before placing the window.
        std::string ini;
        if (sys::read_file(sys::data_dir() + L"\\loader.ini", ini, 1 << 20)) app.opts = gk::launcher::parse_options(ini);
        POINT at{app.opts.win_x, app.opts.win_y};
        const bool remembered = app.opts.win_x != INT32_MIN && MonitorFromPoint({at.x + 40, at.y + 40}, MONITOR_DEFAULTTONULL);
        HMONITOR mon = remembered ? MonitorFromPoint({at.x + 40, at.y + 40}, MONITOR_DEFAULTTONEAREST)
                                  : MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
        UINT dx = 96, dy = 96;
        using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
        if (HMODULE shcore = LoadLibraryW(L"shcore.dll")) {
            if (auto f = (GetDpiForMonitorFn)GetProcAddress(shcore, "GetDpiForMonitor")) f(mon, 0, &dx, &dy);
        }
        dpi = dx;
        const SIZE s = size();
        if (!remembered) {
            MONITORINFO mi{sizeof mi};
            GetMonitorInfoW(mon, &mi);
            at.x = (mi.rcWork.left + mi.rcWork.right - s.cx) / 2;
            at.y = (mi.rcWork.top + mi.rcWork.bottom - s.cy) / 2;
        }
        CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_APPWINDOW, kClass, L"gronkadl", WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU,
                        at.x, at.y, s.cx, s.cy, nullptr, nullptr, wc.hInstance, this);
        if (!hwnd) return 1;
        app.start(hwnd);
        dpi = GetDpiForWindow(hwnd);
        SetWindowPos(hwnd, nullptr, 0, 0, size().cx, size().cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        if (!make_target()) {
            MessageBoxW(nullptr, L"The loader couldn't make its window.", L"gronkadl", MB_ICONERROR);
            return 1;
        }
        make_icons();
        RegisterDragDrop(hwnd, new DropTarget(app, hwnd));
        render();
        ShowWindow(hwnd, app.opts.start_minimised ? SW_SHOWMINNOACTIVE : show);

        MSG m;
        for (;;) {
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                if (m.message == WM_QUIT) { app.stop(); return (int)m.wParam; }
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
            const bool moving = ui.animating() || app.load.busy() || !app.toasts.empty();
            if (dirty || moving) render();
            if (!moving) {
                // Idle: wake for input, the watcher's news, or a slow tick.
                if (MsgWaitForMultipleObjects(0, nullptr, FALSE, 500, QS_ALLINPUT) == WAIT_TIMEOUT) dirty = true;
            }
        }
    }
};

// ---- the offscreen shots ------------------------------------------------------------------------
bool save_png(Gpu& gpu, ID2D1Bitmap1* src, const std::wstring& path) {
    const D2D1_SIZE_U sz = src->GetPixelSize();
    ComPtr<ID2D1Bitmap1> cpu;
    const D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(gpu.dc->CreateBitmap(sz, nullptr, 0, bp, &cpu)) || FAILED(cpu->CopyFromBitmap(nullptr, src, nullptr))) return false;
    D2D1_MAPPED_RECT mapped{};
    if (FAILED(cpu->Map(D2D1_MAP_OPTIONS_READ, &mapped))) return false;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frame;
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
              SUCCEEDED(wic->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
              SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
              SUCCEEDED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) && SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) &&
              SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(sz.width, sz.height));
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppPBGRA;
    ok = ok && SUCCEEDED(frame->SetPixelFormat(&fmt)) &&
         SUCCEEDED(frame->WritePixels(sz.height, mapped.pitch, mapped.pitch * sz.height, mapped.bits)) &&
         SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
    cpu->Unmap();
    return ok;
}

int shots(const std::wstring& dir, std::vector<std::string> names) {
    Gpu gpu;
    Paint paint;
    if (!gpu.init() || !paint.init(gpu.d2d.Get(), gpu.dw.Get())) { fprintf(stderr, "graphics failed\n"); return 1; }
    if (names.empty())
        names = {"home", "home-running", "home-launching", "home-loading", "home-injecting", "home-loaded", "home-failed",
                 "home-vulkan", "home-nobuild", "home-mismatch", "home-toast", "home-hover", "home-card-hover", "options-tip",
                 "builds", "builds-hover", "builds-drop", "options", "log", "anim-check", "anim-fail", "anim-back"};
    sys::make_dirs(dir);
    const float k = 2;   // drawn at 200 %
    const float wdip = kCardW + 2 * kMargin, hdip = kCardH + 2 * kMargin;
    ComPtr<ID2D1Bitmap1> target;
    const D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96 * k, 96 * k);
    if (FAILED(gpu.dc->CreateBitmap({(UINT32)(wdip * k), (UINT32)(hdip * k)}, nullptr, 0, bp, &target))) return 1;
    int failed = 0;
    auto frame = [&](App& app, Ui& ui) {
        ui.frame(1 / 60.f);
        app.now += 1 / 60.0;
        app.tick(app.now);
        gpu.dc->SetTarget(target.Get());
        gpu.dc->SetDpi(96 * k, 96 * k);
        gpu.dc->BeginDraw();
        gpu.dc->Clear(D2D1::ColorF(0x22 / 255.f, 0x24 / 255.f, 0x29 / 255.f, 1));
        gpu.dc->SetTransform(D2D1::Matrix3x2F::Translation(kMargin, kMargin));
        paint.begin(gpu.dc.Get());
        paint.shadow({0, 0, kCardW, kCardH}, 12, 9, 6, 0.55f);
        draw(app, ui, nullptr);
        paint.end();
        gpu.dc->EndDraw();
        ui.finish();
    };
    auto save = [&](const std::string& name) {
        const std::wstring out = dir + L"\\" + sys::widen(name) + L".png";
        if (save_png(gpu, target.Get(), out)) printf("shot %s\n", name.c_str());
        else { printf("failed %s\n", name.c_str()); ++failed; }
    };
    for (const std::string& name : names) {
        reset_screens();
        App app;
        std::string scenario = name;
        Ui ui(paint);
        // The pointer over: the Load button, the build card, the gear, a picked build.
        if (name == "home-hover") { scenario = "home"; ui.in.mx = 190; ui.in.my = 522; }
        if (name == "home-card-hover") { scenario = "home"; ui.in.mx = 190; ui.in.my = 420; }
        if (name == "options-tip") { scenario = "home"; ui.in.mx = kCardW - 6 - 17; ui.in.my = 62; }
        if (name == "builds-hover") { scenario = "builds"; ui.in.mx = 190; ui.in.my = 470; }

        // The mark's animations, frame by frame: into a check, into an X, and
        // from the check back to the G.
        if (name.starts_with("anim-")) {
            app.demo(name == "anim-back" ? "home-loaded" : "home-injecting");
            for (int f = 0; f < 60; ++f) frame(app, ui);
            if (name == "anim-check") {
                app.load.loaded(true, "");
                app.watch.held = L"gronkadl-" + sys::widen(app.builds[0].hash.substr(0, 12)) + L".dll";
            } else if (name == "anim-fail") {
                app.load.loaded(false, "Deadlock closed while loading.");
            } else {
                app.load.reset();
                app.watch.held.clear();
            }
            const int caps[] = {1, 4, 8, 12, 16, 20, 26, 32, 40, 52, 70};
            for (int f = 1, c = 0; f <= 70; ++f) {
                frame(app, ui);
                if (c < 11 && f == caps[c]) { save(name + "-" + std::to_string(f)); ++c; }
            }
            continue;
        }

        app.demo(scenario);
        // Let every eased value arrive.
        for (int f = 0; f < 120; ++f) frame(app, ui);
        save(name);
    }
    return failed ? 1 : 0;
}

// A windowed program's text output: the pipe or file it was handed, or else
// the console it was started from.
void attach_output() {
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out && out != INVALID_HANDLE_VALUE && GetFileType(out) != FILE_TYPE_UNKNOWN) return;
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;
    FILE* f = nullptr;
    freopen_s(&f, "CONOUT$", "w", stdout);
    freopen_s(&f, "CONOUT$", "w", stderr);
}

gk::launcher::Seen seen_of(const sys::Watch& w) {
    gk::launcher::Seen s;
    s.running = w.game;
    s.mapped = w.mapped;
    s.renderer = (gk::launcher::Renderer)w.renderer;
    s.window = w.window;
    s.held = !w.held.empty();
    return s;
}

// What the watcher sees of a process, once, and whether it counts as up.
int look_once(const std::wstring& exe) {
    const sys::Watch w = sys::look(exe);
    const char* renderers[] = {"none", "DirectX 11", "Vulkan"};
    printf("steam %d\nrunning %d (pid %lu)\nclient.dll %d\nrender system %s\nwindow %d\nbuild in it %s\nup %d\n", w.steam,
           w.game, w.pid, w.mapped, renderers[std::min<int>(w.renderer, 2)], w.window,
           w.held.empty() ? "none" : sys::narrow(w.held).c_str(), gk::launcher::ready(seen_of(w)));
    return 0;
}

// The loader's way into a game, against the stand-in (gk_host --external):
// the copy named by its hash, LoadLibraryW on a remote thread, the build seen
// in the game's modules, the unload event, twice over. The game's own modules
// aren't in the stand-in, so it must not count as up.
int standin(const std::wstring& out) {
    int failures = 0;
    auto check = [&](bool ok, const char* what) {
        printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
        fflush(stdout);
        if (!ok) ++failures;
        return ok;
    };
    auto until = [](auto done, int ms) {
        for (int waited = 0; !done(); waited += 50) {
            if (waited >= ms) return false;
            Sleep(50);
        }
        return true;
    };
    const std::wstring dir = sys::exe_dir();
    const std::wstring host = dir + L"\\gk_host.exe", dll = dir + L"\\gronkadl.dll";
    if (!check(sys::exists(host) && sys::exists(dll), "gk_host.exe and gronkadl.dll next to the loader")) return 1;

    std::string why;
    const std::wstring copy = live_copy(dll, why);
    const std::string hash = sys::hash_file(dll);
    check(!copy.empty(), "the build is copied for loading");
    if (copy.empty()) { printf("     %s\n", why.c_str()); return 1; }
    check(sys::lower(sys::file_name(copy)) == sys::lower(L"gronkadl-" + sys::widen(hash.substr(0, 12)) + L".dll"),
          "the copy is named by the build's SHA-256");
    check(sys::hash_file(copy) == hash, "the copy is the build, byte for byte");

    sys::make_dirs(out);
    std::wstring cmd = L"\"" + host + L"\" \"" + out + L"\" --external";
    // Its report goes where this one does, with no console window of its own.
    STARTUPINFOW si{sizeof si};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = GetStdHandle(STD_OUTPUT_HANDLE);
    PROCESS_INFORMATION pi{};
    if (!check(CreateProcessW(host.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi),
               "the stand-in game started"))
        return 1;
    CloseHandle(pi.hThread);
    const DWORD pid = pi.dwProcessId;
    sys::Watch w;
    const bool seen = until([&] { w = sys::look(L"gk_host.exe"); return w.game && w.pid == pid && w.window; }, 15000);
    check(seen, "the watcher sees its process and its window");
    check(seen && !gk::launcher::ready(seen_of(w)), "without the game's modules it doesn't count as up");

    // The stand-in says when it is ready for each step: to be loaded, then
    // (once it has checked the overlay and the menu) to be unloaded.
    wchar_t turn_name[64];
    swprintf(turn_name, 64, L"Local\\gk-host-turn-%lu", pid);
    HANDLE turn = nullptr;
    until([&] { return (turn = OpenEventW(SYNCHRONIZE, FALSE, turn_name)) != nullptr; }, 10000);
    check(turn != nullptr, "the stand-in takes turns");
    auto its_turn = [&] { return turn && WaitForSingleObject(turn, 30000) == WAIT_OBJECT_0; };
    for (int round = 1; round <= 2 && seen && turn; ++round) {
        printf("-- round %d\n", round);
        check(its_turn(), "the stand-in is ready for the build");
        why.clear();
        check(sys::inject(pid, copy, why), "LoadLibraryW on a thread in the game");
        if (!why.empty()) printf("     %s\n", why.c_str());
        const std::wstring name = sys::lower(sys::file_name(copy));
        check(until([&] { return sys::lower(sys::file_name(sys::look(L"gk_host.exe").held)) == name; }, 10000),
              "the watcher sees the copy in the game");
        check(its_turn(), "the stand-in checked the build in it");
        check(sys::ask_unload(pid), "the unload event is set");
        check(until([&] { return sys::look(L"gk_host.exe").held.empty(); }, 15000), "the watcher sees the build leave");
    }
    if (turn) CloseHandle(turn);

    const bool ended = WaitForSingleObject(pi.hProcess, 20000) == WAIT_OBJECT_0;
    DWORD code = 1;
    if (ended) GetExitCodeProcess(pi.hProcess, &code);
    else TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hProcess);
    check(ended && code == 0, "the stand-in's own checks all passed");
    printf("%s: %d failure%s\n", failures ? "FAILED" : "ALL PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    OleInitialize(nullptr);
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc >= 2 && !wcsncmp(argv[1], L"--", 2)) {
        attach_output();
        int rc = 2;
        if (!wcscmp(argv[1], L"--shots") && argc >= 3) {
            std::vector<std::string> names;
            for (int i = 3; i < argc; ++i) names.push_back(sys::narrow(argv[i]));
            rc = shots(argv[2], names);
        } else if (!wcscmp(argv[1], L"--look")) {
            rc = look_once(argc >= 3 ? argv[2] : L"deadlock.exe");
        } else if (!wcscmp(argv[1], L"--standin") && argc >= 3) {
            rc = standin(argv[2]);
        } else {
            // A flag it doesn't know never opens the window.
            fprintf(stderr, "usage: gk_loader [--shots <dir> [names] | --look [exe] | --standin <dir>]\n");
        }
        fflush(stdout);
        LocalFree(argv);
        OleUninitialize();
        return rc;
    }
    LocalFree(argv);

    // One loader at a time: a second one brings the first forward.
    HANDLE once = CreateMutexW(nullptr, TRUE, L"Local\\gronkadl-loader");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND other = FindWindowW(kClass, nullptr)) {
            if (IsIconic(other)) ShowWindow(other, SW_RESTORE);
            SetForegroundWindow(other);
        }
        return 0;
    }
    int rc = 0;
    {
        Window* w = new Window;
        rc = w->run(show);
        delete w;
    }
    if (once) CloseHandle(once);
    OleUninitialize();
    return rc;
}
