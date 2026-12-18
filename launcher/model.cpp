// launcher/model.cpp - see model.h. No Windows, no files: text in, decisions out.
#include "launcher/model.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gk::launcher {
using nlohmann::json;

// ---- the load ----------------------------------------------------------------------
const char* phase_name(Phase p) {
    switch (p) {
    case Phase::Ready: return "Ready";
    case Phase::Launching: return "Launching";
    case Phase::Waiting: return "Waiting";
    case Phase::Replacing: return "Replacing";
    case Phase::Loading: return "Loading";
    case Phase::Loaded: return "Loaded";
    case Phase::Failed: return "Failed";
    case Phase::Cancelled: return "Cancelled";
    }
    return "?";
}

bool ready(const Seen& s) { return s.running && s.mapped && s.renderer != Renderer::None && s.window; }

bool Load::busy() const { return phase_ >= Phase::Launching && phase_ <= Phase::Loading; }
bool Load::can_cancel() const { return phase_ >= Phase::Launching && phase_ <= Phase::Replacing; }
bool Load::done() const { return phase_ == Phase::Loaded || phase_ == Phase::Failed || phase_ == Phase::Cancelled; }

void Load::fail(const std::string& why) {
    phase_ = Phase::Failed;
    why_ = why;
    request_ = Request::None;
}

void Load::start(const LoadRules& rules, const Seen& s) {
    if (phase_ != Phase::Ready) return;
    rules_ = rules;
    began_ = s.now;
    already_ = false;
    saw_running_ = s.running;
    request_ = Request::None;
    if (!s.running) {
        if (rules.attach_only) { fail("Deadlock isn't running. Start it, or let the loader start it in Options."); return; }
        phase_ = Phase::Launching;
        why_ = "Starting Deadlock";
        ask(Request::Launch);
        return;
    }
    phase_ = Phase::Waiting;
    why_ = "Waiting for Deadlock to finish starting";
    tick(s);
}

void Load::up(const Seen& s) {
    if (s.renderer == Renderer::Vulkan) {
        fail("Deadlock is on Vulkan; the overlay needs DirectX 11. Add -dx11 to the launch options.");
        return;
    }
    if (s.held && s.held_same) {
        phase_ = Phase::Loaded;
        already_ = true;
        why_ = "This build is already loaded";
        return;
    }
    if (s.held) {
        phase_ = Phase::Replacing;
        replace_at_ = s.now;
        why_ = "Unloading the build in the game";
        ask(Request::Unload);
        return;
    }
    phase_ = Phase::Loading;
    why_ = "Loading";
    ask(Request::Inject);
}

void Load::tick(const Seen& s) {
    if (s.running) saw_running_ = true;
    char buf[160];
    switch (phase_) {
    case Phase::Launching:
        if (s.running) { phase_ = Phase::Waiting; why_ = "Waiting for Deadlock to finish starting"; tick(s); return; }
        if (s.now - began_ > rules_.timeout) {
            snprintf(buf, sizeof buf, "Deadlock didn't start within %.0f s.", rules_.timeout);
            fail(buf);
        }
        return;
    case Phase::Waiting:
        if (!s.running) {
            if (saw_running_) fail("Deadlock closed.");
            return;
        }
        if (ready(s)) { up(s); return; }
        if (s.now - began_ > rules_.timeout) {
            snprintf(buf, sizeof buf, "Deadlock didn't finish starting within %.0f s.", rules_.timeout);
            fail(buf);
        }
        return;
    case Phase::Replacing:
        if (!s.running) { fail("Deadlock closed."); return; }
        if (!s.held) { phase_ = Phase::Loading; why_ = "Loading"; ask(Request::Inject); return; }
        if (s.now - replace_at_ > rules_.unload) {
            snprintf(buf, sizeof buf, "The build in the game didn't unload within %.0f s. Close Deadlock and try again.",
                     rules_.unload);
            fail(buf);
        }
        return;
    case Phase::Loading:
        if (!s.running) fail("Deadlock closed while loading.");
        return;
    default:
        return;
    }
}

void Load::cancel(double) {
    if (!can_cancel()) return;
    phase_ = Phase::Cancelled;
    request_ = Request::None;
    why_ = "Stopped waiting. Deadlock stays open.";
}

