// core/thread.h - a worker thread held in static storage.
//
// When the game quits with the DLL loaded, Windows ends every other thread
// first and then runs this module's static destructors. A std::thread that
// is still joinable there calls std::terminate, which aborts the exiting
// game with a fast-fail report. StaticThread lets go of a thread nobody
// joined instead. A normal unload still stops and joins each one first.
#pragma once
#include <thread>
#include <utility>

namespace gk {

class StaticThread {
public:
    StaticThread() = default;
    StaticThread(const StaticThread&) = delete;
    StaticThread& operator=(const StaticThread&) = delete;
    ~StaticThread() {
        if (t_.joinable()) t_.detach();
    }

    // Only when not joinable: assigning over a running thread terminates.
    template <class F> void start(F&& f) { t_ = std::thread(std::forward<F>(f)); }
    bool joinable() const { return t_.joinable(); }
    void join() { t_.join(); }

private:
    std::thread t_;
};

} // namespace gk
