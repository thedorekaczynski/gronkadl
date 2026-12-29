#include "core/log.h"
#include "core/build.h"
#include "core/clock.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

namespace gk::log {
namespace {

// ---- the ring (memory only) --------------------------------------------------------------
constexpr int kRing = 256;
SRWLOCK g_lock = SRWLOCK_INIT;    // guards everything below except where noted
Line g_ring[kRing];
int g_head = 0, g_count = 0;
uint64_t g_revision = 1;
bool g_diag = false;

// ---- the file ------------------------------------------------------------------------------
Limits g_lim;
std::wstring g_base;                                  // ...\gronkadl.log
char g_path[MAX_PATH * 3] = "";
std::atomic<HANDLE> g_file{INVALID_HANDLE_VALUE};     // FILE_APPEND_DATA: every write appends whole
uint64_t g_file_size = 0;                             // writer thread (and open) only
HANDLE g_wake = nullptr, g_thread = nullptr;
std::atomic<bool> g_stop{false};
std::string g_pending;                                // formatted lines for the writer
constexpr size_t kPendingCap = 256 * 1024;            // past this, lines are dropped: never block a caller
constexpr size_t kWakeAt = 64 * 1024;                 // past this, the writer drains now, not at its tick

// ---- the limits ------------------------------------------------------------------------------
struct Bucket { float tokens = 0; double last = -1; };
struct Site { const char* fmt; Bucket b; uint32_t dropped; };
constexpr int kSites = 256;
Site g_sites[kSites];
Bucket g_global;
uint64_t g_global_dropped = 0;     // since the last line that got through
char g_last[512] = "";
Level g_last_level = Level::Info;
uint32_t g_repeats = 0;
double g_repeat_since = 0;
uint64_t g_lines = 0, g_suppressed = 0, g_collapsed = 0;
uint64_t g_site_drops = 0, g_global_drops = 0, g_queue_drops = 0;
char g_last_source[48]{};
struct Source { char tag[48]; uint64_t drops; };
Source g_sources[64]{};
Source* g_top = nullptr;
std::atomic<uint64_t> g_bytes{0};

const char* tag(Level l) {
    switch (l) {
    case Level::Debug: return "debug";
    case Level::Info: return "info ";
    case Level::Warn: return "warn ";
    default: return "ERROR";
    }
}

bool take(Bucket& b, float rate, float burst, double t) {
    if (b.last < 0) { b.tokens = burst; b.last = t; }
    t = std::max(t, b.last);  // concurrent callers can acquire the lock out of timestamp order
    b.tokens = std::min(burst, b.tokens + (float)(t - b.last) * rate);
    b.last = t;
    if (b.tokens < 1) return false;
    b.tokens -= 1;
    return true;
}

// The call site, by its format string's address. A full table means no
// per-site limit for newcomers; the global one still holds.
Site* site_for(const char* fmt) {
    const size_t h = (size_t)(((uintptr_t)fmt * 0x9E3779B97F4A7C15ull) >> 56);
    for (int i = 0; i < kSites; ++i) {
        Site& s = g_sites[(h + i) & (kSites - 1)];
        if (s.fmt == fmt) return &s;
        if (!s.fmt) { s = {fmt, {}, 0}; return &s; }
    }
    return nullptr;
}

bool append(Level level, const char* text) {
    if (g_pending.size() > kPendingCap) { ++g_suppressed; ++g_queue_drops; return false; }
    SYSTEMTIME st; GetLocalTime(&st);
    char head[32];
    snprintf(head, sizeof head, "%02d:%02d:%02d.%03d %s ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, tag(level));
    g_pending += head;
    g_pending += text;
    g_pending += '\n';
    ++g_lines;
    return true;
}

void flush_repeats() {
    if (!g_repeats) return;
    char b[80];
    snprintf(b, sizeof b, "(previous line repeated %u more time%s)", g_repeats, g_repeats == 1 ? "" : "s");
    append(g_last_level, b);
    g_repeats = 0;
}

// One line on its way to the file: collapsed, limited, or queued.
bool to_file(Level level, const char* fmt, const char* text, double t) {
    if (level == g_last_level && !strcmp(text, g_last)) {
        if (!g_repeats++) g_repeat_since = t;
        ++g_collapsed;
        return false;
    }
    Site* s = site_for(fmt);
    const bool limited = s && !take(s->b, g_lim.site_rate, g_lim.site_burst, t);
    if (limited || !take(g_global, g_lim.rate, g_lim.burst, t)) {
        if (limited) { ++s->dropped; ++g_site_drops; }
        else { ++g_global_dropped; ++g_global_drops; }
        ++g_suppressed;
        const char* end = text[0] == '[' ? strchr(text, ']') : nullptr;
        if (end && end > text + 1 && end - text <= (ptrdiff_t)sizeof g_last_source)
            snprintf(g_last_source, sizeof g_last_source, "%.*s", (int)(end - text - 1), text + 1);
        else
            strcpy_s(g_last_source, "Untagged");
        for (Source& source : g_sources) {
            if (!source.drops) strcpy_s(source.tag, g_last_source);
            if (strcmp(source.tag, g_last_source)) continue;
            ++source.drops;
            if (!g_top || source.drops > g_top->drops) g_top = &source;
            break;
        }
        return false;
    }
    flush_repeats();
    // What was dropped since rides on this line, so a flood costs no extra lines.
    char line[640];
    int n = snprintf(line, sizeof line, "%s", text);
    if (s && s->dropped && n > 0 && n < (int)sizeof line)
        n += snprintf(line + n, sizeof line - n, "  [+%u more like this dropped]", s->dropped);
    if (g_global_dropped && n > 0 && n < (int)sizeof line)
        snprintf(line + n, sizeof line - n, "  [+%llu lines dropped by the rate limit]", (unsigned long long)g_global_dropped);
    if (!append(level, line)) return false;
    if (s) s->dropped = 0;
    g_global_dropped = 0;
    strncpy(g_last, text, sizeof g_last - 1);
    g_last[sizeof g_last - 1] = 0;
    g_last_level = level;
    return true;
}

std::wstring numbered(int i) {
    if (i == 0) return g_base;
    std::wstring s = g_base.substr(0, g_base.size() - 4);   // drop ".log"
    return s + L"." + std::to_wstring(i) + L".log";
}

HANDLE open_append(const std::wstring& path) {
    return CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                       OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

// gronkadl.log becomes .1, .1 becomes .2, ...; the oldest is replaced.
void rotate() {
    const HANDLE old = g_file.exchange(INVALID_HANDLE_VALUE);
    if (old != INVALID_HANDLE_VALUE) CloseHandle(old);
    for (int i = g_lim.files - 1; i >= 1; --i)
        MoveFileExW(numbered(i - 1).c_str(), numbered(i).c_str(), MOVEFILE_REPLACE_EXISTING);
    if (g_lim.files <= 1) DeleteFileW(g_base.c_str());
    g_file = open_append(g_base);
    g_file_size = 0;
}

// Writes whole lines, never letting a file pass its size limit.
void put(const char* p, size_t n) {
    while (n) {
        if (g_file_size >= g_lim.file_bytes) rotate();
        const size_t room = (size_t)(g_lim.file_bytes - g_file_size);
        size_t chunk = n;
        if (chunk > room) {
            chunk = room;
            while (chunk && p[chunk - 1] != '\n') --chunk;   // cut at a line end
            if (!chunk) {
                if (g_file_size) { rotate(); continue; }      // start the line in a fresh file
                chunk = room;                                 // one line longer than a file: split it
            }
        }
        DWORD wrote = 0;
        const HANDLE h = g_file.load();
        if (h == INVALID_HANDLE_VALUE || !WriteFile(h, p, (DWORD)chunk, &wrote, nullptr)) return;
        g_file_size += wrote;
        g_bytes += wrote;
        p += chunk; n -= chunk;
    }
}

DWORD WINAPI writer(void*) {
    std::string batch;
    for (;;) {
        WaitForSingleObject(g_wake, 1000);
        const bool stop = g_stop.load();
        AcquireSRWLockExclusive(&g_lock);
        // A run of repeats that has gone quiet is reported, not held forever.
        if (g_repeats && (stop || now() - g_repeat_since > 5)) flush_repeats();
        batch.swap(g_pending);
        ReleaseSRWLockExclusive(&g_lock);
        if (!batch.empty()) { put(batch.data(), batch.size()); batch.clear(); }
        if (stop) return 0;
    }
}

bool make_dirs(const std::wstring& dir) {
    for (size_t i = 3; i <= dir.size(); ++i) {
        if (i < dir.size() && dir[i] != L'\\' && dir[i] != L'/') continue;
        const std::wstring part = dir.substr(0, i);
        if (!CreateDirectoryW(part.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
    }
    return true;
}

} // namespace

void set_diagnostics(bool on) { g_diag = on; }
bool diagnostics() { return g_diag; }
const char* path() { return g_path; }

bool open(const char* folder, Limits limits) {
    close();
    const int n = MultiByteToWideChar(CP_UTF8, 0, folder, -1, nullptr, 0);
    std::wstring dir(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, folder, -1, dir.data(), n);
    while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
    if (dir.empty() || !make_dirs(dir)) return false;

    AcquireSRWLockExclusive(&g_lock);
    g_lim = limits;
    g_lim.files = std::max(1, g_lim.files);
    g_lim.file_bytes = std::max<uint32_t>(g_lim.file_bytes, 4096);
    g_base = dir + L"\\gronkadl.log";
    const HANDLE h = open_append(g_base);
    if (h == INVALID_HANDLE_VALUE) { ReleaseSRWLockExclusive(&g_lock); return false; }
    LARGE_INTEGER size{};
    GetFileSizeEx(h, &size);
    g_file = h;
    g_file_size = (uint64_t)size.QuadPart;
    if (g_file_size >= g_lim.file_bytes) rotate();
    WideCharToMultiByte(CP_UTF8, 0, g_base.c_str(), -1, g_path, sizeof g_path, nullptr, nullptr);
    for (Site& s : g_sites) s = {};
    g_global = {};
    g_global_dropped = 0; g_last[0] = 0; g_repeats = 0;
    g_lines = g_suppressed = g_collapsed = 0; g_bytes = 0;
    g_site_drops = g_global_drops = g_queue_drops = 0;
    g_last_source[0] = 0;
    for (auto& source : g_sources) source = {};
    g_top = nullptr;
    g_head = g_count = 0;
    ++g_revision;
    SYSTEMTIME st; GetLocalTime(&st);
    char head[192];
    snprintf(head, sizeof head, "==== session %04d-%02d-%02d %02d:%02d:%02d, pid %lu, build %s ====", st.wYear, st.wMonth,
             st.wDay, st.wHour, st.wMinute, st.wSecond, GetCurrentProcessId(), build::describe());
    g_pending += '\n';
    append(Level::Info, head);
    ReleaseSRWLockExclusive(&g_lock);

    g_stop = false;
    g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_thread = CreateThread(nullptr, 0, writer, nullptr, 0, nullptr);
    return g_thread != nullptr;
}

void close() {
    if (!g_thread) return;
    AcquireSRWLockExclusive(&g_lock);
    flush_repeats();
    char tail[192];
    if (g_top) {
        snprintf(tail, sizeof tail, "Rate limits: %llu per source, %llu overall. Most dropped: [%s] %llu",
                 g_site_drops, g_global_drops, g_top->tag, g_top->drops);
        append(Level::Info, tail);
    }
    snprintf(tail, sizeof tail, "==== session end: %llu lines, %llu dropped, %llu repeats collapsed ====",
             (unsigned long long)g_lines, (unsigned long long)g_suppressed, (unsigned long long)g_collapsed);
    append(Level::Info, tail);
    ReleaseSRWLockExclusive(&g_lock);
    g_stop = true;
    SetEvent(g_wake);
    WaitForSingleObject(g_thread, 5000);
    CloseHandle(g_thread); g_thread = nullptr;
    CloseHandle(g_wake); g_wake = nullptr;
    const HANDLE h = g_file.exchange(INVALID_HANDLE_VALUE);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    g_path[0] = 0;
}

void vwrite(Level level, const char* fmt, va_list va) {
    char text[512];
    vsnprintf(text, sizeof text, fmt, va);
    size_t n = strlen(text);
    while (n && (text[n - 1] == '\n' || text[n - 1] == '\r')) text[--n] = 0;
    for (size_t i = 0; i < n; ++i) if (text[i] == '\n' || text[i] == '\r') text[i] = ' ';   // one line per entry
    const double t = now();
    bool wake = false;
    AcquireSRWLockExclusive(&g_lock);
    if (g_diag) printf("[%s] %s\n", tag(level), text);
    if (!g_thread || ((level >= Level::Info || g_diag) && to_file(level, fmt, text, t))) {
        Line& line = g_ring[g_head];
        line.level = level; line.time = t;
        const size_t keep = std::min(n, sizeof line.text - 1);
        memcpy(line.text, text, keep); line.text[keep] = 0;
        ++g_revision;
        g_head = (g_head + 1) % kRing;
        if (g_count < kRing) ++g_count;
        wake = g_thread && (level == Level::Error || g_pending.size() > kWakeAt);
    }
    ReleaseSRWLockExclusive(&g_lock);
    if (wake) SetEvent(g_wake);
}

void write(Level level, const char* fmt, ...) {
    va_list va; va_start(va, fmt); vwrite(level, fmt, va); va_end(va);
}

void write_raw(const char* text, size_t n) {
    const HANDLE h = g_file.load();
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wrote = 0;
    // The queued lines lead up to this one. If this thread holds the lock
    // (a fault inside the logger), they are skipped rather than deadlocking.
    if (TryAcquireSRWLockExclusive(&g_lock)) {
        if (!g_pending.empty()) WriteFile(h, g_pending.data(), (DWORD)g_pending.size(), &wrote, nullptr);
        g_pending.clear();
        ReleaseSRWLockExclusive(&g_lock);
    }
    WriteFile(h, text, (DWORD)n, &wrote, nullptr);
    FlushFileBuffers(h);
}

int recent(Line* out, int cap, uint64_t* revision) {
    AcquireSRWLockShared(&g_lock);
    if (revision && *revision == g_revision) {
        ReleaseSRWLockShared(&g_lock);
        return -1;
    }
    if (revision) *revision = g_revision;
    const int n = std::min(g_count, cap);
    const int start = (g_head - n + kRing) % kRing;
    for (int i = 0; i < n; ++i) out[i] = g_ring[(start + i) % kRing];
    ReleaseSRWLockShared(&g_lock);
    return n;
}

Stats stats() {
    AcquireSRWLockShared(&g_lock);
    Stats s{g_lines, g_bytes.load(), g_pending.size(), g_suppressed, g_collapsed, g_site_drops, g_global_drops,
            g_queue_drops, {}};
    strcpy_s(s.last_source, g_last_source);
    if (g_top) {
        strcpy_s(s.top_source, g_top->tag);
        s.top_drops = g_top->drops;
    }
    ReleaseSRWLockShared(&g_lock);
    return s;
}

} // namespace gk::log
