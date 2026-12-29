// core/log.h - one log for the whole program, bounded on disk.
//
// The Developer page shows recent messages. While the file is open, it
// shares the file's rate limits and repeat folding. A background thread
// does the writing, so no game thread ever waits on the disk.
//
// The limits, so a bug that logs every frame can't fill a disk:
//  - the file rotates at Limits::file_bytes and Limits::files are kept
//    (gronkadl.log, gronkadl.1.log, ...): at most 6 MiB with the defaults;
//  - each call site (its format string) gets a burst of site_burst lines,
//    then site_rate per second: what stops one runaway line;
//  - the whole log gets a burst of `burst` lines, then `rate` per second: a
//    backstop for many sites at once, high enough that a busy fight's
//    ordinary lines all get through;
//  - a line identical to the one before it is counted, not written again,
//    and shows up as "(previous line repeated N more times)".
// Dropped lines are counted and reported in one line when logging resumes.
// Debug lines reach the file only with diagnostics on.
//
// The app opens the log first thing (config folder + "\logs") and closes it
// on its own unload path, never from DllMain: close() joins a thread.
#pragma once
#include <cstdarg>
#include <cstddef>
#include <cstdint>

namespace gk::log {

enum class Level { Debug, Info, Warn, Error };

void write(Level level, const char* fmt, ...);
void vwrite(Level level, const char* fmt, va_list va);

struct Limits {
    uint32_t file_bytes = 2u << 20;   // per file
    int files = 3;                    // the current one and the older ones kept
    float site_burst = 40, site_rate = 2;
    float burst = 400, rate = 20;
};
// Starts writing to <folder>\gronkadl.log (the folder is created). Appends to
// what an earlier session left, behind a session header. False if the file
// can't be opened; the ring keeps working either way.
bool open(const char* folder, Limits limits = {});
// Writes what is queued, a session footer, and stops the writer thread.
void close();
// The file being written, UTF-8; "" when not open.
const char* path();

// Diagnostics: mirror every line to the console, and Debug to the file too.
void set_diagnostics(bool on);
bool diagnostics();

// For the crash handler: writes the lines still queued, then `text`, straight
// to the file on the calling thread. No allocation, no blocking lock, no limits.
void write_raw(const char* text, size_t n);

// The most recent lines, oldest first, copied into `out`; returns how many.
struct Line { Level level; double time; char text[200]; };
// A caller reusing the same buffer and cap can pass a revision (initially
// zero). Returns -1 without copying if that snapshot is still current.
int recent(Line* out, int cap, uint64_t* revision = nullptr);

struct Stats {
    uint64_t lines;        // taken into the queue for the file (counted before the writer writes them)
    uint64_t bytes;        // written to the file this session
    uint64_t pending;      // bytes queued that the writer hasn't taken yet
    uint64_t suppressed;   // rate limits and full queue combined
    uint64_t collapsed;    // repeats counted instead of written
    uint64_t site_drops;
    uint64_t global_drops;
    uint64_t queue_drops;
    char last_source[48];  // short bracketed tag, never the entire message
    char top_source[48];
    uint64_t top_drops;
};
Stats stats();

} // namespace gk::log

#define GK_DEBUG(...) ::gk::log::write(::gk::log::Level::Debug, __VA_ARGS__)
#define GK_INFO(...)  ::gk::log::write(::gk::log::Level::Info, __VA_ARGS__)
#define GK_WARN(...)  ::gk::log::write(::gk::log::Level::Warn, __VA_ARGS__)
#define GK_ERROR(...) ::gk::log::write(::gk::log::Level::Error, __VA_ARGS__)
