#include "features/combat/gate.h"
#include "ui/menu.h"
#include <windows.h>

namespace gk::combat {

bool can_act(const char** why) {
    const char* dummy;
    const char*& w = why ? *why : dummy;
    DWORD pid = 0;
    const HWND fg = GetForegroundWindow();
    if (!fg || !GetWindowThreadProcessId(fg, &pid) || pid != GetCurrentProcessId()) {
        w = "the game isn't the focused window";
        return false;
    }
    if (ui::menu_visible()) {
        w = "the menu is open";
        return false;
    }
    w = "";
    return true;
}

} // namespace gk::combat
