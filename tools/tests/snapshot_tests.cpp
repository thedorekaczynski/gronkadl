// Triple<T>: the world snapshot's handoff between threads.
#include "platform/snapshot.h"
#include "tools/tests/test.h"
#include <windows.h>
#include <atomic>
#include <thread>

using namespace gk;
using namespace gk::test;

GK_TEST(40, "snapshot: newest value, freshness, a stable slot") {
    Triple<int> t;
    bool fresh = true;
    check(t.acquire(&fresh) == 0 && !fresh, "before any publish: a default value, not fresh");

    t.back() = 5;
    t.publish();
    const int& a = t.acquire(&fresh);
    check(a == 5 && fresh, "a published value is acquired, fresh");
    t.acquire(&fresh);
    check(!fresh, "acquiring again without a publish is not fresh");

    t.back() = 6; t.publish();
    t.back() = 7; t.publish();
    check(t.acquire() == 7, "two publishes between acquires: the reader gets the newest");

    // The reader's slot is never written: publish far more than three times.
    const int& held = t.acquire();
    for (int i = 100; i < 120; ++i) { t.back() = i; t.publish(); }
    check(held == 7 && &held == &t.current(), "the writer never touches the slot the reader holds");
    check(t.acquire() == 119, "and the next acquire sees the latest");
}

namespace {
// Big enough that a torn copy would show: every word carries the sequence.
struct Big {
    uint64_t seq = 0;
    uint64_t words[255]{};
};
} // namespace

GK_TEST(41, "snapshot: no tearing between a writer and a reader thread") {
    static Triple<Big> t;
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> written{0};
    std::thread writer([&] {
        for (uint64_t s = 1; !stop; ++s) {
            Big& b = t.back();
            b.seq = s;
            for (uint64_t& w : b.words) w = s * 2654435761ull;
            t.publish();
            written = s;
        }
    });
    uint64_t reads = 0, torn = 0, backwards = 0, distinct = 0, last = 0;
    const ULONGLONG until = GetTickCount64() + 1000;
    while (GetTickCount64() < until) {
        bool fresh = false;
        const Big& b = t.acquire(&fresh);
        ++reads;
        const uint64_t want = b.seq * 2654435761ull;
        for (uint64_t w : b.words)
            if (w != want) { ++torn; break; }
        if (b.seq < last) ++backwards;
        if (fresh && b.seq != last) ++distinct;
        last = b.seq;
    }
    stop = true;
    writer.join();
    check(torn == 0, "no read is ever half old, half new", "%llu torn of %llu reads", (unsigned long long)torn,
          (unsigned long long)reads);
    check(backwards == 0, "values never go back in time", "%llu backwards", (unsigned long long)backwards);
    check(distinct > 1000, "and the two threads really raced", "%llu values handed over, %llu written",
          (unsigned long long)distinct, (unsigned long long)written.load());
}