void Load::loaded(bool ok, const std::string& why) {
    if (phase_ != Phase::Loading) return;
    if (ok) { phase_ = Phase::Loaded; why_ = why.empty() ? "Loaded" : why; }
    else fail(why.empty() ? "The game didn't load the DLL." : why);
}

void Load::launch_failed(const std::string& why) {
    if (phase_ == Phase::Launching) fail(why);
}

void Load::reset() {
    if (!done()) return;
    phase_ = Phase::Ready;
    request_ = Request::None;
    why_.clear();
    already_ = false;
}

Request Load::take_request() {
    const Request r = request_;
    request_ = Request::None;
    return r;
}

// ---- ini -------------------------------------------------------------------------------
namespace {

std::string trim(std::string s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') ++a;
    while (b > a && (unsigned char)s[b - 1] <= ' ') --b;
    return s.substr(a, b - a);
}
std::string lower(std::string s) {
    for (char& c : s) c = (char)tolower((unsigned char)c);
    return s;
}
// key=value lines of one [section] (or of every section when null).
template <class F> void ini_each(const std::string& text, const char* section, F f) {
    std::string current;
    size_t at = 0;
    while (at <= text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = trim(text.substr(at, end - at));
        at = end + 1;
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        if (line.front() == '[' && line.back() == ']') { current = lower(trim(line.substr(1, line.size() - 2))); continue; }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        if (section && current != section) continue;
        f(lower(trim(line.substr(0, eq))), trim(line.substr(eq + 1)));
    }
}
bool to_int(const std::string& s, int& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    const long v = strtol(s.c_str(), &end, 10);
    if (end == s.c_str() || *end) return false;
    out = (int)std::clamp<long>(v, INT32_MIN, INT32_MAX);
    return true;
}
bool to_bool(const std::string& s) {
    const std::string l = lower(s);
    return l == "1" || l == "true" || l == "yes" || l == "on";
}

} // namespace

Options parse_options(const std::string& ini) {
    Options o;
    ini_each(ini, "gronkadl", [&](const std::string& k, const std::string& v) {
        int n = 0;
        if (k == "game") o.game = v;
        else if (k == "args") o.args = v;
        else if ((k == "timeout" || k == "wait") && to_int(v, n)) o.timeout = std::clamp(n, 10, 600);
        else if (k == "appid") {
            if (!v.empty() && std::all_of(v.begin(), v.end(), [](char c) { return c >= '0' && c <= '9'; }) && v.size() <= 10)
                o.appid = v;
        }
        else if (k == "attach_only" || k == "attach") o.attach_only = to_bool(v);
        else if (k == "close_after") o.close_after = to_bool(v);
        else if (k == "start_minimised") o.start_minimised = to_bool(v);
        else if (k == "accent" && to_int(v, n)) o.accent = std::clamp(n, 0, kAccentCount - 1);
        else if (k == "reduced_motion") o.reduced_motion = to_bool(v);
        else if (k == "scale" && to_int(v, n)) o.scale = std::clamp(n, 80, 150);
        else if (k == "build") o.build = v;
        else if (k == "recent") {
            o.recent.clear();
            size_t at = 0;
            while (at <= v.size() && o.recent.size() < kRecentMax) {
                size_t bar = v.find('|', at);
                if (bar == std::string::npos) bar = v.size();
                const std::string one = trim(v.substr(at, bar - at));
                if (!one.empty()) o.recent.push_back(one);
                at = bar + 1;
            }
        }
        else if (k == "win_x" && to_int(v, n)) o.win_x = n;
        else if (k == "win_y" && to_int(v, n)) o.win_y = n;
        else if (k == "win_w" && to_int(v, n)) o.win_w = n > 0 ? std::clamp(n, 200, 4000) : 0;
        else if (k == "win_h" && to_int(v, n)) o.win_h = n > 0 ? std::clamp(n, 200, 4000) : 0;
    });
    return o;
}

