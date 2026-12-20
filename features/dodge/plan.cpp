// features/dodge/plan.cpp - the dangers every dodge of a command shares, and
// the ledger of who answered what (dodge.h).
#include "features/dodge/dodge.h"
#include "game/command.h"
#include "game/world.h"
#include "platform/events.h"

namespace gk::dodge {
namespace {

namespace th = combat::threats;

constexpr int kMax = 16;
th::Danger g_d[kMax];
Scan g_scan;
uint32_t g_number = 0;
bool g_have = false;
Ledger g_ledger;

void forget(const char*) {
    g_ledger.clear();
    g_have = false;
}
GK_SUBSCRIBE(ev::session_reset, forget, 0);

} // namespace

Scan dangers(const game::Command& c, const game::World& w) {
    if (g_have && g_number == c.number) return g_scan;
    g_scan = {};
    g_scan.n = th::scan(w, g_d, kMax, &g_scan.casts, c.tick);
    g_scan.d = g_d;
    g_number = c.number;
    g_have = true;
    return g_scan;
}

Ledger& ledger() { return g_ledger; }

} // namespace gk::dodge
