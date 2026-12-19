// The log's bounds: a runaway can't fill the disk, repeats fold, files rotate.
#include "core/log.h"
#include "platform/probe.h"
#include "tools/tests/test.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <thread>
#include <vector>

using namespace gk;
using namespace gk::test;

GK_TEST(9, "diagnostics: concurrent readouts keep complete, independent lines") {
    static Probe probe{"Test", "Snapshot"};
    const std::string a(119, 'a'), b(145, 'b');
    probe.set("%s", a.c_str());
    const auto saved = probe.text();
    std::thread writer([&] {
        for (int i = 0; i < 20000; ++i) probe.set("%s", (i & 1 ? a : b).c_str());
    });
    bool intact = true;
    for (int i = 0; i < 20000; ++i) {
        const auto line = probe.text();
        intact &= line.back() == 0 && (!memcmp(line.data(), a.data(), 119) || !memcmp(line.data(), b.data(), 119));
    }
    writer.join();
    probe.clear();
    check(intact, "a reader never sees a partial or unterminated update");
    check(!probe.text()[0] && saved.data() == a, "clear leaves the reader's copy intact");
}

// Four threads logging as fast as they can for 9 s, from three call sites,
// with default limits.
GK_TEST(10, "log: a runaway stays small") {
    log::open(folder().c_str());
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> calls{0};
    std::vector<std::thread> ts;
    for (int t = 0; t < 4; ++t)
        ts.emplace_back([&, t] {
            for (uint64_t i = 0; !stop; ++i) {
                if (i % 3 == 0) GK_WARN("entity %llu has no scene node (thread %d)", (unsigned long long)i, t);
                else if (i % 3 == 1) GK_ERROR("trace failed for bone %llu", (unsigned long long)i);
                else GK_INFO("frame %llu", (unsigned long long)i);
                ++calls;
            }
        });
    // The opening burst passes; what matters is the rate after it.
    Sleep(3000);
    const log::Stats mid = log::stats();
    Sleep(6000);
    stop = true;
    for (auto& t : ts) t.join();
    // Sample both counters after the last producer finished its call.
    const log::Stats s = log::stats();
    log::close();
    const uint64_t bytes = size_of(log_file(0));
    check(bytes < 32 * 1024, "runaway logging stays small", "%llu calls in 9 s -> %llu bytes on disk",
          (unsigned long long)calls.load(), (unsigned long long)bytes);
    check(s.suppressed > calls - 1000, "the rate limits dropped the flood", "%llu dropped, %llu written",
          (unsigned long long)s.suppressed, (unsigned long long)s.lines);
    const std::string text = slurp(log_file(0));
    check(text.find("more like this dropped") != std::string::npos || text.find("dropped by the rate limit") != std::string::npos,
          "drops are reported in the file");
    const double lines_per_s = (double)(s.lines - mid.lines) / 6.0;
    const double avg = s.lines ? (double)bytes / (double)s.lines : 0;
    const double per_day = lines_per_s * avg * 86400.0 / (1024.0 * 1024.0);
    check(per_day < 50, "sustained write rate under a runaway",
          "%.1f lines/s x %.0f B = %.1f MiB/day written (on disk capped at 6 MiB)", lines_per_s, avg, per_day);
}

GK_TEST(11, "log: a repeated line is written once") {
    wipe_logs();
    log::open(folder().c_str());
    for (int i = 0; i < 10000; ++i) GK_WARN("config.json: unknown key \"menu.font\"");
    GK_INFO("done");
    log::Line recent[3];
    uint64_t revision = 0;
    check(log::recent(recent, 3, &revision) == 2 && log::recent(recent, 3, &revision) == -1,
          "an unchanged log does not need another copy");
    check(log::recent(recent, 3) == 2 && !strcmp(recent[1].text, "done"), "the menu folds the same repeats");
    GK_INFO("new message");
    check(log::recent(recent, 3, &revision) == 3 && !strcmp(recent[2].text, "new message"),
          "a new log message invalidates the snapshot");
    log::close();
    const std::string text = slurp(log_file(0));
    check(count(text, "unknown key") == 1, "a repeated line is written once", "%zu copies", count(text, "unknown key"));
    check(text.find("repeated 9999 more times") != std::string::npos, "and its repeats are counted");
}

GK_TEST(13, "log: recent messages survive a flood and drops have a cause") {
    log::Limits lim;
    lim.site_burst = 1;
    lim.burst = 2;
    lim.site_rate = lim.rate = 0;
    check(log::open(folder().c_str(), lim), "open bounded log");
    GK_WARN("[setup] important");
    for (int i = 0; i < 500; ++i) GK_INFO("[values] sampled %d", i);
    log::Line lines[8];
    check(log::recent(lines, 8) == 2 && !strcmp(lines[0].text, "[setup] important"),
          "suppressed samples do not push out a warning");
    auto s = log::stats();
    check(s.site_drops == 499 && !s.global_drops && !strcmp(s.last_source, "values"), "source count and tag");
    GK_INFO("[settings] changed");
    s = log::stats();
    check(s.global_drops == 1 && s.suppressed == 500 && !s.queue_drops && !strcmp(s.last_source, "settings"),
          "overall limit is counted separately");
    check(!strcmp(s.top_source, "values") && s.top_drops == 499, "a final unrelated drop cannot hide the flood");
    log::close();
    check(slurp(log_file(0)).find("Most dropped: [values] 499") != std::string::npos, "session summary names the source");
    log::open(folder().c_str());
    s = log::stats();
    check(!s.suppressed && !s.last_source[0] && !s.top_drops && !s.top_source[0] && log::recent(lines, 8) == 0,
          "new session starts clean");
    log::close();
}

// Tiny files, no rate limits, 6000 distinct lines.
GK_TEST(12, "log: rotation keeps the newest lines") {
    wipe_logs();
    log::Limits lim;
    lim.file_bytes = 16 * 1024;
    lim.files = 3;
    lim.site_burst = lim.burst = 1e9f;
    lim.site_rate = lim.rate = 1e9f;
    log::open(folder().c_str(), lim);
    // Paced a little, as a real burst is: the queue is drained, not dropped.
    for (int i = 0; i < 6000; ++i) {
        GK_INFO("line %05d of the rotation test, padded to a realistic length", i);
        if (i % 500 == 499) Sleep(5);
    }
    log::close();
    uint64_t total = 0, largest = 0;
    for (int i = 0; i < 3; ++i) {
        total += size_of(log_file(i));
        largest = std::max(largest, size_of(log_file(i)));
    }
    check(exists(log_file(0)) && exists(log_file(1)) && exists(log_file(2)) && !exists(log_file(3)),
          "rotation keeps exactly 3 files");
    check(largest <= lim.file_bytes, "no file passes its limit", "largest %llu of %u", (unsigned long long)largest, lim.file_bytes);
    check(total <= 3ull * lim.file_bytes, "the folder stays under files x limit", "%llu bytes", (unsigned long long)total);
    const std::string newest = slurp(log_file(0)) + slurp(log_file(1));
    const std::string all = newest + slurp(log_file(2));
    check(newest.find("line 05999") != std::string::npos && all.find("line 00000") == std::string::npos,
          "the newest lines are kept, the oldest dropped");
}