std::string format_options(const Options& o) {
    std::string s = "[gronkadl]\n";
    auto line = [&](const char* k, const std::string& v) { s += k; s += '='; s += v; s += '\n'; };
    auto num = [&](const char* k, long long v) { line(k, std::to_string(v)); };
    line("game", o.game);
    line("args", o.args);
    num("timeout", o.timeout);
    line("appid", o.appid);
    num("attach_only", o.attach_only);
    num("close_after", o.close_after);
    num("start_minimised", o.start_minimised);
    num("accent", o.accent);
    num("reduced_motion", o.reduced_motion);
    num("scale", o.scale);
    line("build", o.build);
    std::string recent;
    for (size_t i = 0; i < o.recent.size() && i < kRecentMax; ++i) { if (i) recent += '|'; recent += o.recent[i]; }
    line("recent", recent);
    if (o.win_x != INT32_MIN && o.win_y != INT32_MIN) { num("win_x", o.win_x); num("win_y", o.win_y); }
    if (o.win_w > 0 && o.win_h > 0) { num("win_w", o.win_w); num("win_h", o.win_h); }
    return s;
}

void remember(Options& o, const std::string& file) {
    if (file.empty()) return;
    const std::string key = lower(file);
    o.recent.erase(std::remove_if(o.recent.begin(), o.recent.end(), [&](const std::string& r) { return lower(r) == key; }),
                   o.recent.end());
    o.recent.insert(o.recent.begin(), file);
    if (o.recent.size() > kRecentMax) o.recent.resize(kRecentMax);
}

// ---- builds ------------------------------------------------------------------------------
namespace {
std::string str_of(const json& j, const char* key) {
    const auto it = j.find(key);
    if (it == j.end()) return {};
    if (it->is_string()) return it->get<std::string>();
    if (it->is_number_integer()) return std::to_string(it->get<long long>());
    return {};
}
bool is_hex64(const std::string& s) {
    return s.size() == 64 && std::all_of(s.begin(), s.end(), [](char c) { return isxdigit((unsigned char)c); });
}
} // namespace

bool parse_build_json(const std::string& text, Build& b) {
    const json j = json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return false;
    const std::string format = str_of(j, "format");
    const bool ours = format.rfind("gronkadl-loader-build", 0) == 0;
    std::string sha = lower(str_of(j, "sha256"));
    if (!ours && (str_of(j, "version").empty() || !is_hex64(sha))) return false;
    b.version = str_of(j, "version");
    b.commit = str_of(j, "commit");
    b.branch = str_of(j, "branch");
    b.built = str_of(j, "built");
    if (b.built.empty()) b.built = str_of(j, "built_utc");
    b.sha256 = is_hex64(sha) ? sha : std::string();
    b.game_build = str_of(j, "game_build");
    if (b.game_build.empty()) {
        const auto in = j.find("inputs");
        if (in != j.end() && in->is_object()) {
            const auto inst = in->find("installed");
            if (inst != in->end() && inst->is_object()) b.game_build = str_of(*inst, "buildid");
        }
    }
    b.changes.clear();
    const auto ch = j.find("changes");
    if (ch != j.end() && ch->is_array())
        for (const auto& c : *ch)
            if (c.is_string() && !c.get<std::string>().empty()) b.changes.push_back(c.get<std::string>());
    return true;
}

bool parse_current_ini(const std::string& text, std::string& payload, std::string& sha256) {
    payload.clear(); sha256.clear();
    ini_each(text, "build", [&](const std::string& k, const std::string& v) {
        if (k == "payload") payload = v;
        else if (k == "sha256") sha256 = lower(v);
    });
    if (!is_hex64(sha256)) sha256.clear();
    return !payload.empty();
}

namespace {
// Days from 1970-01-01 to y-m-d (proleptic Gregorian).
int64_t days_from_civil(int y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}
void civil_from_days(int64_t z, int& y, unsigned& m, unsigned& d) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y = (int)(yoe + era * 400 + (m <= 2));
}
int digits(const std::string& s, size_t at, size_t n) {
    if (at + n > s.size()) return -1;
    int v = 0;
    for (size_t i = at; i < at + n; ++i) {
        if (!isdigit((unsigned char)s[i])) return -1;
        v = v * 10 + (s[i] - '0');
    }
    return v;
}
} // namespace

bool newer_build(const Build& a, const Build& b) {
    if (a.packaged != b.packaged) return a.packaged;
    if (!a.packaged) return false;
    const auto time = [](const Build& item) {
        const auto made = parse_build_time(item.built);
        return made ? made : item.mtime;
    };
    const auto left = time(a), right = time(b);
    return left != right ? left > right : a.current && !b.current;
}

