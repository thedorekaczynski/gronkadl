#include "game/mapline.h"
#include "core/log.h"
#include "game/engine.h"
#include "game/netsend.h"
#include "game/protobuf.h"
#include <atomic>
#include <cmath>
#include <cstdio>

namespace gk::game::mapline {
namespace {

constexpr const char* kMessage = "CCitadelClientMsg_MapLine";

std::atomic<bool> g_searched{false};
std::atomic<bool> g_ok{false};
Fields g_fields;   // set before g_ok
// CCitadelUserMsg_MapLine's sender_player_slot and mapline; set before g_heard.
uint32_t g_sender = 0, g_heard_line = 0;
std::atomic<bool> g_heard{false};
char g_status[160] = "not searched";

int32_t whole(float v) {
    if (!std::isfinite(v)) return 0;
    const double r = std::lround((double)v);
    return r > 2e9 ? 2000000000 : r < -2e9 ? -2000000000 : (int32_t)r;
}

} // namespace

bool encode(const Fields& f, int32_t x, int32_t y, bool initial, uint8_t* out, size_t cap, size_t& size) {
    size = 0;
    if (!f.ok() || !out) return false;
    uint8_t inner[40];
    pb::Writer line(inner, sizeof inner);
    line.int32(f.x, x);
    line.int32(f.y, y);
    line.boolean(f.initial, initial);
    pb::Writer msg(out, cap);
    if (!line.ok() || !msg.bytes(f.mapline, line.data(), line.size())) return false;
    size = msg.size();
    return true;
}

void find() {
    if (g_searched.load()) return;
    const mem::Module client = engine::client();
    if (!client || !netsend::searched()) return;   // asked again next tick
    g_searched = true;
    const char* why = nullptr;
    const pb::File clientmsgs = pb::file(client, "citadel_clientmessages.proto", &why);
    const pb::File common = clientmsgs ? pb::file(client, "citadel_gcmessages_common.proto", &why) : pb::File{};
    Fields f;
    if (clientmsgs && common) {
        f.mapline = pb::field(clientmsgs, kMessage, "mapline");
        f.x = pb::field(common, "CMsgMapLine", "x");
        f.y = pb::field(common, "CMsgMapLine", "y");
        f.initial = pb::field(common, "CMsgMapLine", "initial");
    }
    if (const pb::File user = f.ok() ? pb::file(client, "citadel_usermessages.proto") : pb::File{}) {
        g_sender = pb::field(user, "CCitadelUserMsg_MapLine", "sender_player_slot");
        g_heard_line = pb::field(user, "CCitadelUserMsg_MapLine", "mapline");
        if (g_sender && g_heard_line) {
            g_fields = f;
            g_heard.store(true, std::memory_order_release);
        }
    }
    if (!clientmsgs || !common) snprintf(g_status, sizeof g_status, "off: %s", why ? why : "a .proto file is missing");
    else if (!f.ok()) snprintf(g_status, sizeof g_status, "off: the map line's fields aren't all in client.dll's .proto files");
    else if (!netsend::usable()) snprintf(g_status, sizeof g_status, "off: client messages can't be sent (%s)", netsend::status());
    else if (!netsend::want(kMessage)) snprintf(g_status, sizeof g_status, "off: %s can't be built", kMessage);
    else {
        g_fields = f;
        snprintf(g_status, sizeof g_status, "fields mapline %u, x %u, y %u, initial %u", f.mapline, f.x, f.y, f.initial);
        g_ok.store(true, std::memory_order_release);
    }
    if (g_ok.load()) GK_INFO("[mapline] map lines: %s", g_status);
    else GK_WARN("[mapline] map lines %s", g_status);
}

bool usable() { return g_ok.load(std::memory_order_acquire); }
const char* status() { return g_status; }

bool stroke(const V3* points, int n) {
    if (!usable() || !points || n < 2 || n > kMaxStroke) return false;
    uint8_t buf[kMaxStroke][32];
    const uint8_t* bytes[kMaxStroke];
    size_t sizes[kMaxStroke];
    for (int i = 0; i < n; ++i) {
        if (!encode(g_fields, whole(points[i].x), whole(points[i].y), i == 0, buf[i], sizeof buf[i], sizes[i])) return false;
        bytes[i] = buf[i];
    }
    return netsend::post_group(kMessage, bytes, sizes, n);
}

bool received(const uint8_t* data, size_t size, Point& out) {
    out = {};
    if (!g_heard.load(std::memory_order_acquire) || !data) return false;
    pb::Field slot, line, x, y, initial;
    if (!pb::valid(data, size) || !pb::find(data, size, g_heard_line, line) || line.wire != pb::Wire::Len) return false;
    if (pb::find(data, size, g_sender, slot)) out.slot = slot.i32();
    if (!pb::valid(line.data, line.size)) return false;
    if (pb::find(line.data, line.size, g_fields.x, x)) out.x = x.i32();
    if (pb::find(line.data, line.size, g_fields.y, y)) out.y = y.i32();
    if (pb::find(line.data, line.size, g_fields.initial, initial)) out.initial = initial.on();
    return true;
}

} // namespace gk::game::mapline
