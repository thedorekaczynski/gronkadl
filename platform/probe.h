// platform/probe.h - live readouts for the Developer page.
//
// A probe is one line of engine state ("View matrix: client+0x34A1B20"),
// declared at namespace scope by whichever layer owns that state and written
// from whatever thread has it:
//
//   static Probe p_ents{"Game", "Entity system"};
//   p_ents.set("%p, %d entities", ges, n);
//
// The Developer page lists every probe by group. The text is a fixed buffer
// written in place, so a read racing a write can show a mixed line for one
// frame; it is always terminated. This is for people reading, not for logic.
#pragma once

namespace gk {

class Probe {
public:
    Probe(const char* group, const char* name);
    Probe(const Probe&) = delete;
    Probe& operator=(const Probe&) = delete;

    void set(const char* fmt, ...);
    void clear() { text_[0] = 0; }
    const char* group() const { return group_; }
    const char* name() const { return name_; }
    const char* text() const { return text_; }
    Probe* next() const { return next_; }
    static Probe* first();
    // Every probe, "Group / Name: text" a line, to `path`. For reading from
    // outside the game (app/outside.cpp).
    static bool write_all(const char* path);

private:
    const char* group_;
    const char* name_;
    char text_[120]{};
    Probe* next_ = nullptr;
};

} // namespace gk
