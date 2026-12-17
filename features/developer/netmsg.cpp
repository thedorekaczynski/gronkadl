// features/developer/netmsg.cpp - the messages the client receives, on the
// Developer page (Probes / Net): how many bullets the server said were
// fired lately and the newest, and the last of each message read, in its
// descriptor's own field names.
//
// The bytes are copied on the game's main thread as each arrives and put in
// words four times a second on the worker, so the main thread never walks a
// descriptor.
#include "core/clock.h"
#include "game/fired.h"
#include "game/netmsg.h"
#include "game/protobuf.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace gk::developer {
namespace {
namespace nm = game::netmsg;
namespace pb = game::pb;

constexpr int kKinds = (int)nm::Known::Count;
Probe p_fired{"Net", "Bullets fired"};
Probe p_ids{"Net", "Ids in the last second"};
nm::Seen g_before[128];
int g_before_n = 0;
// The last of each other message (FireBullets is the line above): k - 1.
Probe p_last[kKinds - 1] = {
    {"Net", "Last GE_RemoveBullet"},      {"Net", "Last MeleeHit"},           {"Net", "Last AbilityNotify"},
    {"Net", "Last ImportantAbilityUsed"}, {"Net", "Last AbilityInterrupted"},
};

struct Last {
    uint8_t bytes[256];
    uint32_t size;
    double time;
    long count;
};
SRWLOCK g_lock = SRWLOCK_INIT;
Last g_last[kKinds]{};
double g_next = 0;

void received(const nm::Message& m) {
    const int k = (int)m.known;
    if (k < 0 || k >= kKinds) return;
    AcquireSRWLockExclusive(&g_lock);
    Last& l = g_last[k];
    l.size = m.size < sizeof l.bytes ? m.size : (uint32_t)sizeof l.bytes;
    memcpy(l.bytes, m.data, l.size);
    l.time = now();
    ++l.count;
    ReleaseSRWLockExclusive(&g_lock);
}
GK_SUBSCRIBE(nm::on_message, received, ev::order::late);

void show(const ev::Tick& t) {
    if (t.time < g_next || !nm::usable()) return;
    g_next = t.time + .25;
    // Each id's count against the same id's a second ago, busiest first.
    static double s_ids_at = 0;
    if (t.time >= s_ids_at) {
        s_ids_at = t.time + 1;
        nm::Seen now_seen[128];
        const int n = nm::seen(now_seen, 128);
        nm::Seen d[128];
        int nd = 0;
        for (int i = 0; i < n; ++i) {
            long was = 0;
            for (int j = 0; j < g_before_n; ++j)
                if (g_before[j].id == now_seen[i].id) was = g_before[j].count;
            if (now_seen[i].count > was) d[nd++] = {now_seen[i].id, now_seen[i].count - was};
        }
        std::sort(d, d + nd, [](const nm::Seen& a, const nm::Seen& b) { return a.count > b.count; });
        char line[120] = "";
        for (int i = 0; i < nd; ++i) {
            const size_t l = strlen(line);
            snprintf(line + l, sizeof line - l, "%s%d x%ld", l ? ", " : "", d[i].id, d[i].count);
        }
        p_ids.set("%s", nd ? line : "none");
        memcpy(g_before, now_seen, sizeof(nm::Seen) * n);
        g_before_n = n;
    }
    game::fired::Shot s[64];
    const int n = game::fired::recent(s, 64, now(), 5);
    int abilities = 0;
    for (int i = 0; i < n; ++i) abilities += s[i].as_bullet ? 1 : 0;   // a gun is an ability too: `ability` is always set
    if (n)
        p_fired.set("%d in 5 s (%d from abilities); newest: shooter %d, ability %d%s, speed %.0f, radius %.1f, range %.0f",
                    n, abilities, s[0].shooter, s[0].ability, s[0].as_bullet ? " as a bullet" : "", s[0].speed,
                    s[0].radius, s[0].range);
    else p_fired.set("none in 5 s");
    for (int k = 1; k < kKinds; ++k) {
        Last l;
        AcquireSRWLockShared(&g_lock);
        l = g_last[k];
        ReleaseSRWLockShared(&g_lock);
        if (!l.count) continue;
        char d[96];
        const nm::Known kn = (nm::Known)k;
        pb::describe(nm::proto(nm::file_of(kn)), nm::message_of(kn), l.bytes, l.size, d, sizeof d);
        p_last[k - 1].set("%.1f s ago (%ld): %s", now() - l.time, l.count, d);
    }
}
GK_SUBSCRIBE(ev::tick, show, ev::order::last);

} // namespace
} // namespace gk::developer
