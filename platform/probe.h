// platform/probe.h - live readouts for the Developer page.
//
// A probe is one line of engine state ("View matrix: client+0x34A1B20"),
// declared at namespace scope by whichever layer owns that state and written
// from whatever thread has it:
//
//   static Probe p_ents{"Game", "Entity system"};
//   p_ents.set("%p, %d entities", ges, n);
//
// Read a whole line by value so a concurrent update cannot change it while
// the Developer page or the text exporter is formatting it.
#pragma once
#include <array>
#include <mutex>

namespace gk {

class Probe {
public:
    Probe(const char* group, const char* name);
    Probe(const Probe&) = delete;
    Probe& operator=(const Probe&) = delete;

    void set(const char* fmt, ...);
    using Line = std::array<char, 120>;
    void clear() { std::lock_guard lock(mu_); text_ = {}; }
    const char* group() const { return group_; }
    const char* name() const { return name_; }
    Line text() const { std::lock_guard lock(mu_); return text_; }
    Probe* next() const { return next_; }
    static Probe* first();
    // Every probe, "Group / Name: text" a line, to `path`. For reading from
    // outside the game (app/outside.cpp).
    static bool write_all(const char* path);

private:
    const char* group_;
    const char* name_;
    mutable std::mutex mu_;
    Line text_{};
    Probe* next_ = nullptr;
};

} // namespace gk
