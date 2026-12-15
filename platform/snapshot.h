// platform/snapshot.h - handing a whole value from one thread to another
// without a lock and without tearing.
//
// Triple<T> is a triple buffer: one writer, one reader, three slots. The
// writer fills back() and publish()es it; the reader's acquire() returns the
// newest published value, which stays untouched until that reader acquires
// again. Neither side ever waits, and the reader never sees a half-written
// value, because the writer and the reader never hold the same slot.
//
// One reader per Triple. A value that several threads read (the world: the
// render thread and the game's command thread) gets one Triple per reading
// thread, and the writer publishes into each.
#pragma once
#include <atomic>

namespace gk {

template <class T>
class Triple {
public:
    // ---- writer ----
    T& back() { return slots_[back_]; }
    // Makes back() the newest value; back() is then a different slot.
    void publish() { back_ = (int)(middle_.exchange((unsigned)back_ | kFresh, std::memory_order_acq_rel) & kIndex); }

    // ---- reader ----
    // The newest published value (a default T before the first publish).
    // `fresh` says whether it changed since the last acquire.
    const T& acquire(bool* fresh = nullptr) {
        const bool f = (middle_.load(std::memory_order_acquire) & kFresh) != 0;
        if (f) front_ = (int)(middle_.exchange((unsigned)front_, std::memory_order_acq_rel) & kIndex);
        if (fresh) *fresh = f;
        return slots_[front_];
    }
    // The value the last acquire() returned.
    const T& current() const { return slots_[front_]; }

private:
    static constexpr unsigned kIndex = 3, kFresh = 4;
    T slots_[3]{};
    int back_ = 0;                          // the writer's
    int front_ = 1;                         // the reader's
    std::atomic<unsigned> middle_{2};       // the slot between them, | kFresh when it is new
};

} // namespace gk
