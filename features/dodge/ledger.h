#pragma once
// features/dodge/ledger - which dodge answered which danger, so one hit never
// spends two of them. Keyed by attacker, ability and source where known,
// so distinct shots from the same cast stay separate until they can no
// longer land. An answer that didn't happen (a dash press that started no
// dash) is taken back, and the danger is anyone's again. Pure.
#include "features/combat/threats.h"
#include <cstdint>

namespace gk::dodge {

// Who answered: the dash, or guard i (settings.h kGuardSets order).
constexpr int kByDash = -1;
constexpr int kBySpell = -2;

class Ledger {
public:
    // `by` answered `d` at `now`: it holds until `d` can no longer land.
    void answer(const combat::threats::Danger& d, int by, double now, double margin = .3) {
        Entry* slot = nullptr;
        for (Entry& e : e_)   // the same danger's, still held
            if (!slot && e.until > now && same(e, d)) slot = &e;
        for (Entry& e : e_)   // else a free one
            if (!slot && e.until <= now) slot = &e;
        if (!slot) {          // else the one ending soonest
            slot = &e_[0];
            for (Entry& e : e_) if (e.until < slot->until) slot = &e;
        }
        const double until = now + (d.latest > 0 ? d.latest : 0) + margin;
        // Several lines of one danger: it holds until the last can land.
        const bool again = slot->until > now && slot->by == by && same(*slot, d);
        *slot = {d.attacker, d.source, d.threat, by, now, again && slot->until > until ? slot->until : until};
    }
    // Whether `by` itself answered `d` and that still holds at `now`.
    bool held(const combat::threats::Danger& d, int by, double now) const {
        for (const Entry& e : e_)
            if (e.until > now && same(e, d) && e.by == by) return true;
        return false;
    }
    // Whether someone other than `by` answered `d` and it still holds at
    // `now`; `who` gets who.
    bool taken(const combat::threats::Danger& d, int by, double now, int* who = nullptr) const {
        for (const Entry& e : e_)
            if (e.until > now && same(e, d) && e.by != by) {
                if (who) *who = e.by;
                return true;
            }
        return false;
    }
    // `by`'s answers made at or after `since` didn't happen.
    void take_back(int by, double since) {
        for (Entry& e : e_)
            if (e.by == by && e.at >= since) e = {};
    }
    void clear() { for (Entry& e : e_) e = {}; }

private:
    struct Entry {
        uint32_t attacker = 0;
        uint32_t source = 0;
        const game::threats::Threat* threat = nullptr;
        int by = 0;
        double at = 0, until = 0;
    };
    static bool same(const Entry& e, const combat::threats::Danger& d) {
        return e.threat && e.attacker == d.attacker && e.threat == d.threat &&
               (!e.source || !d.source || e.source == d.source);
    }
    Entry e_[16];
};

} // namespace gk::dodge
