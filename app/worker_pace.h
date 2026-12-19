#pragma once
#include <algorithm>

namespace gk::app {

// Times in seconds. A cheap update can start every 4 ms. Leave at least
// three times the work interval idle, capped at the usual 4 ms pause
// so one slow update doesn't delay the next snapshot by another frame.
struct WorkerPace {
    double background_until = 0;
    double delay(double end, double busy, bool active) {
        if (!active) {
            background_until = 0;
            return .050;
        }
        if (busy >= .001) background_until = end + .250;
        return std::min(.004, std::max(.004 - busy, 3 * busy));
    }
    bool normal(double end, bool active) const {
        return active && end >= background_until;
    }
};

} // namespace gk::app
