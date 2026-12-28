#include "platform/config.h"
#include "platform/binds.h"
#include "platform/settings.h"
#include "core/clock.h"
#include "core/log.h"
#include <nlohmann/json.hpp>
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace gk::config {
namespace fs = std::filesystem;
using nlohmann::json;

namespace {
std::string g_folder;
char g_status[160] = "Not loaded yet";
uint64_t g_saved_sum = 0;      // the sum of every setting's version at the last save/load
double g_changed_at = 0;
uint64_t g_seen_sum = 0;

uint64_t version_sum() {
    uint64_t s = 0;
    for (cfg::Var* v = cfg::Var::first(); v; v = v->next()) s += v->version();
    return s + binds::revision();
}

fs::path path_of(const char* profile) {
    const fs::path base(folder());
    return profile ? base / "configs" / (std::string(profile) + ".json") : base / "config.json";
}

json value_of(const cfg::Var& v) {
    switch (v.type()) {
    case cfg::Type::Bool: return static_cast<const cfg::Bool&>(v).stored();
    case cfg::Type::Int: return static_cast<const cfg::Int&>(v).stored();
    case cfg::Type::Float: return static_cast<const cfg::Float&>(v).stored();
    default: { char buf[160]; v.format(buf, sizeof buf); return buf; }   // names, hex, key names, text
    }
}
bool assign(cfg::Var& v, const json& j) {
    switch (v.type()) {
    case cfg::Type::Bool:
        if (!j.is_boolean()) return false;
        static_cast<cfg::Bool&>(v).set(j.get<bool>()); return true;
    case cfg::Type::Int:
        if (!j.is_number()) return false;
        { auto& i = static_cast<cfg::Int&>(v); i.set(i.clamp(j.get<int>())); } return true;
    case cfg::Type::Float:
        if (!j.is_number()) return false;
        { auto& f = static_cast<cfg::Float&>(v); f.set(f.clamp(j.get<float>())); } return true;
    default:
        // A switch saved where a choice now stands: the choice reads it, or keeps its own.
        if (j.is_boolean()) return v.parse(j.get<bool>() ? "true" : "false");
        return j.is_string() && v.parse(j.get<std::string>());
    }
}
void status(const char* fmt, ...) {
    va_list va; va_start(va, fmt); vsnprintf(g_status, sizeof g_status, fmt, va); va_end(va);
    GK_INFO("[config] %s", g_status);
}
} // namespace

void set_folder(const char* f) { g_folder = f; }
const char* folder() {
    if (g_folder.empty()) {
        char buf[MAX_PATH];
        const DWORD n = GetEnvironmentVariableA("APPDATA", buf, sizeof buf);
        g_folder = (n && n < sizeof buf ? std::string(buf) : std::string(".")) + "\\gronkadl";
    }
    return g_folder.c_str();
}

bool save(const char* profile) {
    const uint64_t saving = version_sum();
    json settings = json::object();
    for (cfg::Var* v = cfg::Var::first(); v; v = v->next())
        if (!(v->flags() & cfg::NoSave)) settings[v->path()] = value_of(*v);
    json list = json::array();
    for (const binds::Bind& b : binds::all()) {
        json e = {{"path", b.target->path()}, {"key", cfg::key_name(b.vk)}, {"mode", binds::mode_name(b.mode)}};
        if (b.target->type() != cfg::Type::Bool) e["value"] = b.value;
        list.push_back(e);
    }
    const json doc = {{"version", 2}, {"settings", settings}, {"binds", list}};
    const fs::path p = path_of(profile);
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    // Write beside, then replace: a crash mid-write never leaves half a config.
    const fs::path tmp = p.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) { status("Could not write %s", tmp.string().c_str()); return false; }
        out << doc.dump(2);
        if (!out) { status("Could not write %s", tmp.string().c_str()); return false; }
    }
    fs::rename(tmp, p, ec);
    if (ec) { status("Could not replace %s: %s", p.string().c_str(), ec.message().c_str()); return false; }
    if (!profile) g_saved_sum = g_seen_sum = saving;
    status(profile ? "Saved profile \"%s\"" : "Saved", profile ? profile : "");
    return true;
}

