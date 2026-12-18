#include "game/players.h"
#include "game/entities.h"
#include "game/enums.h"
#include "game/fields.h"
#include "game/kit.h"
#include "core/mem.h"
#include "platform/probe.h"
#include "platform/snapshot.h"
#include <atomic>
#include <cstring>

namespace gk::game::players {
namespace {
namespace f = fields;
constexpr double kEvery = .25;

enums::Value own_view{"OBS_MODE_", "NONE", 0};
enums::Value in_eye{"OBS_MODE_", "IN_EYE", 2};
enums::Value chase{"OBS_MODE_", "CHASE", 3};
enums::Value connected_state{"PlayerConnectedState::", "Connected", 0};

Triple<Snapshot> g_out;
Triple<Snapshot> g_scripts;   // the same snapshots, for the script thread
double g_next = 0;
uint64_t g_serial = 0;
bool g_empty = true;   // no players or match state in the last snapshot
Probe p_players{"Game", "Players"};

// The camera on the pawn the controller has now. Its hero pawn only when
// that doesn't resolve: a current pawn (even one free-roaming) is the truth,
// and the hero's would be a corpse's stale target.
void read_camera(uintptr_t controller, uintptr_t you, Player& p) {
    uintptr_t pawn = ents::from_handle(mem::rv<uint32_t>(controller + f::controller::pawn));
    if (!pawn) pawn = ents::from_handle(mem::rv<uint32_t>(controller + f::controller::hero_pawn));
    if (!pawn) return;
    const uintptr_t services = mem::rv<uintptr_t>(pawn + f::observer::services);
    if (services < 0x10000) return;
    uint8_t mode = 0;
    uint32_t target = 0;
    if (!mem::read(services + f::observer::mode, &mode, sizeof mode) ||
        !mem::read(services + f::observer::target, &target, sizeof target))
        return;
    p.camera = in_eye.usable() && mode == in_eye       ? Camera::InEye
               : chase.usable() && mode == chase       ? Camera::Chase
               : own_view.usable() && mode == own_view ? Camera::Own
                                                       : Camera::Other;
    const bool follows = p.camera == Camera::InEye || p.camera == Camera::Chase;
    // The relay (GOTV) counts: its camera on you means the broadcast is.
    p.watching_you = you && follows && !p.local && ents::from_handle(target) == you;
}

bool read_player(uintptr_t c, uintptr_t you, Player& p) {
    p = {};
    p.controller = ents::handle_of(c);
    char raw[0x8C];
    if (mem::read(c + f::controller::player_name, raw, sizeof raw)) copy_name(p.name, sizeof p.name, raw, sizeof raw);
    p.steam_id = mem::rv<uint64_t>(c + f::controller::steam_id);
    p.local = mem::rv<uint8_t>(c + f::controller::is_local) != 0;
    p.relay = mem::rv<uint8_t>(c + f::controller::is_hltv) != 0;
    p.connected = connected_state.usable() && mem::rv<int>(c + f::controller::connected) == connected_state;
    p.team = mem::rv<uint8_t>(c + f::entity::team);
    const uintptr_t d = c + f::controller::player_data;
    p.level = mem::rv<int>(d + f::player_data::level);
    p.souls = mem::rv<int>(d + f::player_data::souls);
    p.kills = mem::rv<int>(d + f::player_data::kills);
    p.deaths = mem::rv<int>(d + f::player_data::deaths);
    p.assists = mem::rv<int>(d + f::player_data::assists);
    p.last_hits = mem::rv<int>(d + f::player_data::last_hits);
    p.denies = mem::rv<int>(d + f::player_data::denies);
    p.hero_damage = mem::rv<int>(d + f::player_data::hero_damage);
    p.objective_damage = mem::rv<int>(d + f::player_data::objective_damage);
    p.healing = mem::rv<int>(d + f::player_data::healing);
    p.alive = mem::rv<uint8_t>(d + f::player_data::alive) != 0;
    const int id = mem::rv<int>(d + f::player_data::hero_id);
    p.hero = kit::hero_by_id(id);
    p.playing = !p.relay && (id > 0 || p.level > 0 || p.souls > 0);
    // A slot with nothing in it yet (someone connecting) isn't a player
    // having a bad game.
    if (!p.name[0] && !p.playing) return false;
    read_camera(c, you, p);
    return true;
}
} // namespace

void copy_name(char* out, size_t n, const char* in, size_t in_size) {
    if (!n) return;
    size_t len = 0;
    while (len < in_size && in[len]) ++len;
    if (len > n - 1) {
        len = n - 1;
        // in[len] is the first byte left out: a continuation byte there means
        // the character it belongs to started before the cut.
        while (len > 0 && ((unsigned char)in[len] & 0xC0) == 0x80) --len;
    }
    memcpy(out, in, len);
    out[len] = 0;
}

void tick(double now, uintptr_t you) {
    if (now < g_next) return;
    g_next = now + kEvery;
    Snapshot& s = g_out.back();
    s.count = s.watchers = 0;
    if (const uintptr_t chunk = ents::chunk(0))
        for (int i = 1; i <= kMax && s.count < kMax; ++i) {
            const uintptr_t c = ents::slot(chunk, i);
            const char* cls = c ? ents::class_name(c) : nullptr;
            if (!cls || strcmp(cls, kControllerClass)) continue;
            Player& p = s.player[s.count];
            if (!read_player(c, you, p)) continue;
            s.watchers += p.watching_you;
            ++s.count;
        }
    s.serial = ++g_serial;
    s.time = now;
    s.match = rules::match();
    g_empty = s.count == 0 && !s.match.phase;
    g_scripts.back() = s;
    g_scripts.publish();
    g_out.publish();
    p_players.set("%d in the match, %d watching you", s.count, s.watchers);
}

void clear(double now) {
    g_next = 0;
    if (g_empty) return;
    Snapshot& s = g_out.back();
    s.count = s.watchers = 0;
    s.serial = ++g_serial;
    s.time = now;
    s.match = {};
    g_empty = true;
    g_scripts.back() = s;
    g_scripts.publish();
    g_out.publish();
    p_players.set("nobody (no match)");
}

std::atomic<const Snapshot*> g_fake{nullptr};

const Snapshot& acquire() {
    const Snapshot& live = g_out.acquire();   // taken either way, so the handoff keeps moving
    const Snapshot* f = g_fake.load(std::memory_order_acquire);
    return f ? *f : live;
}

const Snapshot& acquire_for_scripts() {
    const Snapshot& live = g_scripts.acquire();
    const Snapshot* f = g_fake.load(std::memory_order_acquire);
    return f ? *f : live;
}

void fake(const Snapshot* s) { g_fake.store(s, std::memory_order_release); }

} // namespace gk::game::players
