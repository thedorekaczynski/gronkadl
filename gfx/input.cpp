#include "gfx/input.h"
#include "core/clock.h"
#include <windowsx.h>
#include <algorithm>
#include <cmath>

namespace gk::gfx {
namespace {

// How far the system pointer reaches below its tip, in pixels: its image's
// height under the hotspot (a monochrome cursor's mask stacks two images),
// of which an arrow fills about three quarters. Follows the display's
// scaling and Windows' pointer size. Cached per cursor. 0 when none shows:
// the game hid it, and the overlay draws its own arrow.
float pointer_reach() {
    CURSORINFO ci{sizeof ci};
    if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING) || !ci.hCursor) return 0;
    static HCURSOR last = nullptr;
    static float reach = 0;
    if (ci.hCursor == last) return reach;
    last = ci.hCursor;
    reach = 0;
    ICONINFO ii{};
    if (!GetIconInfo(ci.hCursor, &ii)) return reach;
    BITMAP bm{};
    const HBITMAP image = ii.hbmColor ? ii.hbmColor : ii.hbmMask;
    if (image && GetObjectW(image, sizeof bm, &bm)) {
        const int height = ii.hbmColor ? bm.bmHeight : bm.bmHeight / 2;
        if (height > (int)ii.yHotspot) reach = .75f * float(height - (int)ii.yHotspot);
    }
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    return reach;
}

} // namespace

void Input::feed(UINT m, WPARAM w, LPARAM l) {
    // Window housekeeping (especially WM_SETCURSOR) needs no queue slot.
    if (m != WM_KILLFOCUS && m != WM_SETFOCUS && !(m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) &&
        !(m >= WM_KEYFIRST && m <= WM_KEYLAST)) return;
    AcquireSRWLockExclusive(&lock_);
    // Only the latest position between button/key events affects this frame.
    if (m == WM_MOUSEMOVE && count_ && queue_[count_ - 1].message == m)
        queue_[count_ - 1] = {m, w, l};
    else if (count_ < std::size(queue_)) queue_[count_++] = {m, w, l};
    ReleaseSRWLockExclusive(&lock_);
}

bool Input::key_pressed(int vk) const {
    for (int i = 0; i < nkeys; ++i) if (keys[i] == vk) return true;
    return false;
}
void Input::consume_key(int vk) {
    for (int i = 0; i < nkeys; ++i) if (keys[i] == vk) keys[i] = 0;
}

void Input::begin() {
    pressed = released = right_pressed = double_click = false;
    wheel = 0; nkeys = 0; text.clear(); previous = mouse;
    Event pending[std::size(queue_)];
    unsigned n = 0;
    AcquireSRWLockExclusive(&lock_);
    n = count_; std::copy(queue_, queue_ + n, pending); count_ = 0;
    ReleaseSRWLockExclusive(&lock_);
    auto add_key = [&](int vk) { if (nkeys < kMaxKeys) keys[nkeys++] = vk; };
    auto at = [&](LPARAM l) { return Point{(float)GET_X_LPARAM(l) / scale, (float)GET_Y_LPARAM(l) / scale}; };
    for (unsigned i = 0; i < n; ++i) {
        const Event e = pending[i];
        switch (e.message) {
        case WM_MOUSEMOVE: mouse = at(e.l); break;
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
            mouse = at(e.l);
            const double t = now();
            double_click = t - last_press_ < .4 && std::fabs(mouse.x - last_press_at_.x) < 5 && std::fabs(mouse.y - last_press_at_.y) < 5;
            last_press_ = double_click ? 0 : t; last_press_at_ = mouse;
            down = pressed = true; press_at = mouse; press_time = t;
            break;
        }
        case WM_LBUTTONUP: mouse = at(e.l); down = false; released = true; break;
        case WM_RBUTTONDOWN: mouse = at(e.l); right_down = right_pressed = true; add_key(VK_RBUTTON); break;
        case WM_RBUTTONUP: right_down = false; break;
        // Key capture reads mouse buttons as keys: a bind can be a mouse button.
        case WM_MBUTTONDOWN: add_key(VK_MBUTTON); break;
        case WM_XBUTTONDOWN: add_key(GET_XBUTTON_WPARAM(e.w) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2); break;
        case WM_MOUSEWHEEL: wheel += (float)GET_WHEEL_DELTA_WPARAM(e.w) / WHEEL_DELTA; break;
        case WM_KEYDOWN: case WM_SYSKEYDOWN: {
            const int vk = (int)e.w;
            if (vk == VK_CONTROL) ctrl = true;
            if (vk == VK_SHIFT) shift = true;
            if (vk == VK_MENU) alt = true;
            // Auto-repeat is kept for editing and navigation keys only.
            const bool repeat = (e.l & (1LL << 30)) != 0;
            const bool repeats = vk == VK_BACK || vk == VK_DELETE || vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP ||
                                 vk == VK_DOWN || vk == VK_HOME || vk == VK_END || (ctrl && (vk == 'Z' || vk == 'Y'));
            if (!repeat || repeats) add_key(vk);
            break;
        }
        case WM_KEYUP: case WM_SYSKEYUP:
            if (e.w == VK_CONTROL) ctrl = false;
            if (e.w == VK_SHIFT) shift = false;
            if (e.w == VK_MENU) alt = false;
            break;
        case WM_CHAR: if (e.w >= 32 && e.w != 127) text += (wchar_t)e.w; break;
        case WM_KILLFOCUS: down = right_down = ctrl = shift = alt = false; released = true; focused = false; break;
        case WM_SETFOCUS: focused = true; break;
        }
    }
    if (poll && focused) {
        POINT p{};
        if (GetCursorPos(&p) && ScreenToClient(poll, &p)) mouse = {(float)p.x / scale, (float)p.y / scale};
        // The overlay's own arrow is drawn in the menu's units.
        const float reach = pointer_reach();
        pointer = reach > 0 && scale > 0 ? reach / scale : 16.f;
    }
}

bool clipboard_set(const char* utf8) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    if (n <= 0 || !OpenClipboard(nullptr)) return false;
    EmptyClipboard();
    bool ok = false;
    if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (size_t)n * sizeof(wchar_t))) {
        if (auto* p = (wchar_t*)GlobalLock(h)) {
            MultiByteToWideChar(CP_UTF8, 0, utf8, -1, p, n);
            GlobalUnlock(h);
            ok = SetClipboardData(CF_UNICODETEXT, h) != nullptr;
        }
        if (!ok) GlobalFree(h);
    }
    CloseClipboard();
    return ok;
}

std::string clipboard_get() {
    std::string out;
    if (!OpenClipboard(nullptr)) return out;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (auto* p = (const wchar_t*)GlobalLock(h)) {
            const int n = WideCharToMultiByte(CP_UTF8, 0, p, -1, nullptr, 0, nullptr, nullptr);
            if (n > 1) { out.resize((size_t)n - 1); WideCharToMultiByte(CP_UTF8, 0, p, -1, out.data(), n, nullptr, nullptr); }
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return out;
}

} // namespace gk::gfx
