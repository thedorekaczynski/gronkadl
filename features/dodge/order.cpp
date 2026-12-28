// features/dodge/order.cpp - which defense answers first (order.h).
#include "features/dodge/order.h"
#include "features/dodge/settings.h"
#include <cstdio>

namespace gk::dodge {
namespace {

constexpr const char* kKeys[kDefenses] = {"dash", "counterspell", "hero"};

// Filled before any constructor runs (zero), then by each defense's own
// registration.
Able g_able[kDefenses];

} // namespace

int Order::rank(Defense d) const {
    for (int i = 0; i < kDefenses; ++i)
        if (at[i] == d) return i;
    return kDefenses;
}

Order parse_order(std::string_view s) {
    Order o;
    bool used[kDefenses] = {};
    int n = 0;
    while (!s.empty() && n < kDefenses) {
        const size_t cut = s.find_first_of(", ");
        const std::string_view word = s.substr(0, cut);
        s = cut == std::string_view::npos ? std::string_view{} : s.substr(cut + 1);
        for (int k = 0; k < kDefenses; ++k)
            if (word == kKeys[k] && !used[k]) {
                used[k] = true;
                o.at[n++] = Defense(k);
            }
    }
    for (int k = 0; k < kDefenses && n < kDefenses; ++k)
        if (!used[k]) o.at[n++] = Defense(k);
    return o;
}

void format_order(const Order& o, char* out, size_t n) {
    snprintf(out, n, "%s,%s,%s", kKeys[(int)o.at[0]], kKeys[(int)o.at[1]], kKeys[(int)o.at[2]]);
}

bool above(const Order& o, Defense me, const bool (&able)[kDefenses], Defense* who) {
    const int mine = o.rank(me);
    for (int i = 0; i < mine && i < kDefenses; ++i)
        if (able[(int)o.at[i]]) {
            if (who) *who = o.at[i];
            return true;
        }
    return false;
}

Order order() { return parse_order(defense_order.get()); }

void move(int i, int step) {
    Order o = order();
    const int j = i + step;
    if (i < 0 || i >= kDefenses || j < 0 || j >= kDefenses) return;
    const Defense d = o.at[i];
    o.at[i] = o.at[j];
    o.at[j] = d;
    char s[64];
    format_order(o, s, sizeof s);
    defense_order.set(s);
}

const char* defense_name(Defense d) {
    switch (d) {
    case Defense::Dash: return "Dash";
    case Defense::Counterspell: return "Counterspell";
    case Defense::Hero: return "Hero ability";
    }
    return "";
}

void provide(Defense d, Able able) { g_able[(int)d] = able; }

bool above(Defense me, const combat::threats::Danger& d, double now, Defense* who) {
    const Order o = order();
    bool able[kDefenses] = {};
    // Only the ones ranked above are asked.
    for (int i = 0; i < o.rank(me) && i < kDefenses; ++i) {
        const int k = (int)o.at[i];
        able[k] = g_able[k] && g_able[k](d, now);
    }
    return above(o, me, able, who);
}

} // namespace gk::dodge
