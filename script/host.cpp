#include "script/host.h"
#include "script/net.h"
#include "script/runner.h"
#include "core/clock.h"
#include "core/log.h"
#include "core/resource_ids.h"
#include "core/resources.h"
#include "core/thread.h"
#include "platform/config.h"
#include "platform/notice.h"
#include "lua.h"
#include "lualib.h"
#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <thread>

namespace gk::script {

namespace fs = std::filesystem;

// ---- Box ----------------------------------------------------------------------------------------

uint32_t Box::settings_version() const {
    uint32_t v = 0;
    for (const auto& w : widgets)
        if (w->var) v += w->var->version();
    for (const auto& p : panels) v += p->shown->version() + p->x->version() + p->y->version() + p->w->version() + p->h->version();
    return v;
}

Widget* Box::find(std::string_view key) {
    for (auto& w : widgets)
        if (!w->key.empty() && w->key == key) return w.get();
    return nullptr;
}

namespace {

constexpr VmLimits kLimits{16u << 20, .010, .25};
// The manual host (start_manual) gives scripts this many times the time:
// its limits are measured on the wall clock, and a test machine under load
// is no reason to stop a script whose time the test isn't about.
constexpr double kManualTime = 20;
double g_time_scale = 1;
constexpr size_t kMaxSource = 512u << 10;
constexpr int kMaxScripts = 64;
constexpr double kTickEvery = .1, kDrawEvery = 1.0 / 30, kScanEvery = 1, kNetEvery = 1;
constexpr double kAnswerPoll = .02, kLongestSleep = .25;

struct Example { const char* file; int resource; };
constexpr Example kExamples[] = {
    {"crypto.lua", GK_RES_SCRIPT_CRYPTO},
    {"met-before.lua", GK_RES_SCRIPT_MET},
    {"soul-lead.lua", GK_RES_SCRIPT_SOUL_LEAD},
    {"session.lua", GK_RES_SCRIPT_SESSION},
    {"clock.lua", GK_RES_SCRIPT_CLOCK},
    {"world-radar.lua", GK_RES_SCRIPT_RADAR},
    {"dynamo-ult.lua", GK_RES_SCRIPT_DYNAMO},
    {"chat-presets.lua", GK_RES_SCRIPT_CHAT},
    {"more-birds.lua", GK_RES_SCRIPT_BIRDS},
    {"lethal-dagger.lua", GK_RES_SCRIPT_DAGGER},
};

bool is_example(const std::string& file) {
    return std::any_of(std::begin(kExamples), std::end(kExamples), [&](const Example& e) { return file == e.file; });
}

struct Entry {
    std::string file;
    fs::file_time_type mtime{};
    uintmax_t size = 0;
    std::string source;
    Header header;
    State state = State::Off;
    std::string error;
    int errors = 0;
    std::vector<Permission> unapproved;
    bool changed_permissions = false;
    bool asked_notice = false;           // "now asks for more" posted for this change
    std::deque<std::string> output;      // kept across a failed load, for the page
    std::unique_ptr<Runner> runner;
};

// Script thread only.
fs::path g_dir;
std::map<std::string, Entry> g_entries;
nlohmann::json g_grants = nlohmann::json::object();
double g_next_scan = 0, g_next_publish = 0;
uint64_t g_next_owner = 1;
bool g_dirty = true;

// Shared.
std::mutex g_cmd_mu;
std::vector<std::function<void()>> g_cmds;
std::mutex g_view_mu;
std::vector<std::shared_ptr<const View>> g_views;
uint64_t g_views_version = 0;
StaticThread g_thread;
std::atomic<bool> g_stop{false};
std::string g_folder_text;
// Set by the menu (commands, clicks, key presses) to wake the script thread
// before its next due time.
HANDLE g_wake = nullptr;

void wake() {
    if (g_wake) SetEvent(g_wake);
}

void command(std::function<void()> f) {
    {
        std::lock_guard lk(g_cmd_mu);
        g_cmds.push_back(std::move(f));
    }
    wake();
}

// ---- files ----------------------------------------------------------------------------------------

fs::path data_dir(const Runner& r) { return g_dir / "data" / r.stem; }

void save_grants() {
    std::string error;
    if (!write_atomic(g_dir / "grants.json", g_grants.dump(2), error)) GK_WARN("[script] %s", error.c_str());
}

void load_grants() {
    std::string text;
    g_grants = nlohmann::json::object();
    if (read_file(g_dir / "grants.json", text, 1u << 20)) {
        nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
        if (j.is_object()) g_grants = std::move(j);
        else GK_WARN("[script] grants.json isn't valid JSON: every script is off");
    }
}

// A file's entry, made when written to.
nlohmann::json& grant(const std::string& file) {
    nlohmann::json& g = g_grants[file];
    if (!g.is_object()) g = nlohmann::json::object();
    return g;
}
// A file's entry to read: an empty one when it has none.
const nlohmann::json& granted(const std::string& file) {
    static const nlohmann::json kNone = nlohmann::json::object();
    auto it = g_grants.find(file);
    return it != g_grants.end() && it->is_object() ? *it : kNone;
}

std::vector<Permission> perms_of(const nlohmann::json& g, const char* key) {
    std::vector<Permission> out;
    auto it = g.find(key);
    if (it == g.end() || !it->is_array()) return out;
    for (const auto& s : *it) {
        Permission p;
        if (s.is_string() && from_text(s.get<std::string>(), p)) out.push_back(p);
    }
    return out;
}

nlohmann::json perms_json(const std::vector<Permission>& ps) {
    nlohmann::json a = nlohmann::json::array();
    for (const Permission& p : ps) a.push_back(to_text(p));
    return a;
}

void install_examples(bool overwrite) {
    std::error_code ec;
    fs::create_directories(g_dir, ec);
    for (const Example& e : kExamples) {
        const fs::path p = g_dir / e.file;
        if (!overwrite && fs::exists(p, ec)) continue;
        const auto bytes = resource(e.resource);
        if (bytes.empty()) continue;
        std::string error;
        if (!write_atomic(p, {(const char*)bytes.data(), bytes.size()}, error)) GK_WARN("[script] %s", error.c_str());
    }
}

// ---- running a script ------------------------------------------------------------------------------

void save_settings(Runner& r) {
    if (!r.box) return;
    nlohmann::json j = nlohmann::json::object();
    nlohmann::json& s = j["settings"] = nlohmann::json::object();
    for (const auto& w : r.box->widgets) {
        if (!w->var) continue;
        const cfg::Var& v = *w->var;
        if (v.type() == cfg::Type::Bool) s[w->key] = ((const cfg::Bool&)v).get();
        else if (v.type() == cfg::Type::Float) s[w->key] = ((const cfg::Float&)v).get();
        else {
            char buf[160];
            v.format(buf, sizeof buf);
            s[w->key] = buf;
        }
    }
    nlohmann::json& p = j["panels"] = nlohmann::json::object();
    for (const auto& spot : r.box->panels)
        p[spot->id] = {{"x", spot->x->get()}, {"y", spot->y->get()}, {"w", spot->w->get()}, {"h", spot->h->get()},
                       {"shown", spot->shown->get()}};
    std::string error;
    if (!write_atomic(data_dir(r) / "settings.json", j.dump(1), error)) say(r, error);
    r.saved_version = r.box->settings_version();
}

// `why`, as on_unload(why) gets it: "reload" (the file, its permissions or
// the Reload button), "removed" (the file is gone), "off" (turned off),
// "stopped" (too many errors) or "exit" (gronkadl is unloading).
void unload(Entry& e, const char* why = "reload") {
    if (!e.runner) return;
    Runner& r = *e.runner;
    // Its last word, with the call budget: anything it still wants kept
    // (the store is flushed after). An error here is reported, not counted.
    if (!r.loading && r.vm && r.vm->has("on_unload")) {
        lua_State* L = r.vm->thread();
        lua_getglobal(L, "on_unload");
        lua_pushstring(L, why);
        std::string error;
        if (!r.vm->pcall(1, error)) {
            say(r, "on_unload: " + error);
            GK_WARN("[script %s] on_unload: %s", e.file.c_str(), error.c_str());
        }
    }
    save_settings(r);
    if (r.store) {
        std::string error;
        if (!r.store->flush(error)) GK_WARN("[script %s] %s", e.file.c_str(), error.c_str());
    }
    net::forget(r.net_owner);
    e.output = r.output;
    e.runner.reset();   // closes the VM: every ref it held goes with it
    g_dirty = true;
}

void fail(Entry& e, State s, const std::string& why) {
    e.state = s;
    e.error = why;
    g_dirty = true;
}

void load(Entry& e, double now) {
    auto r = std::make_unique<Runner>();
    r->file = e.file;
    r->stem = fs::path(e.file).stem().string();
    r->name = e.header.name;
    r->header = e.header;
    VmLimits limits = kLimits;
    limits.call *= g_time_scale;
    limits.load *= g_time_scale;
    r->vm = std::make_unique<Vm>(limits);
    if (!r->vm->ok()) { fail(e, State::Failed, "its VM couldn't be made"); return; }
    r->vm->owner = r.get();
    r->box = std::make_shared<Box>();
    r->box->file = e.file;
    r->net_owner = g_next_owner++;
    r->output = e.output;
    std::string text, error;
    if (read_file(data_dir(*r) / "settings.json", text, 1u << 20)) {
        r->saved = nlohmann::json::parse(text, nullptr, false);
        if (!r->saved.is_object()) r->saved = nlohmann::json::object();
    }
    if (r->header.has(Perm::Store)) {
        r->store = std::make_unique<Store>(data_dir(*r));
        if (!r->store->load(error)) say(*r, error);
    }
    install_api(*r);
    r->vm->seal();
    r->loading = true;
    r->clock = now;
    const double t0 = gk::now();
    const bool ok = r->vm->load(e.source, ("@" + e.file).c_str(), error);
    r->spent += gk::now() - t0;
    r->loading = false;
    if (!ok) {
        say(*r, "error: " + error);
        e.output = r->output;
        fail(e, State::Failed, error);
        return;
    }
    {
        std::lock_guard lk(r->box->mu);
        r->box->stats.resize(r->box->widgets.size());
        for (size_t i = 0; i < r->box->widgets.size(); ++i)
            if (r->box->widgets[i]->kind == Widget::Stat && r->box->stats[i].empty()) r->box->stats[i] = r->box->widgets[i]->text;
    }
    r->has_tick = r->vm->has("on_tick");
    r->has_draw = r->header.has(Perm::DrawHud) && r->vm->has("on_draw");
    r->saved_version = r->box->settings_version();
    r->next_save = now + 1;
    r->next_flush = now + 2;
    e.runner = std::move(r);
    e.state = State::Running;
    e.error.clear();
    g_dirty = true;
    GK_INFO("[script] %s running (%s)", e.file.c_str(), e.header.name.c_str());
}

// What the user chose and what the header asks against what was granted:
// stay off, run, or stop and ask (it was on, and now asks for more).
void evaluate(Entry& e, double now) {
    const nlohmann::json& g = granted(e.file);
    const bool on = g.value("on", false);
    unload(e, on ? "reload" : "off");
    e.unapproved.clear();
    e.changed_permissions = false;
    const auto granted = perms_of(g, "granted");
    for (const Permission& p : e.header.permissions)
        if (std::find(granted.begin(), granted.end(), p) == granted.end()) e.unapproved.push_back(p);
    e.changed_permissions = !e.unapproved.empty() && g.contains("granted");
    if (!e.header.ok()) { fail(e, State::Invalid, e.header.error); return; }
    if (!on) { fail(e, State::Off, ""); return; }
    if (e.errors >= kMaxErrors) { e.state = State::Stopped; g_dirty = true; return; }
    if (e.unapproved.empty()) {
        e.asked_notice = false;
        load(e, now);
        return;
    }
    fail(e, State::Asking, "");
    if (!e.asked_notice) {
        e.asked_notice = true;
        notice::post(notice::Kind::Warn, "Script \"%s\" now asks for more and stopped: Scripts / Library", e.header.name.c_str());
    }
}

void error_in(Entry& e, const std::string& error) {
    Runner& r = *e.runner;
    ++e.errors;
    r.last_error = error;
    say(r, "error: " + error);
    e.error = error;
    g_dirty = true;
    if (e.errors >= kMaxErrors) {
        notice::post(notice::Kind::Bad, "Script \"%s\" stopped after %d errors", e.header.name.c_str(), kMaxErrors);
        unload(e, "stopped");
        e.state = State::Stopped;
    }
}

// Calls what's under `nargs` arguments on the script's thread; counts time and errors.
bool call(Entry& e, int nargs) {
    Runner& r = *e.runner;
    std::string error;
    const double t0 = gk::now();
    const bool ok = r.vm->pcall(nargs, error);
    r.spent += gk::now() - t0;
    if (!ok) error_in(e, error);
    return ok;
}

bool call_global(Entry& e, const char* name) {
    Runner& r = *e.runner;
    lua_State* L = r.vm->thread();
    lua_getglobal(L, name);
    if (lua_type(L, -1) != LUA_TFUNCTION) {
        lua_pop(L, 1);
        return true;
    }
    return call(e, 0);
}

void service(Entry& e, double now) {
    Runner* r = e.runner.get();
    r->clock = now;
    lua_State* L = r->vm->thread();

    // Requests, one a second, then whatever answered.
    if (!r->net_waiting.empty() && now >= r->next_net) {
        const Runner::Waiting w = r->net_waiting.front();
        r->net_waiting.pop_front();
        net::get(r->net_owner, w.id, w.host, w.path);
        r->next_net = now + kNetEvery;
    }
    std::vector<net::Answer> answers;
    net::take(r->net_owner, answers);
    for (net::Answer& a : answers) {
        auto it = r->net_callbacks.find(a.id);
        if (it == r->net_callbacks.end()) continue;
        const int ref = it->second;
        r->net_callbacks.erase(it);
        lua_getref(L, ref);
        lua_unref(L, ref);
        lua_createtable(L, 0, 4);
        lua_pushboolean(L, a.error.empty() && a.status >= 200 && a.status < 300);
        lua_setfield(L, -2, "ok");
        lua_pushnumber(L, a.status);
        lua_setfield(L, -2, "status");
        lua_pushlstring(L, a.body.data(), a.body.size());
        lua_setfield(L, -2, "body");
        if (!a.error.empty() || a.status < 200 || a.status >= 300) {
            const std::string why = a.error.empty() ? "HTTP " + std::to_string(a.status) : a.error;
            lua_pushlstring(L, why.data(), why.size());
            lua_setfield(L, -2, "error");
        }
        call(e, 1);
        if (!e.runner) return;   // stopped by that error
    }

    // Buttons pressed in the menu, and its key settings' keys.
    std::vector<int> clicks, presses;
    {
        std::lock_guard lk(r->box->mu);
        clicks.swap(r->box->clicks);
        presses.swap(r->box->presses);
    }
    for (int w : clicks) {
        auto it = r->button_refs.find(w);
        if (it == r->button_refs.end()) continue;
        lua_getref(L, it->second);
        call(e, 0);
        if (!e.runner) return;
    }
    for (int w : presses) {
        if (w < 0 || w >= (int)r->box->widgets.size()) continue;
        if (r->box->widgets[(size_t)w]->kind == Widget::Button) {
            // A button's key: what its click does.
            auto it = r->button_refs.find(w);
            if (it == r->button_refs.end()) continue;
            lua_getref(L, it->second);
            call(e, 0);
            if (!e.runner) return;
            continue;
        }
        lua_getglobal(L, "on_key");
        if (lua_type(L, -1) != LUA_TFUNCTION) {
            lua_pop(L, 1);
            break;
        }
        const std::string& key = r->box->widgets[(size_t)w]->key;
        lua_pushlstring(L, key.data(), key.size());
        call(e, 1);
        if (!e.runner) return;
    }

    // Timers that are due, earliest first.
    for (int guard = 0; guard < 64 && !r->timers.empty(); ++guard) {
        auto it = std::min_element(r->timers.begin(), r->timers.end(),
                                   [](const auto& a, const auto& b) { return a.second.due < b.second.due; });
        if (it->second.due > now) break;
        const int ref = it->second.ref;
        if (it->second.every > 0) it->second.due = std::max(it->second.due + it->second.every, now);
        else r->timers.erase(it);   // the ref stays alive until the call has it on the stack
        lua_getref(L, ref);
        if (std::none_of(r->timers.begin(), r->timers.end(), [&](const auto& t) { return t.second.ref == ref; }))
            lua_unref(L, ref);
        call(e, 0);
        if (!e.runner) return;
    }

    // Steady rates; after a stall the schedule restarts from now instead of
    // catching up with a burst.
    auto due = [now](double& next, double every) {
        if (now < next) return false;
        next = next + every < now ? now + every : next + every;
        return true;
    };
    if (r->has_tick && due(r->next_tick, kTickEvery)) {
        call_global(e, "on_tick");
        if (!e.runner) return;
    }

    if (r->has_draw && due(r->next_draw, kDrawEvery)) {
        // A new frame each time (the render thread may still hold the last),
        // sized like the last so drawing doesn't grow it piece by piece.
        r->building = std::make_unique<Frame>();
        {
            Frame& f = *r->building;
            const Runner::Sizes& s = r->last;
            f.panels.reserve(s.panels); f.markers.reserve(s.markers); f.rings.reserve(s.rings); f.ops.reserve(s.ops);
            f.tips.reserve(s.tips); f.values.reserve(s.values); f.times.reserve(s.times); f.chars.reserve(s.chars);
        }
        r->drawing_panel = -1;
        const bool ok = call_global(e, "on_draw");
        if (!e.runner) return;
        if (ok) {
            Frame& f = *r->building;
            if (r->drawing_panel >= 0) {
                PanelDraw& pd = f.panels[(size_t)r->drawing_panel];
                pd.ops = (uint32_t)(f.ops.size() - pd.first_op);
            }
            for (PanelDraw& pd : f.panels)
                if (auto it = r->pulses.find(pd.panel); it != r->pulses.end()) pd.pulse_at = it->second;
            r->last = {f.panels.size(), f.markers.size(), f.rings.size(), f.ops.size(),
                       f.tips.size(), f.values.size(), f.times.size(), f.chars.size()};
            std::shared_ptr<const Frame> done(r->building.release());
            std::lock_guard lk(r->box->mu);
            r->box->frame = std::move(done);
            r->box->frame_clock = now;
        }
        r->building.reset();
        r->drawing_panel = -1;
    }

    if (now >= r->next_save) {
        r->next_save = now + 1;
        if (r->box->settings_version() != r->saved_version) save_settings(*r);
    }
    if (r->store && now >= r->next_flush) {
        r->next_flush = now + 2;
        std::string error;
        if (!r->store->flush(error)) say(*r, error);
    }
    if (r->output_changed) {
        r->output_changed = false;
        g_dirty = true;
    }
}

// ---- the folder ------------------------------------------------------------------------------------

void scan(double now) {
    std::error_code ec;
    std::map<std::string, std::pair<fs::file_time_type, uintmax_t>> found;
    for (fs::directory_iterator it(g_dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || it->path().extension() != ".lua") continue;
        if ((int)found.size() >= kMaxScripts) break;
        found[it->path().filename().string()] = {it->last_write_time(ec), it->file_size(ec)};
    }
    for (auto it = g_entries.begin(); it != g_entries.end();) {
        if (!found.count(it->first)) {
            unload(it->second, "removed");
            it = g_entries.erase(it);
            g_dirty = true;
        } else ++it;
    }
    for (const auto& [file, stamp] : found) {
        Entry& e = g_entries[file];
        if (e.file == file && e.mtime == stamp.first && e.size == stamp.second) continue;
        const bool fresh = e.file.empty();
        e.file = file;
        e.mtime = stamp.first;
        e.size = stamp.second;
        std::string source;
        if (stamp.second > kMaxSource || !read_file(g_dir / file, source, kMaxSource)) {
            unload(e);
            e.header = {};
            e.header.name = fs::path(file).stem().string();
            fail(e, State::Invalid, stamp.second > kMaxSource ? "the file is over 512 KB" : "the file can't be read");
            continue;
        }
        if (!fresh && source == e.source) continue;   // touched, not changed
        e.source = std::move(source);
        e.header = parse_header(e.source, file);
        e.errors = 0;
        e.output.clear();
        evaluate(e, now);
    }
}

void publish(double now) {
    std::vector<std::shared_ptr<const View>> out;
    for (auto& [file, e] : g_entries) {
        auto v = std::make_shared<View>();
        v->file = file;
        v->header = e.header;
        v->state = e.state;
        v->error = e.error;
        v->errors = e.errors;
        v->unapproved = e.unapproved;
        v->changed_permissions = e.changed_permissions;
        v->example = is_example(file);
        v->on = granted(file).value("on", false);
        if (e.runner) {
            Runner& r = *e.runner;
            v->memory = r.vm->memory();
            v->cost_ms = r.cost_ms;
            v->output.assign(r.output.begin(), r.output.end());
            v->box = r.box;
        } else {
            v->output.assign(e.output.begin(), e.output.end());
        }
        out.push_back(std::move(v));
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return _stricmp(a->header.name.c_str(), b->header.name.c_str()) < 0;
    });
    std::lock_guard lk(g_view_mu);
    g_views = std::move(out);
    ++g_views_version;
    (void)now;
}

// When the thread next has something to do: the earliest tick, draw, timer,
// save, flush or held-back request of a running script, and the scan and
// publish. With nothing on it wakes once a second.
double next_due(double now) {
    double t = std::min(g_next_scan, g_next_publish);
    for (const auto& [file, e] : g_entries) {
        if (!e.runner || e.state != State::Running) continue;
        const Runner& r = *e.runner;
        if (r.has_tick) t = std::min(t, r.next_tick);
        if (r.has_draw) t = std::min(t, r.next_draw);
        for (const auto& [id, tm] : r.timers) t = std::min(t, tm.due);
        t = std::min(t, r.next_save);
        if (r.store) t = std::min(t, r.next_flush);
        if (!r.net_waiting.empty()) t = std::min(t, r.next_net);
        if (!r.net_callbacks.empty()) t = std::min(t, now + kAnswerPoll);   // answers land on the net thread
    }
    return t;
}

double pass(double now) {
    std::vector<std::function<void()>> cmds;
    {
        std::lock_guard lk(g_cmd_mu);
        cmds.swap(g_cmds);
    }
    for (auto& c : cmds) c();
    if (now >= g_next_scan) {
        g_next_scan = now + kScanEvery;
        scan(now);
    }
    for (auto& [file, e] : g_entries)
        if (e.runner && e.state == State::Running) service(e, now);
    if (now >= g_next_publish) {
        // Once a second: cost and memory move even when nothing else does.
        for (auto& [file, e] : g_entries)
            if (e.runner) {
                Runner& r = *e.runner;
                const float ms = (float)(r.spent * 1000 / kScanEvery);
                r.cost_ms = r.cost_ms == 0 ? ms : r.cost_ms * .6f + ms * .4f;
                r.spent = 0;
            }
        g_next_publish = now + 1;
        g_dirty = true;
    }
    if (g_dirty) {
        g_dirty = false;
        publish(now);
    }
    return next_due(now);
}

void unload_all() {
    for (auto& [file, e] : g_entries) unload(e, "exit");
    g_entries.clear();
    publish(0);
}

void with_entry(const std::string& file, std::function<void(Entry&)> f) {
    command([file, f = std::move(f)] {
        auto it = g_entries.find(file);
        if (it != g_entries.end()) f(it->second);
    });
}

void setup(const fs::path& dir) {
    g_dir = dir;
    g_folder_text = dir.string();
    std::error_code ec;
    const bool had = fs::exists(dir, ec);
    if (!had) install_examples(false);
    load_grants();
    g_entries.clear();
    g_next_scan = g_next_publish = 0;
    g_dirty = true;
}

} // namespace

