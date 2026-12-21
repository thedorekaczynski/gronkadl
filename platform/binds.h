// platform/binds.h - a key on a setting. On a switch: Hold (on while the
// key is down) or Toggle (each press flips it). On a number or a choice: the
// bind's value while the key is down (Hold), or from one press to the next
// (Toggle); let go, it reads as set again. Set from the setting's
// right-click menu; saved with the config.
#pragma once
#include "platform/settings.h"
#include <optional>

namespace gk::binds {

enum class Mode : uint8_t { Hold, Toggle };

struct Bind {
    cfg::Var* target = nullptr;
    int vk = 0;
    Mode mode = Mode::Hold;
    double value = 0;      // a number's or choice's value while the bind is on; unused on a switch
    bool down = false;     // the key, last tick
    bool wait_release = false;  // a key held across a scope change needs a fresh press
};

constexpr int kMax = 64;

// Readers keep copies so a concurrent rebind cannot change a row mid-draw.
struct Snapshot {
    Bind entries[kMax];
    int count = 0;
    const Bind* begin() const { return entries; }
    const Bind* end() const { return entries + count; }
};
std::optional<Bind> find(const cfg::Var* target);
// vk 0 removes the bind. False when the table is full or the setting takes
// no key. Changing only the value of a bind that is on applies it at once.
bool set(cfg::Var* target, int vk, Mode mode, double value = 0);
Snapshot all();
uint64_t revision();
void clear();

// Nothing ships bound: every bind is one the user added, from the setting's
// right-click menu.

// Reads the keyboard and applies the binds. Worker thread. `suppressed` while
// the user is typing in the menu, so a letter typed into a field is not a bind.
using Allowed = bool (*)(const char* path);
void step(Bind& b, bool pressed, bool allowed);
using Pressed = bool (*)(int vk);
void tick(bool suppressed, Allowed allowed = nullptr, Pressed pressed = nullptr);

const char* mode_name(Mode m);

} // namespace gk::binds
