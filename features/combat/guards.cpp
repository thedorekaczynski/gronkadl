#include "features/combat/guards.h"
#include <cmath>
#include <cstring>

namespace gk::combat::guards {
namespace {

namespace G = counter::Grant;
constexpr float kTick = 1 / 64.f;

bool stone_cover(Read, void*, counter::Cover& out) {
    out = {2 * kTick, 1.8f, G::Invulnerable};
    return true;
}

// Only the protective phase counts. Leave one tick at either edge.
bool timed(Read read, void* ctx, counter::Cover& out, const char* property, float delay, uint8_t grants) {
    float duration = 0;
    if (!read(ctx, property, duration) || !(duration > 2 * kTick && duration < 9000)) return false;
    out = {delay + kTick, duration - 2 * kTick, grants};
    return true;
}

bool shadow_cover(Read read, void* ctx, counter::Cover& out) {
    return timed(read, ctx, out, "AbilityChannelTime", 0, G::Invulnerable | G::Unstoppable);
}

bool channel_cover(Read read, void* ctx, counter::Cover& out) {
    return timed(read, ctx, out, "AbilityChannelTime", 0, G::Invulnerable);
}

bool satchel_cover(Read read, void* ctx, counter::Cover& out) {
    float delay = 0;
    return read(ctx, "AbilityCastDelay", delay) && delay >= 0 && std::isfinite(delay) &&
           timed(read, ctx, out, "AbilityChannelTime", delay, G::Invulnerable);
}

bool teleport_cover(Read read, void* ctx, counter::Cover& out) {
    return timed(read, ctx, out, "AbilityDuration", 0, G::Invulnerable);
}

bool void_cover(Read read, void* ctx, counter::Cover& out) {
    return timed(read, ctx, out, "AbilityDuration", 0, G::Invulnerable | G::Unstoppable | G::OutOfGame);
}

bool devil_cover(Read read, void* ctx, counter::Cover& out) {
    float delay = 0, range = 0, speed = 0;
    if (!read(ctx, "AbilityCastDelay", delay) || !read(ctx, "AbilityCastRange", range) ||
        !read(ctx, "TornadoSpeed", speed))
        return false;
    out = travel(delay, range, speed, G::Invulnerable | G::Unstoppable);
    return out.lasts > 0;
}

const Guard kGuards[] = {
    {"citadel_ability_tengu_stone_form", "Stone Form", "Ivy", G::Invulnerable, nullptr, stone_cover},
    {"mirage_tornado", "Dust Devil", "Mirage", G::Invulnerable | G::Unstoppable, "carries you 20 m the way you face",
     devil_cover},
    {"citadel_ability_infinity_slash", "Shadow Transformation", "Yamato", G::Invulnerable | G::Unstoppable,
     nullptr, shadow_cover},
    {"ability_nano_shadow_pulse", "Return to Shadows", "Calico", G::Invulnerable, nullptr, channel_cover},
    {"synth_pulse", "Enchanter's Satchel", "Pocket", G::Invulnerable, nullptr, satchel_cover},
    {"citadel_ability_void_sphere", "Quantum Entanglement", "Dynamo", G::Invulnerable | G::Unstoppable | G::OutOfGame,
     "takes you out of the fight and carries you toward your aim", void_cover},
    {"ability_vampirebat_batblink", "Sanguine Retreat", "Mina", G::Invulnerable, nullptr, teleport_cover},
};
constexpr int kCount = int(sizeof kGuards / sizeof kGuards[0]);

} // namespace

int count() { return kCount; }

int ProtectionRun::observe(uint32_t owner, float clock, float tick, bool known, bool protected_now) {
    if (!owner || !known || !(clock > 0 && tick > 0) || !std::isfinite(clock + tick)) {
        *this = {};
        return 0;
    }
    if (owner != pawn || interval != tick || clock < last || clock - last > 1.5f * tick) {
        *this = {owner, clock, 0, protected_now, tick};
        return 0;
    }
    if (clock == last) return 0;
    last = clock;
    if (active == protected_now) return 0;
    active = protected_now;
    if (active) { start = clock; return 0; }
    const int ticks = start > 0 ? (int)std::round((clock - start) / tick) : 0;
    start = 0;
    return ticks;
}
const Guard& at(int i) { return kGuards[i < 0 ? 0 : i >= kCount ? kCount - 1 : i]; }

int index_of(const char* id) {
    for (int i = 0; id && i < kCount; ++i)
        if (!strcmp(kGuards[i].id, id)) return i;
    return -1;
}

const Guard* find(const char* id) {
    const int i = index_of(id);
    return i < 0 ? nullptr : &kGuards[i];
}

counter::Cover travel(float delay, float range, float speed, uint8_t grants) {
    if (!(delay >= 0 && delay < 5 && range > 0 && range < 1e5f && speed > 1 && speed < 1e5f)) return {0, 0, grants};
    const float trip = range / speed;
    return {delay + 2 * kTick, std::fmax(0.f, trip - 3 * kTick), grants};
}

} // namespace gk::combat::guards
