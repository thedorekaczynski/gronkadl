// The event bus's fault isolation, and how notices fold.
#include "core/log.h"
#include "platform/event.h"
#include "platform/feature.h"
#include "platform/notice.h"
#include "tools/tests/test.h"
#include <cstring>

using namespace gk;
using namespace gk::test;

// A subscriber that faults is switched off and logged; the ones after it
// still run, this time and every time.
GK_TEST(30, "events: a faulty subscriber is contained") {
    wipe_logs();
    log::open(folder().c_str());
    static int before = 0, after = 0, bad = 0;
    static Event<int> ev{"test"};
    ev.subscribe([](int) { ++before; }, -1, "before");
    ev.subscribe([](int v) { ++bad; if (v == 2) *(volatile int*)nullptr = v; }, 0, "faulty");
    ev.subscribe([](int) { ++after; }, 1, "after");
    ev.emit(1); ev.emit(2); ev.emit(3);
    static Gate<int> gate{"gate"};
    gate.subscribe([](int) -> bool { throw 42; }, 0, "thrower");
    gate.subscribe([](int v) { return v == 7; }, 1, "taker");
    const bool taken = gate.emit(7);
    log::close();
    const std::string text = slurp(log_file(0));
    check(before == 3 && after == 3, "subscribers around a faulty one keep running", "before %d, after %d", before, after);
    check(bad == 2 && ev.subscribers()[1].failed, "the faulty one is switched off after its fault", "ran %d times", bad);
    check(text.find("faulty in test: exception 0xC0000005") != std::string::npos, "and the fault is logged by name");
    check(taken && gate.subscribers()[0].failed, "a C++ exception in a gate subscriber is contained too");

    notice::Item items[8];
    const int n = notice::recent(items, 8);
    int faults = 0;
    for (int i = 0; i < n; ++i)
        if (items[i].kind == notice::Kind::Bad && strstr(items[i].text, "hit an error and was switched off"))
            faults += items[i].count;   // the two here read the same, so they share one card
    check(faults == 2, "each fault is told on screen", "%d of them", faults);
}

// A repeat folds into the newest notice; anything else is its own.
// A fault in a feature's file marks the feature Failed; its other, healthy
// subscribers can't paint over that, and switching the faulty one back on
// recovers it.
GK_TEST(32, "events: a fault marks its feature failed until it is switched back on") {
    static Feature probe_feature{"zz_probe", "Probe feature"};
    static Event<int> ev{"test-feature"};
    const char* where = "C:\\src\\gronkadl\\features\\zz_probe\\draw.cpp";
    ev.subscribe([](int v) { if (v == 2) *(volatile int*)nullptr = v; }, 0, "draw", where);
    ev.subscribe([](int) { probe_feature.set(Health::Ok); }, 1, "units", where);
    ev.emit(1);
    const Health first = probe_feature.health;
    ev.emit(2);
    const Health faulted = probe_feature.health;
    ev.emit(3);   // "units" still runs and sets Ok: Failed must hold
    const Health held = probe_feature.health;
    ev.reset_failed();
    const Health recovered = probe_feature.health;
    ev.emit(4);
    const Health after = probe_feature.health;
    check(first == Health::Ok, "a healthy feature reports Ok");
    check(faulted == Health::Failed, "a fault in its folder marks it Failed", "%d", (int)faulted);
    check(held == Health::Failed, "its healthy subscribers can't paint over Failed", "%d", (int)held);
    check(recovered == Health::Off && after == Health::Ok, "switching it back on recovers it",
          "%d then %d", (int)recovered, (int)after);
}

GK_TEST(31, "notices: repeats fold") {
    for (int i = 0; i < 5; ++i) notice::post(notice::Kind::Good, "Config saved");
    notice::post(notice::Kind::Info, "Loaded profile %s", "ranked");
    notice::post(notice::Kind::Good, "Config saved");
    notice::Item items[8];
    const int n = notice::recent(items, 8);
    const notice::Item& a = items[n - 3];
    const notice::Item& b = items[n - 2];
    const notice::Item& c = items[n - 1];
    check(!strcmp(a.text, "Config saved") && a.count == 5 && a.rev == 4, "five saves in a row show once, as x5",
          "count %d", a.count);
    check(!strcmp(b.text, "Loaded profile ranked") && c.count == 1, "a save after something else is a new card");
}