// ---- public ----------------------------------------------------------------------------------------------

void start() {
    if (g_thread.joinable()) return;
    g_time_scale = 1;
    setup(fs::path(config::folder()) / "scripts");
    g_stop = false;
    if (!g_wake) g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_thread.start([] {
        SetThreadDescription(GetCurrentThread(), L"gronkadl scripts");
        while (!g_stop.load()) {
            const double due = pass(now());
            // Asleep until the next thing is due, or the menu wakes it.
            const double wait = std::clamp(due - now(), 0.0, kLongestSleep);
            if (wait > 0) WaitForSingleObject(g_wake, (DWORD)std::ceil(wait * 1000));
        }
        unload_all();
    });
}

void stop() {
    g_stop = true;
    wake();
    if (g_thread.joinable()) g_thread.join();
    net::stop();
    if (g_wake) {
        CloseHandle(g_wake);
        g_wake = nullptr;
    }
}

void start_manual(const std::string& dir) {
    g_time_scale = kManualTime;
    setup(fs::path(dir));
}
void step(double now) { pass(now); }

uint64_t views(std::vector<std::shared_ptr<const View>>& out) {
    std::lock_guard lk(g_view_mu);
    out = g_views;
    return g_views_version;
}

std::string folder() { return g_folder_text.empty() ? (fs::path(config::folder()) / "scripts").string() : g_folder_text; }

