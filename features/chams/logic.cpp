#include "features/chams/logic.h"

namespace gk::chams {

bool choose(const Wants& w, const Seen& s, game::outline::Look& look) {
    if (!s.found || !s.alive || s.dormant) return false;
    if (s.enemy ? !w.enemies : !w.teammates) return false;
    look.mode = game::outline::Through;
    look.rgba = game::outline::pack(s.enemy ? w.enemy : w.team);
    look.fill = w.to_health ? -1.f : 1.f;
    return true;
}

} // namespace gk::chams
