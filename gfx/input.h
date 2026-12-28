// gfx/input.h - mouse and keyboard for the UI, one frame at a time.
//
// Window messages are fed from any thread (the window procedure); begin()
// drains them on the render thread once per frame. Positions are LOGICAL units:
// messages arrive in pixels and are divided by `scale` here, once.
#pragma once
#include "core/base.h"
#include <windows.h>
#include <string>

namespace gk::gfx {

struct Input {
    Point mouse{}, previous{}, press_at{};
    bool down = false, pressed = false, released = false, double_click = false;
    bool right_down = false, right_pressed = false;
    bool ctrl = false, shift = false, alt = false;
    float scale = 1;
    float wheel = 0;
    static constexpr int kMaxKeys = 16;
    int keys[kMaxKeys]{};       // keys pressed this frame (with auto-repeat), in order
    int nkeys = 0;
    std::wstring text;          // characters typed this frame
    bool focused = true;
    double press_time = 0;      // gk::now() of the last left press
    // When set, the cursor is also polled from the OS each frame: a raw-input
    // game does not always deliver WM_MOUSEMOVE.
    HWND poll = nullptr;
    // How far the pointer reaches below its tip, in the same units as
    // `mouse`, so a tooltip can open clear of it. Measured from the cursor's
    // image while polling; a standard arrow's otherwise.
    float pointer = 20;

    void feed(UINT message, WPARAM w, LPARAM l);
    void begin();
    bool key_pressed(int vk) const;
    // Removes a key from this frame's list: a handler that used it.
    void consume_key(int vk);
    Point drag_delta() const { return mouse - press_at; }

private:
    struct Event { UINT message; WPARAM w; LPARAM l; };
    SRWLOCK lock_ = SRWLOCK_INIT;
    Event queue_[512]{};
    unsigned count_ = 0;
    double last_press_ = 0;
    Point last_press_at_{};
};

// The Windows clipboard, as UTF-8.
bool clipboard_set(const char* utf8);
std::string clipboard_get();

} // namespace gk::gfx
