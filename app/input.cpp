// The game window's procedure, subclassed: the menu key, input for the UI,
// key events for features, and keeping input from the game while the menu
// has it.
//
// Source 2 reads the mouse through raw input and polls it in its own loop,
// so swallowing WM_INPUT frees the cursor but the camera keeps turning.
// While the menu takes the input, the game's raw mouse registration is
// removed, and put back verbatim when it closes. This runs
// on the window's thread, which is the thread that registered it.
//
// The game never translates its messages, so no WM_CHAR arrives: characters
// are made from each key press with ToUnicode, and any real WM_CHAR is
// ignored so a host that does translate does not type twice.
#include "app/app.h"
#include "app/hooks.h"
#include "core/log.h"
#include "platform/events.h"
#include "ui/menu.h"
#include "ui/prefs.h"
#include "ui/ui.h"
#include <windowsx.h>
#include <atomic>

namespace gk::app {
namespace {
std::atomic<HWND> g_hwnd{nullptr};
WNDPROC g_original = nullptr;
gfx::Input g_input;
std::atomic<int> g_request{0};
std::atomic<bool> g_grabbing{false};
bool g_visible = false;          // window thread: the menu's visibility last message
bool g_failed = false;           // our handling faulted: pass everything through
RAWINPUTDEVICE g_rid[16];
UINT g_nrid = 0;

// Takes the game's raw mouse (take=true) or gives back exactly what it had.
void raw_mouse(bool take) {
    if (take) {
        UINT n = 0;
        if (GetRegisteredRawInputDevices(nullptr, &n, sizeof(RAWINPUTDEVICE)) == (UINT)-1 || n == 0 || n > 16) return;
        if (GetRegisteredRawInputDevices(g_rid, &n, sizeof(RAWINPUTDEVICE)) == (UINT)-1) return;
        g_nrid = n;
        RAWINPUTDEVICE rm[16];
        UINT k = 0;
        for (UINT i = 0; i < n; ++i)
            if (g_rid[i].usUsagePage == 0x01 && g_rid[i].usUsage == 0x02) {   // generic desktop / mouse
                rm[k] = g_rid[i];
                rm[k].dwFlags = RIDEV_REMOVE;
                rm[k].hwndTarget = nullptr;
                ++k;
            }
        if (k && !RegisterRawInputDevices(rm, k, sizeof(RAWINPUTDEVICE)))
            GK_WARN("[input] could not take the raw mouse (%lu)", GetLastError());
    } else if (g_nrid) {
        if (!RegisterRawInputDevices(g_rid, g_nrid, sizeof(RAWINPUTDEVICE)))
            GK_WARN("[input] could not give the raw mouse back (%lu)", GetLastError());
        g_nrid = 0;
    }
}

// Brings the grab in line with the menu, on the window's thread.
void reconcile() {
    const bool visible = ui::menu_visible();
    if (visible != g_visible) {
        g_visible = visible;
        // Input reaches the UI only while it is open: a button released while
        // it was closed would stay down.
        if (!visible) { g_input.feed(WM_KILLFOCUS, 0, 0); g_input.feed(WM_SETFOCUS, 0, 0); }
    }
    const bool want = visible && ui::prefs::take_input.get();
    if (want == g_grabbing.load()) return;
    raw_mouse(want);
    if (want) ClipCursor(nullptr);
    g_grabbing.store(want);
}

// The virtual key a key or button message is about, and whether it went down.
int key_of(UINT m, WPARAM w, bool* down) {
    *down = false;
    switch (m) {
    case WM_KEYDOWN: case WM_SYSKEYDOWN: *down = true; return (int)w;
    case WM_KEYUP: case WM_SYSKEYUP: return (int)w;
    case WM_LBUTTONDOWN: *down = true; return VK_LBUTTON;
    case WM_LBUTTONUP: return VK_LBUTTON;
    case WM_RBUTTONDOWN: *down = true; return VK_RBUTTON;
    case WM_RBUTTONUP: return VK_RBUTTON;
    case WM_MBUTTONDOWN: *down = true; return VK_MBUTTON;
    case WM_MBUTTONUP: return VK_MBUTTON;
    case WM_XBUTTONDOWN: *down = true; return GET_XBUTTON_WPARAM(w) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2;
    case WM_XBUTTONUP: return GET_XBUTTON_WPARAM(w) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2;
    default: return 0;
    }
}

bool is_mouse(UINT m) {
    return (m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) || m == WM_INPUT;
}

// Whether the message's point is over the menu or one of its popovers.
bool over_menu(HWND h, UINT m, LPARAM l) {
    if (m == WM_INPUT) return false;
    POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    if (m == WM_MOUSEWHEEL || m == WM_MOUSEHWHEEL) ScreenToClient(h, &p);
    const float s = ui::scale() > 0 ? ui::scale() : 1;
    return ui::menu_covers({(float)p.x / s, (float)p.y / s});
}

// Our part of a message. True when it is handled and must not reach the game.
bool handle(HWND h, UINT m, WPARAM w, LPARAM l, LRESULT* out) {
    reconcile();
    const bool visible = g_visible;
    const bool typing = visible && ui::typing();
    bool down = false;
    const int vk = key_of(m, w, &down);
    const bool repeat = (m == WM_KEYDOWN || m == WM_SYSKEYDOWN) && (l & (1LL << 30));

    // The menu key, unless a field or a key capture has the keyboard.
    if (vk && vk == ui::prefs::key.get() && !typing) {
        if (down && !repeat) input_request(MenuRequest::Toggle);
        *out = 0;
        return true;
    }

    if (visible || m == WM_KILLFOCUS || m == WM_SETFOCUS) {
        if (m != WM_CHAR && m != WM_INPUT) g_input.feed(m, w, l);
        if (visible && (m == WM_KEYDOWN || m == WM_SYSKEYDOWN)) {
            BYTE ks[256];
            if (GetKeyboardState(ks)) {
                WCHAR buf[8];
                // Flag 4: leaves the keyboard's dead-key state alone, so the
                // game's own handling of the key is unchanged.
                const int n = ToUnicode((UINT)w, (UINT)((l >> 16) & 0xff), ks, buf, 8, 4);
                for (int i = 0; i < n; ++i)
                    if (buf[i] >= 0x20 && buf[i] != 0x7f) g_input.feed(WM_CHAR, buf[i], 0);
            }
        }
    }

    // Features' keys. Not while typing, not auto-repeat; a consumed key never
    // reaches the game.
    if (vk && !typing && !repeat && ev::key.emit(vk, down)) { *out = 0; return true; }

    if (!visible) return false;
    if (m == WM_SETCURSOR && LOWORD(l) == HTCLIENT) {
        SetCursor(LoadCursorW(nullptr, ui::cursor()));
        *out = TRUE;
        return true;
    }
    if (ui::prefs::take_input.get()) {
        switch (m) {
        case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK: case WM_MBUTTONDOWN:
        case WM_MBUTTONUP: case WM_XBUTTONDOWN: case WM_XBUTTONUP: case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
        case WM_KEYDOWN: case WM_KEYUP: case WM_CHAR: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
            *out = 0;
            return true;
        case WM_INPUT:
            // Kept from the game, but DefWindowProc still has to see it: that's
            // where Windows frees each raw-input packet, and a 1000 Hz mouse
            // sends a thousand a second while the menu is dragged.
            *out = DefWindowProcW(h, m, w, l);
            return true;
        default:
            return false;
        }
    }
    // Shared input: the game gets everything except clicks on the menu.
    if (is_mouse(m) && m != WM_MOUSEMOVE && over_menu(h, m, l)) { *out = 0; return true; }
    return false;
}

int filter(unsigned long code, unsigned long* out) {
    *out = code;
    return (code >> 30) == 3 ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
}
bool guarded(HWND h, UINT m, WPARAM w, LPARAM l, LRESULT* out, bool* handled, unsigned long* code) {
    __try { *handled = handle(h, m, w, l, out); return true; }
    __except (filter(GetExceptionCode(), code)) { return false; }
}

LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    hooks::InFlight in;
    if (!g_failed) {
        LRESULT out = 0;
        bool handled = false;
        unsigned long code = 0;
        if (!guarded(h, m, w, l, &out, &handled, &code)) {
            g_failed = true;
            GK_ERROR("[input] exception 0x%08lX in the window procedure; input passes straight to the game now", code);
        } else if (handled) {
            return out;
        }
    }
    return CallWindowProcW(g_original, h, m, w, l);
}

} // namespace