int64_t parse_build_time(const std::string& s) {
    // 20261216-021925[-micro] or 2026-12-16T02:19:25[Z]
    int y, mo, d, h, mi, se;
    if (s.size() >= 15 && s[8] == '-') {
        y = digits(s, 0, 4); mo = digits(s, 4, 2); d = digits(s, 6, 2);
        h = digits(s, 9, 2); mi = digits(s, 11, 2); se = digits(s, 13, 2);
    } else if (s.size() >= 19 && s[4] == '-' && s[7] == '-' && (s[10] == 'T' || s[10] == ' ')) {
        y = digits(s, 0, 4); mo = digits(s, 5, 2); d = digits(s, 8, 2);
        h = digits(s, 11, 2); mi = digits(s, 14, 2); se = digits(s, 17, 2);
    } else return 0;
    if (y < 1970 || mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59 || se < 0 || se > 60)
        return 0;
    return days_from_civil(y, (unsigned)mo, (unsigned)d) * 86400 + h * 3600 + mi * 60 + se;
}

std::string describe_commit(const std::string& commit) {
    const size_t dirty = commit.find("-dirty");
    if (dirty == std::string::npos) return commit;
    return commit.substr(0, dirty) + " (uncommitted changes)";
}

// ---- DLL header ------------------------------------------------------------------------------
bool check_dll(std::span<const uint8_t> h, std::string& why) {
    auto u16 = [&](size_t at) { return (uint32_t)h[at] | (uint32_t)h[at + 1] << 8; };
    auto u32 = [&](size_t at) { return u16(at) | u16(at + 2) << 16; };
    if (h.size() < 64 || h[0] != 'M' || h[1] != 'Z') { why = "This isn't a Windows DLL."; return false; }
    const uint32_t pe = u32(0x3c);
    if (pe < 64 || (size_t)pe + 24 + 2 > h.size()) { why = "This file is damaged: its header is cut short."; return false; }
    if (h[pe] != 'P' || h[pe + 1] != 'E' || h[pe + 2] || h[pe + 3]) { why = "This isn't a Windows DLL."; return false; }
    const uint32_t machine = u16(pe + 4);
    const uint32_t chars = u16(pe + 22);
    const uint32_t magic = u16(pe + 24);
    if (machine == 0x14c || magic == 0x10b) { why = "This DLL is 32-bit; the game is 64-bit."; return false; }
    if (machine != 0x8664 || magic != 0x20b) { why = "This DLL isn't built for 64-bit Windows on x64."; return false; }
    if (!(chars & 0x2000)) { why = "This is a program, not a DLL."; return false; }
    why.clear();
    return true;
}

// ---- SHA-256 (FIPS 180-4) -----------------------------------------------------------------------
namespace {
constexpr uint32_t kK[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
inline uint32_t rotr(uint32_t x, int n) { return x >> n | x << (32 - n); }
} // namespace

Sha256::Sha256() {
    static constexpr uint32_t init[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                         0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(h_, init, sizeof h_);
}

void Sha256::block(const uint8_t* p) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; ++i) {
        const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6], h = h_[7];
    for (int i = 0; i < 64; ++i) {
        const uint32_t t1 = h + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + kK[i] + w[i];
        const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d; h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += h;
}

void Sha256::update(const void* data, size_t n) {
    const auto* p = (const uint8_t*)data;
    total_ += n;
    if (used_) {
        const size_t take = std::min(n, 64 - used_);
        memcpy(buf_ + used_, p, take);
        used_ += take; p += take; n -= take;
        if (used_ == 64) { block(buf_); used_ = 0; }
    }
    while (n >= 64) { block(p); p += 64; n -= 64; }
    if (n) { memcpy(buf_, p, n); used_ = n; }
}

std::string Sha256::hex() {
    const uint64_t bits = total_ * 8;
    const uint8_t one = 0x80, zero = 0;
    update(&one, 1);
    while (used_ != 56) update(&zero, 1);
    uint8_t len[8];
    for (int i = 0; i < 8; ++i) len[i] = (uint8_t)(bits >> (56 - 8 * i));
    update(len, 8);
    static const char* hexd = "0123456789abcdef";
    std::string out(64, '0');
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 4; ++j) {
            const uint8_t byte = (uint8_t)(h_[i] >> (24 - 8 * j));
            out[i * 8 + j * 2] = hexd[byte >> 4];
            out[i * 8 + j * 2 + 1] = hexd[byte & 15];
        }
    return out;
}

