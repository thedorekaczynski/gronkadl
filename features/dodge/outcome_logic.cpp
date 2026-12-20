// features/dodge/outcome_logic.cpp - the pure part of outcome.h.
#include "features/dodge/outcome.h"
#include <cmath>
#include <cstdio>

namespace gk::dodge::outcome {

namespace T = game::threats;

Watch start(const combat::threats::Danger& d, int attacker_index, float clock, float delay, float hold, const char* by,
            const char* what, bool dash) {
    Watch w;
    w.used = true;
    w.dash = dash;
    w.attacker = attacker_index;
    w.token = d.threat ? d.threat->token : 0;
    w.effects = d.threat ? d.threat->effects : 0;
    w.pressed = clock;
    w.lands = clock + d.earliest;
    w.until = clock + (d.latest > d.earliest ? d.latest : d.earliest) + (delay > 0 ? delay : 0) + .3f;
    if (hold > 0 && clock + hold + (delay > 0 ? delay : 0) + .2f > w.until) w.until = clock + hold + (delay > 0 ? delay : 0) + .2f;
    snprintf(w.by, sizeof w.by, "%s", by ? by : "");
    snprintf(w.what, sizeof w.what, "%s", what ? what : "");
    return w;
}

bool damage(Watch& w, int attacker_index, uint32_t ability, int amount, float clock) {
    if (!w.used || clock < w.pressed || clock > w.until || attacker_index != w.attacker) return false;
    // A report names the ability; an unknown projectile's can't be matched.
    if (!w.token || ability != w.token) return false;
    w.damage += amount > 0 ? amount : 0;
    ++w.hits;
    if (w.hit_at < 0) w.hit_at = clock;
    return true;
}

void states(Watch& w, uint16_t effects, const char* first_name, bool cover, bool dashing, float clock) {
    if (!w.used || clock < w.pressed || clock > w.until) return;
    if (dashing && !w.went) {
        w.went = true;
        w.went_at = clock;
    }
    if (cover && w.cover_on < 0) w.cover_on = clock;
    if (!cover && w.cover_on >= 0 && w.cover_off < 0) w.cover_off = clock;
    // A state of its own showing in its landing window: it reached you.
    if ((effects & w.effects) && clock >= w.lands - .15f && clock <= w.until && !w.state[0]) {
        snprintf(w.state, sizeof w.state, "%s", first_name ? first_name : "a disable");
        if (w.hit_at < 0) w.hit_at = clock;
    }
}

void verdict(const Watch& w, char* out, size_t n) {
    if (!out || !n) return;
    size_t at = 0;
    const bool hit = w.hits || w.state[0];
    const bool observed = w.dash ? w.went && w.went_at <= w.lands :
        w.cover_on >= 0 && w.cover_on <= w.lands && (w.cover_off < 0 || w.cover_off > w.lands);
    at += snprintf(out + at, n - at, "%s against %s: %s", w.by, w.what, hit ? "hit" : observed ? "clear" : "unconfirmed");
    if (w.hits && at < n) at += snprintf(out + at, n - at, ", %d damage in %d report%s", w.damage, w.hits, w.hits == 1 ? "" : "s");
    if (w.state[0] && at < n) at += snprintf(out + at, n - at, ", %s", w.state);
    if (hit && w.hit_at >= 0 && at < n)
        at += snprintf(out + at, n - at, " (%+.0f ms from the predicted landing)", (w.hit_at - w.lands) * 1000);
    if (w.went && at < n) at += snprintf(out + at, n - at, "; dashed %.0f ms after the press", (w.went_at - w.pressed) * 1000);
    if (w.cover_on >= 0 && at < n) {
        at += snprintf(out + at, n - at, "; covered %.0f ms after the press", (w.cover_on - w.pressed) * 1000);
        if (w.cover_off >= 0 && at < n) at += snprintf(out + at, n - at, " for %.2f s", w.cover_off - w.cover_on);
    }
    if (!w.went && !(w.cover_on >= 0) && at < n) snprintf(out + at, n - at, "; nothing seen of the press");
}

} // namespace gk::dodge::outcome