gfx::Input& ui_input() { return g_input; }

void input_request(MenuRequest r) { g_request.store((int)r); }
MenuRequest input_take_request() { return (MenuRequest)g_request.exchange(0); }
bool input_grabbing() { return g_grabbing.load(); }

void input_attach(HWND hwnd) {
    if (!hwnd || g_hwnd.load()) return;
    g_original = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)&wndproc);
    if (!g_original) { GK_ERROR("[input] could not subclass window %p (%lu)", (void*)hwnd, GetLastError()); return; }
    g_hwnd.store(hwnd);
    GK_INFO("[input] window %p subclassed", (void*)hwnd);
}

bool input_detach() {
    const HWND hwnd = g_hwnd.load();
    if (!hwnd) return true;
    if ((WNDPROC)GetWindowLongPtrW(hwnd, GWLP_WNDPROC) != &wndproc) {
        GK_ERROR("[input] something subclassed window %p after us; our procedure can't come out of the chain", (void*)hwnd);
        return false;
    }
    SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)g_original);
    g_hwnd.store(nullptr);
    // Normally the window thread gave the mouse back when the menu closed.
    if (g_grabbing.load()) { raw_mouse(false); g_grabbing.store(false); }
    GK_INFO("[input] window procedure restored");
    return true;
}

} // namespace gk::app