std::string sha256_hex(std::span<const uint8_t> bytes) {
    Sha256 s;
    s.update(bytes.data(), bytes.size());
    return s.hex();
}

// ---- words ---------------------------------------------------------------------------------------
std::string format_size(uint64_t bytes) {
    char buf[32];
    if (bytes < 1024) snprintf(buf, sizeof buf, "%llu B", (unsigned long long)bytes);
    else if (bytes < 1024 * 1024) snprintf(buf, sizeof buf, "%.0f KB", bytes / 1024.0);
    else if (bytes < 1024ull * 1024 * 1024) snprintf(buf, sizeof buf, "%.1f MB", bytes / 1048576.0);
    else snprintf(buf, sizeof buf, "%.2f GB", bytes / 1073741824.0);
    return buf;
}

std::string format_age(int64_t then, int64_t now) {
    if (then <= 0) return "unknown";
    const int64_t s = now - then;
    char buf[48];
    if (s < 60) return "just now";
    if (s < 3600) { snprintf(buf, sizeof buf, "%lld min ago", (long long)(s / 60)); return buf; }
    if (s < 86400) { snprintf(buf, sizeof buf, "%lld h ago", (long long)(s / 3600)); return buf; }
    if (s < 2 * 86400) return "yesterday";
    if (s < 7 * 86400) { snprintf(buf, sizeof buf, "%lld days ago", (long long)(s / 86400)); return buf; }
    static const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    int y, ny; unsigned m, d, nm, nd;
    civil_from_days(then / 86400, y, m, d);
    civil_from_days(now / 86400, ny, nm, nd);
    if (y == ny) snprintf(buf, sizeof buf, "%s %u", months[m - 1], d);
    else snprintf(buf, sizeof buf, "%s %u, %d", months[m - 1], d, y);
    return buf;
}

// ---- Steam ---------------------------------------------------------------------------------------
namespace {
// Each "key" "value" pair of a VDF/ACF text, in order, at any depth.
template <class F> void vdf_pairs(const std::string& t, F f) {
    size_t i = 0;
    std::string pending;
    bool have_key = false;
    while (i < t.size()) {
        const char c = t[i];
        if (c == '"') {
            std::string s;
            ++i;
            for (; i < t.size() && t[i] != '"'; ++i) {
                if (t[i] == '\\' && i + 1 < t.size()) ++i;
                s += t[i];
            }
            ++i;
            if (!have_key) { pending = std::move(s); have_key = true; }
            else { f(lower(pending), s); have_key = false; }
        } else if (c == '{' || c == '}') {
            have_key = false;   // a key followed by a block: no value
            ++i;
        } else if (c == '/' && i + 1 < t.size() && t[i + 1] == '/') {
            while (i < t.size() && t[i] != '\n') ++i;
        } else ++i;
    }
}
} // namespace

std::vector<std::string> steam_libraries(const std::string& vdf) {
    std::vector<std::string> out;
    vdf_pairs(vdf, [&](const std::string& k, const std::string& v) {
        if (k != "path" || v.empty()) return;
        std::string p = v;
        for (char& c : p) if (c == '/') c = '\\';
        while (p.size() > 3 && p.back() == '\\') p.pop_back();
        const std::string l = lower(p);
        if (std::none_of(out.begin(), out.end(), [&](const std::string& o) { return lower(o) == l; })) out.push_back(p);
    });
    return out;
}

bool parse_app_manifest(const std::string& acf, std::string& installdir, std::string& buildid) {
    installdir.clear(); buildid.clear();
    vdf_pairs(acf, [&](const std::string& k, const std::string& v) {
        if (k == "installdir" && installdir.empty()) installdir = v;
        else if (k == "buildid" && buildid.empty()) buildid = v;
    });
    return !installdir.empty();
}

} // namespace gk::launcher