// grants.json, per file: {"on": true, "granted": ["draw.hud", ...]}. A file
// with no entry, or "on" false, is off.
void turn_on(const std::string& file) {
    with_entry(file, [](Entry& e) {
        if (!e.header.ok()) return;
        nlohmann::json& g = grant(e.file);
        g["on"] = true;
        g["granted"] = perms_json(e.header.permissions);
        save_grants();
        e.errors = 0;
        e.asked_notice = false;
        GK_INFO("[script] %s turned on", e.file.c_str());
        evaluate(e, now());
    });
}

void turn_off(const std::string& file) {
    with_entry(file, [](Entry& e) {
        grant(e.file)["on"] = false;
        save_grants();
        e.errors = 0;
        evaluate(e, now());
    });
}

void forget(const std::string& file) {
    with_entry(file, [](Entry& e) {
        g_grants.erase(e.file);
        save_grants();
        e.errors = 0;
        evaluate(e, now());
    });
}

void turn_all_off() {
    command([] {
        bool any = false;
        for (auto& [file, e] : g_entries) {
            if (!granted(file).value("on", false)) continue;
            grant(file)["on"] = false;
            any = true;
            e.errors = 0;
            evaluate(e, now());
        }
        if (any) save_grants();
    });
}

void reload(const std::string& file) {
    with_entry(file, [](Entry& e) {
        unload(e);
        e.mtime = {};   // read again on the next scan
        e.source.clear();
        e.errors = 0;
        e.output.clear();
        g_next_scan = 0;
    });
}

void reload_all() {
    command([] {
        for (auto& [file, e] : g_entries) {
            unload(e);
            e.mtime = {};
            e.source.clear();
            e.errors = 0;
            e.output.clear();
        }
        g_next_scan = 0;   // the folder too: new files now, gone ones dropped
    });
}

void restore_examples() {
    command([] {
        install_examples(true);
        g_next_scan = 0;
    });
}

void open_folder() {
    command([] {
        std::error_code ec;
        fs::create_directories(g_dir, ec);
        ShellExecuteW(nullptr, L"open", g_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    });
}

void click(const std::shared_ptr<Box>& box, int widget) {
    if (!box) return;
    {
        std::lock_guard lk(box->mu);
        if (box->clicks.size() < 16) box->clicks.push_back(widget);
    }
    wake();
}

void press(const std::shared_ptr<Box>& box, int widget) {
    if (!box) return;
    {
        std::lock_guard lk(box->mu);
        if (box->presses.size() < 16) box->presses.push_back(widget);
    }
    wake();
}

} // namespace gk::script
