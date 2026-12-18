// tools/host.cpp - the app layer's test bench: a stand-in for the game.
//
//   gk_host.exe <out-dir>
//
// Opens a window with a D3D11 swap chain (WARP, so it runs anywhere) and
// presents frames the way a game does. Then, twice over:
//   1. LoadLibrary("gronkadl.dll") next to this exe;
//   2. waits for the DLL to hook Present (the function's first bytes change);
//   3. sends the menu key to the window and saves a screenshot of the frame;
//   4. signals Local\gronkadl-unload-<pid> and waits for the DLL to leave;
//   5. checks Present's bytes and the window procedure are exactly as before.
// Loading twice is the point: a clean unload is what lets a new build go into
// the same game without restarting it.
//
// GRONKADL_HOME points the DLL at <out-dir>\home, so the real config and
// log are never touched. Exit code 0 when every check passed.
//
//   gk_host.exe <out-dir> --external
//
// The same rounds with the loader doing the loading (gk_loader.exe
// --standin). The host sets Local\gk-host-turn-<pid> each time it is ready
// for the loader's next step: load the DLL (under any name), and, once the
// host has checked it, ask it to leave.
//
// Last, a child copy (`gk_host.exe <dir> --exit-loaded`) loads the DLL and
// then exits the way the game does when it quits, with the DLL still in it.
// The exit code must be 0: the DLL's static teardown runs after Windows has
// ended its threads and must not abort the exiting process.
#include <d3d11.h>
#include <dxgi.h>
#include <tlhelp32.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using Microsoft::WRL::ComPtr;

namespace {

int g_failures = 0;
void check(bool ok, const char* what) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_failures;
}

LRESULT CALLBACK host_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_CLOSE) return 0;
    return DefWindowProcW(h, m, w, l);
}

struct Game {
    HWND hwnd = nullptr;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain> chain;
    ComPtr<ID3D11RenderTargetView> rtv;
    int w = 1280, h = 720;
    unsigned char present_bytes[16]{};

    bool init() {
        WNDCLASSEXW wc{sizeof wc};
        wc.lpfnWndProc = host_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"gk-host";
        RegisterClassExW(&wc);
        RECT r{0, 0, w, h};
        AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
        hwnd = CreateWindowExW(0, wc.lpszClassName, L"gk_host", WS_OVERLAPPEDWINDOW, 40, 40, r.right - r.left,
                               r.bottom - r.top, nullptr, nullptr, wc.hInstance, nullptr);
        if (!hwnd) return false;
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        DXGI_SWAP_CHAIN_DESC sd{};
        sd.BufferCount = 1;
        sd.BufferDesc.Width = w;
        sd.BufferDesc.Height = h;
        sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.OutputWindow = hwnd;
        sd.SampleDesc.Count = 1;
        sd.Windowed = TRUE;
        // Sequential with one buffer keeps the frame after Present, so the
        // test can read back what the DLL drew into it.
        sd.SwapEffect = DXGI_SWAP_EFFECT_SEQUENTIAL;
        const D3D_FEATURE_LEVEL want = D3D_FEATURE_LEVEL_11_0;
        if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                                 &want, 1, D3D11_SDK_VERSION, &sd, &chain, &dev, nullptr, &ctx)))
            return false;
        ComPtr<ID3D11Texture2D> back;
        chain->GetBuffer(0, IID_PPV_ARGS(&back));
        dev->CreateRenderTargetView(back.Get(), nullptr, &rtv);
        memcpy(present_bytes, present_fn(), sizeof present_bytes);
        return true;
    }
    const void* present_fn() const { return (*(void***)chain.Get())[8]; }
    bool present_untouched() const { return !memcmp(present_bytes, present_fn(), sizeof present_bytes); }

    void frame() {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        const float clear[4] = {.18f, .2f, .24f, 1};
        ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
        ctx->ClearRenderTargetView(rtv.Get(), clear);
        chain->Present(0, 0);
        Sleep(8);
    }
    void frames(int n) { for (int i = 0; i < n; ++i) frame(); }
    template <class F> bool frames_until(F done, int ms) {
        for (int waited = 0; !done(); waited += 8) {
            if (waited >= ms) return false;
            frame();
        }
        return true;
    }

    // The back buffer as BGRA rows; also written as a PNG when `png` is set.
    bool grab(std::string& pixels, const wchar_t* png) {
        ComPtr<ID3D11Texture2D> back, staging;
        chain->GetBuffer(0, IID_PPV_ARGS(&back));
        D3D11_TEXTURE2D_DESC d{};
        back->GetDesc(&d);
        d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
        if (FAILED(dev->CreateTexture2D(&d, nullptr, &staging))) return false;
        ctx->CopyResource(staging.Get(), back.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) return false;
        pixels.resize((size_t)w * h * 4);
        for (int y = 0; y < h; ++y) memcpy(&pixels[(size_t)y * w * 4], (const char*)map.pData + (size_t)y * map.RowPitch, (size_t)w * 4);
        ctx->Unmap(staging.Get(), 0);
        if (png) save_png(pixels, png);
        return true;
    }

    void save_png(const std::string& px, const wchar_t* path) {
        ComPtr<IWICImagingFactory> f;
        ComPtr<IWICStream> s;
        ComPtr<IWICBitmapEncoder> enc;
        ComPtr<IWICBitmapFrameEncode> fr;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) return;
        f->CreateStream(&s);
        if (FAILED(s->InitializeFromFilename(path, GENERIC_WRITE))) return;
        f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc);
        enc->Initialize(s.Get(), WICBitmapEncoderNoCache);
        enc->CreateNewFrame(&fr, nullptr);
        fr->Initialize(nullptr);
        fr->SetSize(w, h);
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
        fr->SetPixelFormat(&fmt);
        fr->WritePixels(h, w * 4, (UINT)px.size(), (BYTE*)px.data());
        fr->Commit();
        enc->Commit();
    }
};

