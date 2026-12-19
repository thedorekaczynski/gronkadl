#include "app/worker_pace.h"
#include "tools/tests/test.h"
#include <cmath>

using namespace gk::test;

GK_SIM_TEST(30, "worker: pace from the start and always yield after a stall") {
    gk::app::WorkerPace pace;
    for (int us = 0; us <= 1000; us += 100) {
        const double busy = us * 1e-6;
        check(std::abs(busy + pace.delay(1, busy, true) - .004) < 1e-9, "four millisecond period");
    }
    check(std::abs(pace.delay(2, .0012, true) - .0036) < 1e-9, "leave room as work increases");
    check(pace.delay(3, .050, true) == .004, "no catch-up burst after a stall");
    check(!pace.normal(3.24, true), "heavy work stays below normal");
    pace.delay(3.24, .002, true);
    check(!pace.normal(3.26, true), "a second stall extends recovery");
    check(pace.normal(3.50, true), "normal scheduling returns after recovery");
    check(pace.delay(4, .1, false) == .05 && !pace.normal(4, false), "idle waits at background priority");
    check(pace.normal(4.05, true), "a new session has its own budget");
}
