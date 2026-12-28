// features/dodge/outcome_logic.cpp - the pure part of outcome.h.
#include "features/dodge/outcome.h"
#include "features/combat/sidestep.h"
#include <cmath>
#include <cstdio>

namespace gk::dodge::outcome {

namespace T = game::threats;

Watch start(const combat::threats::Danger& d, int attacker_index, float clock, float delay, float hold, const char* by,
            const char* what, bool dash, float yaw) {
    Watch w;
    w.used = true;
    w.dash = dash;
    w.yaw = yaw;
    w.attacker = attacker_index;
    w.source = d.source;
    w.token = d.threat ? d.threat->token : 0;
    w.effects = d.threat ? d.threat->effects : 0;
    w.pressed = clock;
    w.lands = clock + d.earliest;
    w.until = clock + (d.latest > d.earliest ? d.latest : d.earliest) + (delay > 0 ? delay : 0) + .3f;
    if (hold > 0 && clock + hold + (delay > 0 ? delay : 0) + .2f > w.until) w.until = clock + hold + (delay > 0 ? delay : 0) + .2f;
    snprintf(w.by, sizeof w.by, "%s", dash ? "Dash" : by ? by : "");
    snprintf(w.what, sizeof w.what, "%s", what ? what : "");
    return w;
}

bool damage(Watch& w, int attacker_index, uint32_t ability, int amount, float clock, float absorbed) {
    if (!w.used || !(clock >= w.pressed && clock <= w.until) || attacker_index <= 0 || attacker_index != w.attacker) return false;
    // A report names the ability; an unknown projectile's can't be matched.
    if (!w.token || ability != w.token || amount < 0) return false;
    if (!(absorbed > 0 && std::isfinite(absorbed))) absorbed = 0;
    if (!amount && !absorbed) return false;
    w.damage += amount;
    w.absorbed += absorbed;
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
    // A new disable is useful evidence, but it carries no caster identity.
    if ((effects & w.effects) && clock >= w.lands - .15f && clock <= w.until && !w.state[0]) {
        snprintf(w.state, sizeof w.state, "%s", first_name ? first_name : "a disable");
    }
}

void motion(Watch& w, V3 feet, float clock) {
    // Look at the start of the dash only. Ignore jitter, a later second
    // dash and motion after a hit (which can itself move the player).
    if (!w.used || !w.dash || !w.went || w.way >= 0 || w.hits ||
        !(clock >= w.went_at && clock <= w.went_at + .2f && clock <= w.until) ||
        !std::isfinite(feet.x) || !std::isfinite(feet.y)) return;
    if (!w.have_first) {
        w.first = feet;
        w.have_first = true;
        return;
    }
    const V3 move = feet - w.first;
    if (std::hypot(move.x, move.y) < 32) return;
    w.way = combat::sidestep::travel_way(w.yaw, move);
    if (w.way >= 0) snprintf(w.by, sizeof w.by, "Dash %s", combat::sidestep::way_name(w.way));
}

Result result(const Watch& w) {
    if (w.hits) return Result::Failed;
    if (w.state[0] || !w.token || w.attacker <= 0) return Result::Unconfirmed;
    const bool observed = w.dash ? w.went && w.went_at <= w.lands :
        w.cover_on >= 0 && w.cover_on <= w.lands && (w.cover_off < 0 || w.cover_off > w.lands);
    return observed ? Result::Clear : Result::Unconfirmed;
}

void verdict(const Watch& w, char* out, size_t n) {
    if (!out || !n) return;
    size_t at = 0;
    const auto r = result(w);
    const bool hit = r == Result::Failed;
    at += snprintf(out + at, n - at, "%s against %s: %s", w.by, w.what,
                   hit ? "failed, hit" : r == Result::Clear ? "clear" : "unconfirmed");
    if (w.hits && at < n) at += snprintf(out + at, n - at, ", %d damage in %d report%s", w.damage, w.hits, w.hits == 1 ? "" : "s");
    if (w.absorbed > 0 && at < n) at += snprintf(out + at, n - at, ", %.1f absorbed", w.absorbed);
    if (w.state[0] && at < n) at += snprintf(out + at, n - at, ", %s", w.state);
    if (hit && w.hit_at >= 0 && at < n)
        at += snprintf(out + at, n - at, " (%+.0f ms from the predicted landing)",
                       (w.hit_at - w.lands - w.trip) * 1000);
    if (w.went && at < n) at += snprintf(out + at, n - at, "; dashed %.0f ms after the press", (w.went_at - w.pressed) * 1000);
    if (w.dash && w.went && w.way < 0 && at < n) at += snprintf(out + at, n - at, ", direction unknown");
    if (w.cover_on >= 0 && at < n) {
        at += snprintf(out + at, n - at, "; covered %.0f ms after the press", (w.cover_on - w.pressed) * 1000);
        if (w.cover_off >= 0 && at < n) at += snprintf(out + at, n - at, " for %.2f s", w.cover_off - w.cover_on);
    }
    if (!w.went && !(w.cover_on >= 0) && at < n) snprintf(out + at, n - at, "; nothing seen of the press");
}

} // namespace gk::dodge::outcome