// Pixels that differ from the clear colour: what the DLL drew.
int drawn_pixels(const std::string& px) {
    int n = 0;
    for (size_t i = 0; i + 3 < px.size(); i += 4) {
        const int b = (unsigned char)px[i], g = (unsigned char)px[i + 1], r = (unsigned char)px[i + 2];
        if (std::abs(r - 46) > 6 || std::abs(g - 51) > 6 || std::abs(b - 61) > 6) ++n;
    }
    return n;
}

std::string read_file(const std::string& path) {
    std::string out;
    if (FILE* f = fopen(path.c_str(), "rb")) {
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
        fclose(f);
    }
    return out;
}

// Our DLL in this process, by any name: the loader loads a copy named by its hash.
bool ours_loaded() {
    const HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (s == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32W m{sizeof m};
    bool found = false;
    for (BOOL ok = Module32FirstW(s, &m); ok && !found; ok = Module32NextW(s, &m)) found = !_wcsnicmp(m.szModule, L"gronkadl", 8);
    CloseHandle(s);
    return found;
}

int count(const std::string& hay, const char* needle) {
    int n = 0;
    for (size_t at = hay.find(needle); at != std::string::npos; at = hay.find(needle, at + 1)) ++n;
    return n;
}

} // namespace

int main(int argc, char** argv) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const std::string out = argc > 1 ? argv[1] : "host";
    const bool external = argc > 2 && !strcmp(argv[2], "--external");
    const bool exit_loaded = argc > 2 && !strcmp(argv[2], "--exit-loaded");
    if (exit_loaded) SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    CreateDirectoryA(out.c_str(), nullptr);
    const std::string home = out + "\\home";
    CreateDirectoryA(home.c_str(), nullptr);
    DeleteFileA((home + "\\logs\\gronkadl.log").c_str());
    SetEnvironmentVariableA("GRONKADL_HOME", home.c_str());

    char exe[MAX_PATH];
    GetModuleFileNameA(nullptr, exe, sizeof exe);
    std::string dll = exe;
    dll = dll.substr(0, dll.find_last_of('\\') + 1) + "gronkadl.dll";

    Game game;
    check(game.init(), "a window and a D3D11 swap chain (WARP)");
    if (g_failures) return 1;
    const LONG_PTR host_proc_before = GetWindowLongPtrW(game.hwnd, GWLP_WNDPROC);
    game.frames(5);
    HANDLE turn = nullptr;
    if (external) {
        char name[64];
        snprintf(name, sizeof name, "Local\\gk-host-turn-%lu", GetCurrentProcessId());
        turn = CreateEventA(nullptr, FALSE, FALSE, name);
    }

    if (exit_loaded) {
        // Loaded and running, then the process ends without an unload.
        if (!LoadLibraryA(dll.c_str())) return 2;
        if (!game.frames_until([&] { return !game.present_untouched(); }, 10000)) return 3;
        game.frames(60);
        return 0;
    }

    for (int round = 1; round <= 2; ++round) {
        printf("-- load %d%s\n", round, external ? ", by the loader" : "");
        if (external) {
            SetEvent(turn);   // load it now
            check(game.frames_until(ours_loaded, 30000), "the loader loaded the DLL");
            if (!ours_loaded()) return 1;
        } else {
            const HMODULE m = LoadLibraryA(dll.c_str());
            check(m != nullptr, "LoadLibrary(gronkadl.dll)");
            if (!m) { printf("     error %lu, %s\n", GetLastError(), dll.c_str()); return 1; }
        }
        check(game.frames_until([&] { return !game.present_untouched(); }, 10000), "the DLL hooked Present");
        check(game.frames_until([&] { return GetWindowLongPtrW(game.hwnd, GWLP_WNDPROC) != host_proc_before; }, 5000),
              "the DLL subclassed the window on its first frame");
        game.frames(10);

        PostMessageW(game.hwnd, WM_KEYDOWN, VK_INSERT, 0);
        PostMessageW(game.hwnd, WM_KEYUP, VK_INSERT, 0xC0000001);
        game.frames(45);   // the menu's open animation
        std::string px;
        wchar_t shot[MAX_PATH];
        swprintf(shot, MAX_PATH, L"%hs\\host-load%d.png", out.c_str(), round);
        const bool grabbed = game.grab(px, shot);
        const int drawn = grabbed ? drawn_pixels(px) : 0;
        printf("     %d pixels drawn over the clear colour\n", drawn);
        check(grabbed && drawn > 50000, "the menu key opened the menu and it drew into the frame");

        char name[64];
        snprintf(name, sizeof name, "Local\\gronkadl-unload-%lu", GetCurrentProcessId());
        HANDLE ev = OpenEventA(EVENT_MODIFY_STATE, FALSE, name);
        check(ev != nullptr, "the DLL's unload event exists");
        // The loader asks the DLL to leave once this round is checked; alone, the host does.
        if (external) SetEvent(turn);   // ask it to leave now
        else if (ev) SetEvent(ev);
        if (ev) CloseHandle(ev);
        check(game.frames_until([] { return !ours_loaded(); }, 15000), "the DLL unloaded itself while frames kept coming");
        check(game.present_untouched(), "Present's first bytes are back as they were");
        check(GetWindowLongPtrW(game.hwnd, GWLP_WNDPROC) == host_proc_before, "the window procedure is the host's again");
        game.frames(20);
        std::string after;
        swprintf(shot, MAX_PATH, L"%hs\\host-after%d.png", out.c_str(), round);
        game.grab(after, shot);
        const int left = drawn_pixels(after);
        if (left) printf("     %d pixels still drawn\n", left);
        check(left == 0, "nothing of ours is drawn after the unload");
    }

    if (!external) {
        printf("-- exit with the DLL loaded\n");
        const std::string child_out = out + "\\exit";
        std::string cmd = std::string("\"") + exe + "\" \"" + child_out + "\" --exit-loaded";
        STARTUPINFOA si{sizeof si};
        PROCESS_INFORMATION pi{};
        const bool started = CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi);
        check(started, "a second stand-in game started");
        if (started) {
            const bool ended = WaitForSingleObject(pi.hProcess, 60000) == WAIT_OBJECT_0;
            DWORD code = STILL_ACTIVE;
            GetExitCodeProcess(pi.hProcess, &code);
            if (!ended) TerminateProcess(pi.hProcess, 1);
            printf("     exit code 0x%08lX\n", code);
            check(ended && code == 0, "a game that quits with the DLL loaded exits cleanly");
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }

    const std::string log = read_file(home + "\\logs\\gronkadl.log");
    check(count(log, "unloaded cleanly") == 2, "the log has both clean unloads");
    check(count(log, "[overlay] bound") == 2, "the log has both overlay binds");
    printf("%s: %d failure%s\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}