bool load(const char* profile) {
    const fs::path p = path_of(profile);
    std::ifstream in(p, std::ios::binary);
    if (!in) {
        if (!profile) {
            binds::clear();   // the first run: nothing is bound
            g_saved_sum = g_seen_sum = version_sum();
            status("No config yet: defaults");
        } else status("No profile \"%s\"", profile);
        return false;
    }
    json doc = json::parse(in, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) { status("%s is not valid JSON; kept current settings", p.filename().string().c_str()); return false; }
    int applied = 0, unknown = 0, rejected = 0;
    char dropped[200] = {};
    size_t dn = 0;
    // Everything the file does not mention goes back to its default: loading a
    // profile gives exactly that profile.
    binds::clear();
    for (cfg::Var* v = cfg::Var::first(); v; v = v->next()) if (!(v->flags() & cfg::NoSave)) v->reset();
    if (auto it = doc.find("settings"); it != doc.end() && it->is_object()) {
        // Older configs only had a smoothing slider. Preserve whether the
        // player used a smooth turn without treating that value as accuracy.
        if (auto old = it->find("aim.smoothing"); old != it->end() && old->is_number()) {
            const bool smooth = old->get<double>() > 0;
            it->erase(old);
            if (!it->contains("aim.profile")) (*it)["aim.profile"] = smooth ? "Legit" : "Aggressive";
        }
        for (auto& [key, value] : it->items()) {
            cfg::Var* v = cfg::Var::find(key);
            if (!v || (v->flags() & cfg::NoSave)) {
                if (++unknown <= 6 && dn < sizeof dropped)
                    dn += (size_t)snprintf(dropped + dn, sizeof dropped - dn, "%s%s", dn ? ", " : "", key.c_str());
                continue;
            }
            if (assign(*v, value)) ++applied; else ++rejected;
        }
    }
    if (auto it = doc.find("binds"); it != doc.end() && it->is_array()) {
        for (const json& b : *it) {
            if (!b.is_object() || !b.contains("path") || !b["path"].is_string() ||
                !b.contains("key") || !b["key"].is_string() ||
                (b.contains("mode") && (!b["mode"].is_string() || (b["mode"] != "Hold" && b["mode"] != "Toggle"))) ||
                (b.contains("value") && !b["value"].is_number())) {
                ++rejected;
                continue;
            }
            cfg::Var* v = cfg::Var::find(b.value("path", ""));
            const int vk = cfg::key_from_name(b.value("key", ""));
            if (!v || !v->bindable() || vk <= 0) continue;
            // A number's or choice's bind without a value would hold it at 0:
            // it starts at the saved value instead.
            const double value = b.contains("value") ? b["value"].get<double>() : v->number();
            if (!std::isfinite(value)) { ++rejected; continue; }
            binds::set(v, vk, b.value("mode", "Hold") == "Toggle" ? binds::Mode::Toggle : binds::Mode::Hold, value);
        }
    }
    if (!profile) g_saved_sum = g_seen_sum = version_sum();
    // Settings this build no longer has (a removed feature, a renamed key):
    // dropped, and the live config is rewritten without them on the next
    // autosave instead of carrying them forever.
    if (unknown) {
        GK_INFO("[config] %s had %d setting%s this build doesn't have, dropped: %s%s", p.filename().string().c_str(),
                unknown, unknown == 1 ? "" : "s", dropped, unknown > 6 ? ", ..." : "");
        if (!profile) g_saved_sum = 0;
    }
    status("Loaded %s: %d settings%s", profile ? profile : "config", applied,
           rejected ? " (some values were out of range and kept their defaults)" : "");
    return true;
}

bool remove(const char* profile) {
    std::error_code ec;
    const bool ok = profile && fs::remove(path_of(profile), ec);
    status(ok ? "Deleted profile \"%s\"" : "Could not delete \"%s\"", profile ? profile : "");
    return ok;
}

std::vector<std::string> profiles() {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(fs::path(folder()) / "configs", ec))
        if (e.path().extension() == ".json") out.push_back(e.path().stem().string());
    std::sort(out.begin(), out.end());
    return out;
}

void autosave_tick(double quiet) {
    const uint64_t sum = version_sum();
    if (sum != g_seen_sum) { g_seen_sum = sum; g_changed_at = now(); }
    if (sum != g_saved_sum && now() - g_changed_at >= quiet) save();
}

const char* status() { return g_status; }

} // namespace gk::config
