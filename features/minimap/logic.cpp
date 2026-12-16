#include "features/minimap/logic.h"
#include <cmath>

namespace gk::minimap {

uint8_t health_byte(int health, int max_health) {
    if (health <= 0) return 0;
    if (max_health <= 0 || health >= max_health) return 255;
    const int v = (int)std::ceil(255.0 * health / max_health);
    return (uint8_t)(v < 1 ? 1 : v > 255 ? 255 : v);
}

Edit decide(bool visible, uint8_t row_health, const Seen& s) {
    Edit e;
    if (!s.found) return e;
    const bool fresh = !s.dormant;
    const bool dead = s.living == 0 || (s.living < 0 && fresh && !s.alive);
    if (dead) {
        if (row_health > 0) { e.set_health = true; e.health = 0; }
        return e;
    }
    // Alive, and where it is now is known: only while networked.
    if (!fresh || !(s.living == 1 || s.alive)) return e;
    e.show = !visible;
    if (s.placed) { e.move = true; e.x = s.x; e.y = s.y; }
    if (row_health == 0) {
        e.set_health = true;
        e.health = health_byte(s.health, s.max_health);
        if (!e.health) e.health = 1;   // alive by its data: never drawn dead
    }
    return e;
}

} // namespace gk::minimap
