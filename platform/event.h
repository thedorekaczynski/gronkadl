// platform/event.h - the event bus.
//
// A feature does not get called from a fixed list in main(); it subscribes to
// the events it cares about, from its own file:
//
//   static void tick(const ev::Tick& t) { ... }
//   GK_SUBSCRIBE(ev::tick, tick, ev::order::combat);
//
// Subscribers run in `order` (low first, ties in registration order). Each
// one's last and peak run time is kept, for the Developer page.
//
// Every call is guarded. A subscriber that faults (an access violation, a
// divide by zero, an escaped C++ exception) is switched off and logged; the
// rest keep running and the game does not crash. core/crash has already
// written the fault's stack to the log by then. Breakpoints and other
// non-error exceptions pass through, so a debugger still works.
// reset_failed() switches the failed ones back on (the Developer page).
//
// Subscriptions are made during static initialisation or startup, before the
// event first fires; emit() may then run on any thread without a lock.
#pragma once
#include "core/clock.h"
#include <excpt.h>
#include <span>

namespace gk {

namespace detail {
// The SEH filter for a guarded call: handles error-severity exceptions (the
// ones that would crash the process), passes the rest on. Stores the code.
int guard_filter(unsigned long code, unsigned long* out);
// Logs a subscriber that faulted and was switched off, and tells the player
// which feature it belongs to (from `where`, the subscribing source file).
void report_fault(const char* event, const char* subscriber, const char* where, unsigned long code);
// A failed subscriber was switched back on: its feature (if it has one) recovers.
void report_recovered(const char* where);
template <class S>
void reset_failed(S* subs, int n) {
    for (int i = 0; i < n; ++i)
        if (subs[i].failed) {
            subs[i].failed = false;
            report_recovered(subs[i].where);
        }
}
} // namespace detail

template <class... A>
class Event {
public:
    using Fn = void (*)(A...);
    struct Sub {
        Fn fn; int order; const char* name; const char* where;
        float last_ms, peak_ms; bool failed; unsigned long fault;
    };

    constexpr Event(const char* name) : name_(name) {}

    void subscribe(Fn fn, int order = 0, const char* name = "", const char* where = "") {
        if (n_ == kMax) return;
        int at = n_;
        while (at > 0 && subs_[at - 1].order > order) { subs_[at] = subs_[at - 1]; --at; }
        subs_[at] = {fn, order, name, where, 0, 0, false, 0};
        ++n_;
    }
    void emit(A... a) {
        for (int i = 0; i < n_; ++i) {
            Sub& s = subs_[i];
            if (s.failed) continue;
            const double t0 = now();
            if (!call(&s.fault, s.fn, a...)) {
                s.failed = true;
                detail::report_fault(name_, s.name, s.where, s.fault);
            }
            const float ms = (float)((now() - t0) * 1000.0);
            s.last_ms = ms;
            if (ms > s.peak_ms) s.peak_ms = ms;
        }
    }
    void reset_failed() { detail::reset_failed(subs_, n_); }
    std::span<const Sub> subscribers() const { return {subs_, (size_t)n_}; }
    const char* name() const { return name_; }

private:
    // Arguments are references and scalars: nothing here needs unwinding,
    // which is what lets __try live in this function.
    static bool call(unsigned long* code, Fn fn, A... a) {
        __try { fn(a...); return true; }
        __except (detail::guard_filter(GetExceptionCode(), code)) { return false; }
    }
    static constexpr int kMax = 64;
    Sub subs_[kMax]{};
    int n_ = 0;
    const char* name_;
};

// An event a subscriber can consume: emit() stops at the first subscriber that
// returns true and reports it. Input uses this, so a key the menu takes never
// reaches a feature bind. Guarded like Event; a faulting subscriber consumes
// nothing.
template <class... A>
class Gate {
public:
    using Fn = bool (*)(A...);
    struct Sub { Fn fn; int order; const char* name; const char* where; bool failed; unsigned long fault; };
    constexpr Gate(const char* name) : name_(name) {}
    void subscribe(Fn fn, int order = 0, const char* name = "", const char* where = "") {
        if (n_ == kMax) return;
        int at = n_;
        while (at > 0 && subs_[at - 1].order > order) { subs_[at] = subs_[at - 1]; --at; }
        subs_[at] = {fn, order, name, where, false, 0};
        ++n_;
    }
    bool emit(A... a) {
        for (int i = 0; i < n_; ++i) {
            Sub& s = subs_[i];
            if (s.failed) continue;
            bool taken = false;
            if (!call(&s.fault, &taken, s.fn, a...)) {
                s.failed = true;
                detail::report_fault(name_, s.name, s.where, s.fault);
                continue;
            }
            if (taken) return true;
        }
        return false;
    }
    void reset_failed() { detail::reset_failed(subs_, n_); }
    std::span<const Sub> subscribers() const { return {subs_, (size_t)n_}; }
    const char* name() const { return name_; }

private:
    static bool call(unsigned long* code, bool* taken, Fn fn, A... a) {
        __try { *taken = fn(a...); return true; }
        __except (detail::guard_filter(GetExceptionCode(), code)) { return false; }
    }
    static constexpr int kMax = 32;
    Sub subs_[kMax]{};
    int n_ = 0;
    const char* name_;
};

// Subscribes at static initialisation. The bus objects are constant-initialised,
// so they exist before any of these run.
struct Subscription {
    template <class E, class F>
    Subscription(E& event, F fn, int order, const char* name, const char* where) { event.subscribe(fn, order, name, where); }
};

} // namespace gk

#define GK_CAT2(a, b) a##b
#define GK_CAT(a, b) GK_CAT2(a, b)
#define GK_SUBSCRIBE(event, fn, order) \
    static const ::gk::Subscription GK_CAT(gk_sub_, __LINE__){event, fn, order, #fn, __FILE__}
