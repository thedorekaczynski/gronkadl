#include "game/camera.h"
#include "core/log.h"
#include "game/engine.h"
#include "game/layout.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gk::game::camera {
namespace {

Found g_found;
bool g_searched = false;
void* g_input = nullptr;
double g_last = 0;   // the last steer, for its step's dt

int32_t disp(uintptr_t at) {
    int32_t v = 0;
    std::memcpy(&v, (const void*)at, sizeof v);
    return v;
}

// Yaw back into the range the view was read in: [0, 360) when it was there.
float yaw_like(float yaw, float was) {
    if (was >= 0 && was < 360) {
        yaw = std::fmod(yaw, 360.f);
        return yaw < 0 ? yaw + 360 : yaw;
    }
    return wrap180(yaw);
}

} // namespace

Angles step(Angles at, Angles to, const Steer& how, float dt) {
    const Angles d = delta(at, to);
    const float dist = std::hypot(d.pitch, d.yaw);
    if (dist < 1e-4f || dt <= 0) return to;
    // An exponential approach: about 95 % of the way in `response` seconds.
    const float share = how.response > 0 ? 1 - std::exp(-3 * dt / how.response) : 1;
    float move = dist * share;
    move = std::min(move, how.speed * dt);
    const float k = std::min(1.f, move / dist);
    return {at.pitch + d.pitch * k, at.yaw + d.yaw * k};
}

Found locate(mem::Module image) {
    Found f;
    int n = 0;
    const uintptr_t set = mem::scan_unique(image, layout::kSetViewAngles, &n);
    if (!set) {
        snprintf(f.why, sizeof f.why, "SetViewAngles: %s", n ? "more than one match" : "no match");
        return f;
    }
    const uintptr_t get = mem::scan_unique(image, layout::kGetViewAngles, &n);
    if (!get) {
        snprintf(f.why, sizeof f.why, "GetViewAngles: %s", n ? "more than one match" : "no match");
        return f;
    }
    // Both read the same input: the same pending count, the same records,
    // the same angles of its own; the setter writes their z right after.
    const int count = disp(set + layout::kSetCount), records = disp(set + layout::kSetRecords);
    const int angles = disp(set + layout::kSetAngles), angles_z = disp(set + layout::kSetAnglesZ);
    if (disp(get + layout::kGetCount) != count || disp(get + layout::kGetRecords) != records ||
        disp(get + layout::kGetAngles) != angles) {
        snprintf(f.why, sizeof f.why, "the getter and the setter read different fields");
        return f;
    }
    if (angles_z != angles + 8 || records != count + 8 || count <= 0 || count > 0x4000 || angles <= 0 ||
        angles > 0x4000) {
        snprintf(f.why, sizeof f.why, "the fields don't have the view's shape (count +0x%X, angles +0x%X)", count,
                 angles);
        return f;
    }
    f.get = get;
    f.set = set;
    f.count = count;
    f.records = records;
    f.angles = angles;
    snprintf(f.why, sizeof f.why, "get +0x%llX, set +0x%llX; input angles +0x%X, samples +0x%X",
             (unsigned long long)(get - image.base), (unsigned long long)(set - image.base), angles, count);
    return f;
}

void find(mem::Module client) {
    if (g_searched || !client) return;
    g_searched = true;
    g_found = locate(client);
    if (g_found) GK_INFO("[camera] the view: %s", g_found.why);
    else GK_WARN("[camera] the view isn't located: %s", g_found.why);
}

bool searched() { return g_searched; }

void bind(void* input) { g_input = input; }

bool available(const char** why) {
    const char* w = nullptr;
    if (!g_searched) w = "not searched yet";
    else if (!g_found) w = g_found.why;
    else if (!g_input) w = "only while a command is being built";
    if (why) *why = w ? w : "";
    return !w;
}

bool view(Angles& out) {
    if (!available()) return false;
    void* res = nullptr;
    if (!engine::call3(g_found.get, g_input, nullptr, nullptr, &res) || !res) return false;
    float q[3]{};
    if (!mem::read((uintptr_t)res, q, sizeof q) || !std::isfinite(q[0]) || !std::isfinite(q[1])) return false;
    out = {q[0], q[1]};
    return true;
}

bool steer(Angles to, const Steer& how, double now) {
    Angles at;
    if (!view(at) || !std::isfinite(to.pitch) || !std::isfinite(to.yaw)) return false;
    // One step's time: since the last steer, at most a twentieth of a second
    // (a pause starts the turn over, it doesn't jump).
    const float dt = (float)std::clamp(now - g_last, 0.0, .05);
    g_last = now;
    const Angles next = step(at, to, how, dt > 0 ? dt : 1 / 64.f);
    float q[3] = {std::clamp(next.pitch, -89.f, 89.f), yaw_like(next.yaw, at.yaw), 0};
    void* res = nullptr;
    if (!engine::call3(g_found.set, g_input, nullptr, q, &res)) return false;
    Angles back;
    return view(back) && std::fabs(back.pitch - q[0]) < .01f && std::fabs(wrap180(back.yaw - q[1])) < .01f;
}

} // namespace gk::game::camera
