// platform/binds.h - a key on any switch: Hold (on while the
// key is down) or Toggle (each press flips it). Set from the switch's
// right-click menu; saved with the config.
#pragma once
#include "platform/settings.h"
#include <span>

namespace gk::binds {

enum class Mode : uint8_t { Hold, Toggle };

struct Bind {
    cfg::Bool* target = nullptr;
    int vk = 0;
    Mode mode = Mode::Hold;
    bool down = false;     // the key, last tick
    bool before = false;   // Hold: the switch's value when the key went down
};

constexpr int kMax = 64;

// The bind on `target`, or null.
const Bind* find(const cfg::Var* target);
// vk 0 removes the bind. False when the table is full.
bool set(cfg::Bool* target, int vk, Mode mode);
std::span<const Bind> all();
void clear();

// Nothing ships bound: every bind is one the user added, from the switch's
// right-click menu.

// Reads the keyboard and applies the binds. Worker thread. `suppressed` while
// the user is typing in the menu, so a letter typed into a field is not a bind.
void tick(bool suppressed);

const char* mode_name(Mode m);

} // namespace gk::binds
