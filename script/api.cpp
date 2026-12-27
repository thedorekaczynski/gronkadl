// What a script's Lua can call. docs/scripting.md is the reference for it;
// this file keeps the same order: always there (print, time, fmt, json, ui),
// then what needs a permission (hud, notify, net, game, store).
#include "script/steam.h"
#include "script/json.h"
#include "script/net.h"
#include "script/runner.h"
#include "core/clock.h"
#include "core/log.h"
#include "game/chat.h"
#include "game/damage.h"
#include "game/entities.h"
#include "game/hits.h"
#include "game/items.h"
#include "game/kit.h"
#include "game/orders.h"
#include "game/players.h"
#include "game/properties.h"
#include "game/stats.h"
#include "game/roster.h"
#include "game/survival.h"
#include "game/world.h"
#include "platform/notice.h"
#include "lua.h"
#include "lualib.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace gk::script {

Runner& runner_of(lua_State* L) { return *(Runner*)Vm::of(L)->owner; }

void say(Runner& r, const std::string& line) {
    std::string l = line.size() > 300 ? line.substr(0, 300) + "..." : line;
    GK_INFO("[script %s] %s", r.file.c_str(), l.c_str());
    r.output.push_back(std::move(l));
    while (r.output.size() > 40) r.output.pop_front();
    r.output_changed = true;
}

namespace {

// ---- helpers --------------------------------------------------------------------------

void need(lua_State* L, Perm p, const char* fn) {
    if (runner_of(L).header.has(p)) return;
    const std::string perm = to_text({p, p == Perm::NetGet ? "<host>" : ""});
    luaL_error(L, "%s needs a permission: add  --@permission %s  to the script's header", fn, perm.c_str());
}

bool valid_key(std::string_view k) {
    return !k.empty() && k.size() <= 40 && std::all_of(k.begin(), k.end(), [](char c) {
        return std::isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.';
    });
}

std::string check_key(lua_State* L, int idx, const char* fn) {
    size_t n = 0;
    const char* s = luaL_checklstring(L, idx, &n);
    if (!valid_key({s, n})) luaL_error(L, "%s: a key is 1 to 40 letters, digits, _ - or .", fn);
    return {s, n};
}

std::string str_arg(lua_State* L, int idx, size_t cap) {
    size_t n = 0;
    const char* s = luaL_checklstring(L, idx, &n);
    return std::string(s, std::min(n, cap));
}

std::string opt_str_arg(lua_State* L, int idx, size_t cap) {
    if (lua_isnoneornil(L, idx)) return {};
    return str_arg(L, idx, cap);
}

// Fields of an options table at `t` (absent or nil: the default).
bool field(lua_State* L, int t, const char* k) {
    if (!lua_istable(L, t)) return false;
    lua_getfield(L, t, k);
    if (lua_isnil(L, -1)) { lua_pop(L, 1); return false; }
    return true;   // the value is on the stack
}
double opt_num(lua_State* L, int t, const char* k, double def) {
    if (!field(L, t, k)) return def;
    const double v = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : def;
    lua_pop(L, 1);
    return std::isfinite(v) ? v : def;
}
bool opt_bool(lua_State* L, int t, const char* k, bool def) {
    if (!field(L, t, k)) return def;
    const bool v = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    return v;
}
std::string opt_str(lua_State* L, int t, const char* k, const char* def, size_t cap = 200) {
    if (!field(L, t, k)) return def ? def : "";
    size_t n = 0;
    const char* s = lua_isstring(L, -1) ? lua_tolstring(L, -1, &n) : nullptr;
    std::string v = s ? std::string(s, std::min(n, cap)) : std::string(def ? def : "");
    lua_pop(L, 1);
    return v;
}

float clampf(double v, double lo, double hi) { return (float)std::clamp(v, lo, hi); }

// "#rrggbb", "#rrggbbaa", or a theme colour's name.
bool parse_ink(std::string_view s, Ink& out) {
    struct Named { const char* name; Ink::Theme t; };
    static constexpr Named kNamed[] = {
        {"text", Ink::Text}, {"label", Ink::Label}, {"muted", Ink::Muted}, {"faint", Ink::Faint},
        {"accent", Ink::Accent}, {"good", Ink::Good}, {"warn", Ink::Warn}, {"bad", Ink::Bad}, {"info", Ink::Info},
    };
    for (const Named& n : kNamed)
        if (s == n.name) { out.theme = n.t; return true; }
    if (s.empty() || s[0] != '#' || (s.size() != 7 && s.size() != 9)) return false;
    unsigned v = 0;
    for (char ch : s.substr(1)) {
        const int d = std::isdigit((unsigned char)ch) ? ch - '0'
                      : (std::tolower((unsigned char)ch) >= 'a' && std::tolower((unsigned char)ch) <= 'f') ? std::tolower((unsigned char)ch) - 'a' + 10
                      : -1;
        if (d < 0) return false;
        v = v << 4 | (unsigned)d;
    }
    out.theme = Ink::Fixed;
    out.rgba = s.size() == 9 ? rgb(v >> 8, (v & 255) / 255.f) : rgb(v);
    return true;
}

Ink opt_ink(lua_State* L, int t, const char* k, Ink def) {
    Ink ink = def;
    if (field(L, t, k)) {
        size_t n = 0;
        const char* s = lua_isstring(L, -1) ? lua_tolstring(L, -1, &n) : nullptr;
        const bool ok = s && parse_ink({s, n}, ink);
        lua_pop(L, 1);
        if (!ok) luaL_error(L, "%s: a colour is \"#rrggbb\", \"#rrggbbaa\" or one of text, label, muted, faint, accent, good, warn, bad, info", k);
    }
    ink.alpha = clampf(opt_num(L, t, "alpha", 1), 0, 1);
    return ink;
}

std::string hex(Color c) {
    auto q = [](float v) { return (unsigned)std::lround(std::clamp(v, 0.f, 1.f) * 255); };
    char buf[12];
    snprintf(buf, sizeof buf, "#%02x%02x%02x%02x", q(c.r), q(c.g), q(c.b), q(c.a));
    return buf;
}

// A printf format for one number: flags, width, precision, then f, e or g;
// "%%" anywhere. Anything else (a %s, two numbers) could read past the
// argument, so it is refused.
bool safe_number_format(std::string_view f) {
    int conversions = 0;
    for (size_t i = 0; i < f.size(); ++i) {
        if (f[i] != '%') continue;
        if (++i >= f.size()) return false;
        if (f[i] == '%') continue;
        while (i < f.size() && strchr("-+ #0", f[i])) ++i;
        while (i < f.size() && std::isdigit((unsigned char)f[i])) ++i;
        if (i < f.size() && f[i] == '.') {
            ++i;
            while (i < f.size() && std::isdigit((unsigned char)f[i])) ++i;
        }
        if (i >= f.size() || !strchr("feg", f[i])) return false;
        ++conversions;
    }
    return conversions == 1 && f.size() <= 32;
}

// ---- formatting, shared by fmt.* and the graph readout ---------------------------------

std::string group(double v, int decimals) {
    decimals = std::clamp(decimals, 0, 8);
    char buf[64];
    snprintf(buf, sizeof buf, "%.*f", decimals, std::fabs(v));
    std::string digits = buf, frac;
    if (const size_t dot = digits.find('.'); dot != std::string::npos) {
        frac = digits.substr(dot);
        digits.resize(dot);
    }
    std::string out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) out += ',';
        out += digits[i];
    }
    const bool negative = v < 0 && std::fabs(v) >= std::pow(10.0, -decimals) * .5;
    return (negative ? "-" : "") + out + frac;
}

std::string compact(double v, int decimals) {
    static constexpr struct { double at; const char* suffix; } kSteps[] = {{1e12, "T"}, {1e9, "B"}, {1e6, "M"}, {1e3, "K"}};
    char buf[48];
    for (const auto& s : kSteps)
        if (std::fabs(v) >= s.at) {
            snprintf(buf, sizeof buf, "%.*f%s", std::clamp(decimals, 0, 4), v / s.at, s.suffix);
            return buf;
        }
    snprintf(buf, sizeof buf, "%.*f", std::fabs(v) < 10 ? std::clamp(decimals, 0, 4) : 0, v);
    return buf;
}

std::string ago(double seconds) {
    if (!std::isfinite(seconds)) return "";
    const bool future = seconds < 0;
    double s = std::fabs(seconds);
    if (s < 45) return future ? "in a moment" : "just now";
    struct Unit { double len; const char* one; const char* many; };
    static constexpr Unit kUnits[] = {{31557600, "year", "years"}, {2629800, "month", "months"}, {604800, "week", "weeks"},
                                      {86400, "day", "days"}, {3600, "hour", "hours"}, {60, "minute", "minutes"}};
    for (const Unit& u : kUnits) {
        const double n = std::floor(s / u.len + .25);   // 1.8 days reads "2 days"
        if (n >= 1 || u.len == 60) {
            const int k = std::max(1, (int)n);
            char buf[48];
            snprintf(buf, sizeof buf, future ? "in %d %s" : "%d %s ago", k, k == 1 ? u.one : u.many);
            return buf;
        }
    }
    return "";
}

// ---- always there ------------------------------------------------------------------------

int l_print(lua_State* L) {
    std::string line;
    const int n = lua_gettop(L);
    for (int i = 1; i <= n; ++i) {
        size_t len = 0;
        const char* s = luaL_tolstring(L, i, &len);
        if (i > 1) line += '\t';
        line.append(s, len);
        lua_pop(L, 1);
        if (line.size() > 300) break;
    }
    say(runner_of(L), line);
    return 0;
}

int l_time_now(lua_State* L) { lua_pushnumber(L, now()); return 1; }

double unix_now() {
    FILETIME ft;   // 100 ns ticks since 1601
    GetSystemTimePreciseAsFileTime(&ft);
    const uint64_t t = (uint64_t)ft.dwHighDateTime << 32 | ft.dwLowDateTime;
    return (double)(t - 116444736000000000ull) / 1e7;
}

int l_time_unix(lua_State* L) {
    lua_pushnumber(L, unix_now());
    return 1;
}

// time.date(unix?, format?): nil (or nothing) is now.
int l_time_date(lua_State* L) {
    double t = luaL_optnumber(L, 1, -1);
    if (t < 0) t = unix_now();
    size_t n = 0;
    const char* f = luaL_optlstring(L, 2, "%Y-%m-%d %H:%M", &n);
    // Only the conversions every C runtime has; an unknown one aborts MSVC's.
    for (size_t i = 0; i < n; ++i)
        if (f[i] == '%' && (++i >= n || !strchr("aAbBdHIjmMpSyY%", f[i])))
            luaL_error(L, "time.date: the format may use %%a %%A %%b %%B %%d %%H %%I %%j %%m %%M %%p %%S %%y %%Y and %%%%");
    const time_t tt = (time_t)t;
    tm local{};
    if (n > 64 || localtime_s(&local, &tt)) luaL_error(L, "time.date: that time can't be shown");
    char buf[160];
    const size_t len = strftime(buf, sizeof buf, f, &local);
    lua_pushlstring(L, buf, len);
    return 1;
}

int l_fmt_number(lua_State* L) {
    const std::string s = group(luaL_checknumber(L, 1), (int)luaL_optnumber(L, 2, 0));
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
int l_fmt_compact(lua_State* L) {
    const std::string s = compact(luaL_checknumber(L, 1), (int)luaL_optnumber(L, 2, 1));
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
int l_fmt_percent(lua_State* L) {
    const double v = luaL_checknumber(L, 1);
    const int d = std::clamp((int)luaL_optnumber(L, 2, 1), 0, 6);
    const bool sign = lua_isnoneornil(L, 3) ? true : lua_toboolean(L, 3) != 0;
    char buf[48];
    snprintf(buf, sizeof buf, sign ? "%+.*f%%" : "%.*f%%", d, v);
    lua_pushstring(L, buf);
    return 1;
}
int l_fmt_ago(lua_State* L) {
    const std::string s = ago(luaL_checknumber(L, 1));
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
int l_fmt_distance(lua_State* L) {
    const double units = luaL_checknumber(L, 1);
    if (!std::isfinite(units)) luaL_argerror(L, 1, "not a number");
    lua_pushstring(L, format_distance(units).c_str());
    return 1;
}

int l_fmt_duration(lua_State* L) {
    const double v = std::max(0.0, luaL_checknumber(L, 1));
    const long long s = (long long)v;
    char buf[48];
    if (s >= 3600) snprintf(buf, sizeof buf, "%lld:%02lld:%02lld", s / 3600, s / 60 % 60, s % 60);
    else snprintf(buf, sizeof buf, "%lld:%02lld", s / 60, s % 60);
    lua_pushstring(L, buf);
    return 1;
}

int l_json_encode(lua_State* L) {
    luaL_checkany(L, 1);
    nlohmann::json j;
    std::string error;
    if (!to_json(L, 1, j, error)) luaL_error(L, "json.encode: %s", error.c_str());
    const std::string s = j.dump(lua_toboolean(L, 2) ? 2 : -1);
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
int l_json_decode(lua_State* L) {
    size_t n = 0;
    const char* s = luaL_checklstring(L, 1, &n);
    nlohmann::json j = nlohmann::json::parse(s, s + n, nullptr, false);
    if (j.is_discarded()) {
        lua_pushnil(L);
        lua_pushstring(L, "not valid JSON");
        return 2;
    }
    push_json(L, j);
    return 1;
}

// ---- ui: the script's page in the menu -------------------------------------------------

Widget& declare(lua_State* L, Widget::Kind kind, const char* fn) {
    Runner& r = runner_of(L);
    if (!r.loading)
        luaL_error(L, "%s adds to the script's page, so it goes at the top level of the script, not in a function run later", fn);
    if (r.box->widgets.size() >= 300) luaL_error(L, "%s: a page holds up to 300 items", fn);
    r.box->widgets.push_back(std::make_unique<Widget>());
    Widget& w = *r.box->widgets.back();
    w.kind = kind;
    w.owner = r.window;
    return w;
}

void check_unique(lua_State* L, Runner& r, const std::string& key, const char* fn) {
    for (size_t i = 0; i + 1 < r.box->widgets.size(); ++i)
        if (r.box->widgets[i]->key == key) luaL_error(L, "%s: the key \"%s\" is already used", fn, key.c_str());
}

// The value settings.json has for it, if any (host.cpp writes them).
void restore(Runner& r, Widget& w) {
    auto it = r.saved.find("settings");
    if (it == r.saved.end() || !it->is_object()) return;
    auto v = it->find(w.key);
    if (v == it->end()) return;
    cfg::Var& var = *w.var;
    if (var.type() == cfg::Type::Bool && v->is_boolean()) ((cfg::Bool&)var).set(v->get<bool>());
    else if (var.type() == cfg::Type::Float && v->is_number()) {
        auto& f = (cfg::Float&)var;
        f.set(f.clamp(v->get<float>()));
    } else if (v->is_string()) var.parse(v->get<std::string>());
}

void push_var(lua_State* L, const cfg::Var& v) {
    switch (v.type()) {
    case cfg::Type::Bool: lua_pushboolean(L, ((const cfg::Bool&)v).get()); return;
    case cfg::Type::Float: lua_pushnumber(L, ((const cfg::Float&)v).get()); return;
    case cfg::Type::Int: lua_pushnumber(L, ((const cfg::Int&)v).get()); return;
    case cfg::Type::Choice: {
        const auto& c = (const cfg::Choice&)v;
        lua_pushstring(L, c.name(c.get()));
        return;
    }
    case cfg::Type::Color: {
        const std::string h = hex(((const cfg::Color&)v).get());
        lua_pushlstring(L, h.data(), h.size());
        return;
    }
    case cfg::Type::Text: lua_pushstring(L, ((const cfg::Text&)v).get()); return;
    case cfg::Type::Key: {
        const int vk = ((const cfg::Key&)v).get();
        if (vk) lua_pushstring(L, cfg::key_name(vk));
        else lua_pushnil(L);
        return;
    }
    default: lua_pushnil(L); return;
    }
}

int l_ui_window(lua_State* L) {
    Runner& r = runner_of(L);
    if (r.window >= 0) luaL_error(L, "ui.window: declare windows separately");
    luaL_checktype(L, 3, LUA_TFUNCTION);
    Widget& w = declare(L, Widget::Window, "ui.window");
    w.key = check_key(L, 1, "ui.window");
    check_unique(L, r, w.key, "ui.window");
    w.label = str_arg(L, 2, 80);
    w.window = std::make_unique<ui::Window>();
    r.window = (int)r.box->widgets.size() - 1;
    lua_pushvalue(L, 3);
    const int status = lua_pcall(L, 0, 0, 0);
    r.window = -1;
    if (status != LUA_OK) lua_error(L);
    return 0;
}

int l_ui_log(lua_State* L) {
    Runner& r = runner_of(L);
    Widget& w = declare(L, Widget::Log, "ui.log");
    w.key = check_key(L, 1, "ui.log");
    check_unique(L, r, w.key, "ui.log");
    w.text = opt_str_arg(L, 2, 120);
    if (w.text.empty()) w.text = "No entries yet.";
    w.viewer = std::make_unique<ui::LogView>();
    return 0;
}

int l_ui_card(lua_State* L) {
    Widget& w = declare(L, Widget::Card, "ui.card");
    w.text = str_arg(L, 1, 80);
    return 0;
}

int l_ui_note(lua_State* L) {
    Widget& w = declare(L, Widget::Note, "ui.note");
    w.text = str_arg(L, 1, 600);
    return 0;
}

int l_ui_toggle(lua_State* L) {
    Runner& r = runner_of(L);
    Widget& w = declare(L, Widget::Setting, "ui.toggle");
    w.key = check_key(L, 1, "ui.toggle");
    check_unique(L, r, w.key, "ui.toggle");
    w.label = str_arg(L, 2, 80);
    const bool def = lua_isnoneornil(L, 3) ? false : lua_toboolean(L, 3) != 0;
    w.help = opt_str_arg(L, 4, 400);
    w.var = std::make_unique<cfg::Bool>(w.key.c_str(), w.label.c_str(), def, w.help.empty() ? nullptr : w.help.c_str(),
                                        uint8_t(cfg::Detached | cfg::NoBind));
    restore(r, w);
    push_var(L, *w.var);
    return 1;
}

int l_ui_slider(lua_State* L) {
    Runner& r = runner_of(L);
    Widget& w = declare(L, Widget::Setting, "ui.slider");
    w.key = check_key(L, 1, "ui.slider");
    check_unique(L, r, w.key, "ui.slider");
    w.label = str_arg(L, 2, 80);
    const double def = luaL_checknumber(L, 3);
    const int t = 4;
    const double lo = opt_num(L, t, "min", 0), hi = opt_num(L, t, "max", 100), step = opt_num(L, t, "step", 0);
    if (!(hi > lo)) luaL_error(L, "ui.slider: max must be above min");
    w.text = opt_str(L, t, "format", step >= 1 || (step == 0 && hi - lo >= 20) ? "%.0f" : "%.2f", 32);
    if (!safe_number_format(w.text)) luaL_error(L, "ui.slider: format takes one number, like \"%%.1f s\"");
    w.help = opt_str(L, t, "help", "", 400);
    cfg::FloatOpts o;
    o.lo = (float)lo;
    o.hi = (float)hi;
    o.fmt = w.text.c_str();
    o.step = (float)std::max(0.0, step);
    o.log = opt_bool(L, t, "log", false) && lo > 0;
    w.var = std::make_unique<cfg::Float>(w.key.c_str(), w.label.c_str(), (float)std::clamp(def, lo, hi), o,
                                         w.help.empty() ? nullptr : w.help.c_str(), uint8_t(cfg::Detached | cfg::NoBind));
    restore(r, w);
    push_var(L, *w.var);
    return 1;
}

int l_ui_choice(lua_State* L) {
    Runner& r = runner_of(L);
    Widget& w = declare(L, Widget::Setting, "ui.choice");
    w.key = check_key(L, 1, "ui.choice");
    check_unique(L, r, w.key, "ui.choice");
    w.label = str_arg(L, 2, 80);
    luaL_checktype(L, 3, LUA_TTABLE);
    const int n = lua_objlen(L, 3);
    if (n < 1 || n > cfg::Choice::kMax) luaL_error(L, "ui.choice: 1 to %d options", cfg::Choice::kMax);
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 3, i);
        size_t len = 0;
        const char* s = lua_tolstring(L, -1, &len);
        if (!s) luaL_error(L, "ui.choice: the options are strings");
        w.names.emplace_back(s, std::min<size_t>(len, 60));
        lua_pop(L, 1);
    }
    for (const std::string& s : w.names) w.name_ptrs.push_back(s.c_str());
    int def = 0;
    if (lua_isnumber(L, 4)) def = std::clamp((int)lua_tonumber(L, 4) - 1, 0, n - 1);
    else if (lua_isstring(L, 4)) {
        const std::string want = lua_tostring(L, 4);
        for (int i = 0; i < n; ++i) if (w.names[(size_t)i] == want) def = i;
    }
    w.help = opt_str_arg(L, 5, 400);
    w.var = std::make_unique<cfg::Choice>(w.key.c_str(), w.label.c_str(), def, w.name_ptrs.data(), n,
                                          w.help.empty() ? nullptr : w.help.c_str(), uint8_t(cfg::Detached | cfg::NoBind));
    restore(r, w);
    push_var(L, *w.var);
    return 1;
}

int l_ui_color(lua_State* L) {
    Runner& r = runner_of(L);
    Widget& w = declare(L, Widget::Setting, "ui.color");
    w.key = check_key(L, 1, "ui.color");
    check_unique(L, r, w.key, "ui.color");
    w.label = str_arg(L, 2, 80);
    Ink ink;
    const std::string def = str_arg(L, 3, 16);
    if (!parse_ink(def, ink) || ink.theme != Ink::Fixed) luaL_error(L, "ui.color: the default is \"#rrggbb\" or \"#rrggbbaa\"");
    w.help = opt_str_arg(L, 4, 400);
    w.var = std::make_unique<cfg::Color>(w.key.c_str(), w.label.c_str(), ink.rgba, w.help.empty() ? nullptr : w.help.c_str(),
                                         uint8_t(cfg::Detached | cfg::NoBind));
    restore(r, w);
    push_var(L, *w.var);
    return 1;
}

int l_ui_input(lua_State* L) {
    Runner& r = runner_of(L);
    Widget& w = declare(L, Widget::Setting, "ui.input");
    w.key = check_key(L, 1, "ui.input");
    check_unique(L, r, w.key, "ui.input");
    w.label = str_arg(L, 2, 80);
    const std::string def = opt_str_arg(L, 3, cfg::Text::kCap - 1);
    w.help = opt_str_arg(L, 4, 400);
    w.var = std::make_unique<cfg::Text>(w.key.c_str(), w.label.c_str(), def.c_str(), w.help.empty() ? nullptr : w.help.c_str(),
                                        uint8_t(cfg::Detached | cfg::NoBind));
    restore(r, w);
    push_var(L, *w.var);
    return 1;
}

// A key the person binds on the script's page; on_key(key) hears it go down.
int l_ui_key(lua_State* L) {
    Runner& r = runner_of(L);
    Widget& w = declare(L, Widget::Setting, "ui.key");
    w.key = check_key(L, 1, "ui.key");
    check_unique(L, r, w.key, "ui.key");
    w.label = str_arg(L, 2, 80);
    int def = 0;
    if (!lua_isnoneornil(L, 3)) {
        def = cfg::key_from_name(luaL_checkstring(L, 3));
        if (def < 0) luaL_error(L, "ui.key: \"%s\" isn't a key name (like \"F6\", \"Mouse 4\" or \"K\")", lua_tostring(L, 3));
    }
    w.help = opt_str_arg(L, 4, 400);
    w.var = std::make_unique<cfg::Key>(w.key.c_str(), w.label.c_str(), def, w.help.empty() ? nullptr : w.help.c_str(),
                                       uint8_t(cfg::Detached | cfg::NoBind));
    restore(r, w);
    push_var(L, *w.var);
    return 1;
}

int l_ui_button(lua_State* L) {
    Runner& r = runner_of(L);
    Widget& w = declare(L, Widget::Button, "ui.button");
    w.label = str_arg(L, 1, 80);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    w.help = opt_str_arg(L, 3, 400);
    const int index = (int)r.box->widgets.size() - 1;
    // Its key, set by right-clicking it in the menu: pressed, it runs the
    // button's function. Saved with the settings under "button:<label>", a
    // key no ui.* call can take (':' isn't allowed in one).
    w.key = "button:" + w.label;
    for (int n = 2; r.box->find(w.key) != &w; ++n) w.key = "button:" + w.label + "#" + std::to_string(n);
    w.var = std::make_unique<cfg::Key>(w.key.c_str(), w.label.c_str(), 0, nullptr, uint8_t(cfg::Detached | cfg::NoBind));
    restore(r, w);
    lua_pushvalue(L, 2);
    r.button_refs[index] = lua_ref(L, -1);
    lua_pop(L, 1);
    return 0;
}

int l_ui_stat(lua_State* L) {
    Runner& r = runner_of(L);
    Widget& w = declare(L, Widget::Stat, "ui.stat");
    w.key = check_key(L, 1, "ui.stat");
    check_unique(L, r, w.key, "ui.stat");
    w.label = str_arg(L, 2, 80);
    w.text = lua_isnoneornil(L, 3) ? std::string() : str_arg(L, 3, 200);
    w.help = opt_str_arg(L, 4, 400);
    std::lock_guard lk(r.box->mu);
    r.box->stats.resize(r.box->widgets.size());
    r.box->stats.back() = w.text;
    return 0;
}

size_t index_of(const Box& b, const Widget* w) {
    for (size_t k = 0; k < b.widgets.size(); ++k)
        if (b.widgets[k].get() == w) return k;
    return b.widgets.size();
}

int l_ui_get(lua_State* L) {
    Runner& r = runner_of(L);
    const std::string key = check_key(L, 1, "ui.get");
    Widget* w = r.box->find(key);
    if (!w) luaL_error(L, "ui.get: no setting or readout \"%s\"", key.c_str());
    if (w->kind == Widget::Stat) {
        const size_t k = index_of(*r.box, w);
        std::lock_guard lk(r.box->mu);
        const std::string& s = k < r.box->stats.size() ? r.box->stats[k] : w->text;
        lua_pushlstring(L, s.data(), s.size());
        return 1;
    }
    if (w->window) { lua_pushboolean(L, w->window->open.load()); return 1; }
    if (w->viewer) {
        int count;
        {
            std::lock_guard lock(r.box->mu);
            count = w->lines ? (int)w->lines->size() : 0;
        }
        lua_pushinteger(L, count);
        return 1;
    }
    if (!w->var) luaL_error(L, "ui.get: incomplete declaration");
    push_var(L, *w->var);
    return 1;
}

int l_ui_set(lua_State* L) {
    Runner& r = runner_of(L);
    const std::string key = check_key(L, 1, "ui.set");
    Widget* w = r.box->find(key);
    if (!w) luaL_error(L, "ui.set: no setting or readout \"%s\"", key.c_str());
    if (w->kind == Widget::Stat) {
        size_t n = 0;
        const char* s = luaL_tolstring(L, 2, &n);
        const std::string text(s, std::min<size_t>(n, 200));
        lua_pop(L, 1);
        const size_t k = index_of(*r.box, w);
        std::lock_guard lk(r.box->mu);
        if (r.box->stats.size() <= k) r.box->stats.resize(k + 1);
        r.box->stats[k] = text;
        return 0;
    }
    if (w->window) {
        luaL_checktype(L, 2, LUA_TBOOLEAN);
        w->window->show(lua_toboolean(L, 2) != 0);
        return 0;
    }
    if (w->viewer) {
        luaL_checktype(L, 2, LUA_TTABLE);
        const int n = lua_objlen(L, 2);
        if (n > 256) luaL_error(L, "ui.set: a log holds up to 256 entries");
        auto lines = std::make_shared<std::vector<std::string>>();
        for (int i = 1; i <= n; ++i) {
            lua_rawgeti(L, 2, i);
            size_t len = 0;
            const char* line = luaL_checklstring(L, -1, &len);
            if (len > 480) luaL_error(L, "ui.set: a log entry holds up to 480 bytes");
            lines->emplace_back(line, len);
            lua_pop(L, 1);
        }
        std::lock_guard lock(r.box->mu);
        w->lines = std::move(lines);
        return 0;
    }
    if (!w->var) luaL_error(L, "ui.set: incomplete declaration");
    cfg::Var& v = *w->var;
    switch (v.type()) {
    case cfg::Type::Bool: ((cfg::Bool&)v).set(lua_toboolean(L, 2) != 0); break;
    case cfg::Type::Float: {
        auto& f = (cfg::Float&)v;
        f.set(f.clamp((float)luaL_checknumber(L, 2)));
        break;
    }
    case cfg::Type::Choice: {
        auto& c = (cfg::Choice&)v;
        if (lua_isnumber(L, 2)) c.set(c.clamp((int)lua_tonumber(L, 2) - 1));
        else if (!c.parse(luaL_checkstring(L, 2))) luaL_error(L, "ui.set: \"%s\" isn't one of its options", lua_tostring(L, 2));
        break;
    }
    case cfg::Type::Color:
    case cfg::Type::Text:
        if (!v.parse(luaL_checkstring(L, 2))) luaL_error(L, "ui.set: \"%s\" doesn't fit %s", lua_tostring(L, 2), key.c_str());
        break;
    default: break;
    }
    return 0;
}

// ---- hud: panels on the game screen --------------------------------------------------------

PanelSpot& declare_panel(lua_State* L, bool list, const char* fn) {
    Runner& r = runner_of(L);
    need(L, Perm::DrawHud, fn);
    if (!r.loading) luaL_error(L, "%s declares a panel, so it goes at the top level of the script", fn);
    if (r.box->panels.size() >= 8) luaL_error(L, "%s: a script has up to 8 panels", fn);
    const std::string id = check_key(L, 1, fn);
    for (const auto& p : r.box->panels)
        if (p->id == id) luaL_error(L, "%s: the panel \"%s\" is already declared", fn, id.c_str());
    auto spot = std::make_unique<PanelSpot>();
    PanelSpot& s = *spot;
    s.id = id;
    s.title = str_arg(L, 2, 60);
    s.list = list;
    const int t = 3;
    s.icon = icon_code(opt_str(L, t, "icon", list ? "list" : "code", 20));
    if (!s.icon) luaL_error(L, "%s: unknown icon \"%s\" (docs/scripting.md lists them)", fn, opt_str(L, t, "icon", "").c_str());
    s.empty = opt_str(L, t, "empty", "", 120);
    s.resizable = !list && opt_bool(L, t, "resizable", true);
    s.min_w = clampf(opt_num(L, t, "min_w", 120), 40, 1600);
    s.min_h = clampf(opt_num(L, t, "min_h", 40), 20, 1200);
    s.max_w = std::max(s.min_w, clampf(opt_num(L, t, "max_w", 1600), 40, 1600));
    s.max_h = std::max(s.min_h, clampf(opt_num(L, t, "max_h", 1200), 20, 1200));
    const int w = (int)std::clamp(opt_num(L, t, "w", 240), (double)s.min_w, (double)s.max_w);
    const int h = (int)std::clamp(opt_num(L, t, "h", 120), (double)s.min_h, (double)s.max_h);
    s.shown_label = s.title;
    s.shown = std::make_unique<cfg::Bool>("script.panel.shown", s.shown_label.c_str(), opt_bool(L, t, "shown", true),
                                          nullptr, uint8_t(cfg::Detached | cfg::NoBind));
    const uint8_t pos = uint8_t(cfg::Detached | cfg::NoBind);
    s.x = std::make_unique<cfg::Int>("script.panel.x", "x", -1, cfg::IntOpts{-1, 16384}, nullptr, pos);
    s.y = std::make_unique<cfg::Int>("script.panel.y", "y", -1, cfg::IntOpts{-1, 16384}, nullptr, pos);
    s.w = std::make_unique<cfg::Int>("script.panel.w", "Width", w, cfg::IntOpts{(int)s.min_w, (int)s.max_w}, nullptr, pos);
    s.h = std::make_unique<cfg::Int>("script.panel.h", "Height", h, cfg::IntOpts{(int)s.min_h, (int)s.max_h}, nullptr, pos);
    if (auto it = r.saved.find("panels"); it != r.saved.end() && it->is_object())
        if (auto p = it->find(id); p != it->end() && p->is_object()) {
            auto num = [&](const char* k, cfg::Int& v) {
                if (auto f = p->find(k); f != p->end() && f->is_number()) v.set(v.clamp(f->get<int>()));
            };
            num("x", *s.x);
            num("y", *s.y);
            if (s.resizable) {
                num("w", *s.w);
                num("h", *s.h);
            }
            if (auto f = p->find("shown"); f != p->end() && f->is_boolean()) s.shown->set(f->get<bool>());
        }
    r.box->panels.push_back(std::move(spot));
    return s;
}

int l_hud_panel(lua_State* L) { declare_panel(L, false, "hud.panel"); return 0; }
int l_hud_list(lua_State* L) { declare_panel(L, true, "hud.list"); return 0; }

int panel_index(lua_State* L, Runner& r, int idx, const char* fn) {
    const std::string id = check_key(L, idx, fn);
    for (size_t i = 0; i < r.box->panels.size(); ++i)
        if (r.box->panels[i]->id == id) return (int)i;
    luaL_error(L, "%s: no panel \"%s\" (declare it with hud.panel or hud.list at the top of the script)", fn, id.c_str());
    return -1;
}

Frame& frame_of(lua_State* L, Runner& r, const char* fn) {
    need(L, Perm::DrawHud, fn);
    if (!r.building) luaL_error(L, "%s draws, so it belongs in on_draw()", fn);
    return *r.building;
}

PanelDraw& current(lua_State* L, Runner& r, const char* fn) {
    Frame& f = frame_of(L, r, fn);
    if (r.drawing_panel < 0) luaL_error(L, "%s: call hud.begin(\"panel\") first", fn);
    PanelDraw& pd = f.panels[(size_t)r.drawing_panel];
    if (f.ops.size() - pd.first_op >= 4000) luaL_error(L, "%s: over 4000 shapes in one panel", fn);
    return pd;
}

uint32_t add_text(lua_State* L, Frame& f, std::string_view s, uint32_t& len) {
    if (f.chars.size() + s.size() > (256u << 10)) luaL_error(L, "too much text drawn in one frame (256 KB)");
    const uint32_t at = (uint32_t)f.chars.size();
    f.chars.append(s);
    len = (uint32_t)s.size();
    return at;
}

void finish_panel(Runner& r) {
    if (!r.building || r.drawing_panel < 0) return;
    PanelDraw& pd = r.building->panels[(size_t)r.drawing_panel];
    pd.ops = (uint32_t)(r.building->ops.size() - pd.first_op);
    r.drawing_panel = -1;
}

PanelDraw& open_panel(lua_State* L, Runner& r, int index, const char* fn) {
    Frame& f = frame_of(L, r, fn);
    finish_panel(r);
    for (const PanelDraw& pd : f.panels)
        if (pd.panel == index) luaL_error(L, "%s: \"%s\" was already drawn this frame", fn, r.box->panels[(size_t)index]->id.c_str());
    f.panels.push_back({});
    PanelDraw& pd = f.panels.back();
    pd.panel = index;
    pd.first_op = (uint32_t)f.ops.size();
    return pd;
}

int l_hud_begin(lua_State* L) {
    Runner& r = runner_of(L);
    const int index = panel_index(L, r, 1, "hud.begin");
    PanelSpot& s = *r.box->panels[(size_t)index];
    if (s.list) luaL_error(L, "hud.begin: \"%s\" is a list; fill it with hud.rows", s.id.c_str());
    frame_of(L, r, "hud.begin");
    if (!s.shown->get()) {
        finish_panel(r);
        lua_pushnil(L);
        return 1;
    }
    open_panel(L, r, index, "hud.begin");
    r.drawing_panel = (int)r.building->panels.size() - 1;
    lua_pushnumber(L, std::clamp((float)s.w->get(), s.min_w, s.max_w));
    lua_pushnumber(L, std::clamp((float)s.h->get(), s.min_h, s.max_h));
    return 2;
}

int l_hud_rows(lua_State* L) {
    Runner& r = runner_of(L);
    const int index = panel_index(L, r, 1, "hud.rows");
    PanelSpot& s = *r.box->panels[(size_t)index];
    if (!s.list) luaL_error(L, "hud.rows: \"%s\" is a panel; draw it after hud.begin", s.id.c_str());
    Frame& f = frame_of(L, r, "hud.rows");
    luaL_checktype(L, 2, LUA_TTABLE);
    if (!s.shown->get()) return 0;
    PanelDraw& pd = open_panel(L, r, index, "hud.rows");
    const int n = std::min(lua_objlen(L, 2), 64);
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 2, i);
        const int row = lua_gettop(L);
        if (!lua_istable(L, row)) luaL_error(L, "hud.rows: each row is a table: {\"label\", \"value\"} or {label=, value=, detail=, on=}");
        auto part = [&](int pos, const char* name, uint32_t& at, uint32_t& len) {
            lua_rawgeti(L, row, pos);
            if (lua_isnil(L, -1)) { lua_pop(L, 1); lua_getfield(L, row, name); }
            size_t sl = 0;
            const char* sv = lua_isstring(L, -1) ? lua_tolstring(L, -1, &sl) : nullptr;
            at = len = 0;
            if (sv) at = add_text(L, f, {sv, std::min<size_t>(sl, 120)}, len);
            lua_pop(L, 1);
        };
        PanelDraw::Row rw{};
        part(1, "label", rw.label, rw.label_len);
        part(2, "value", rw.value, rw.value_len);
        part(3, "detail", rw.detail, rw.detail_len);
        rw.on = opt_bool(L, row, "on", true);
        pd.rows.push_back(rw);
        lua_pop(L, 1);
    }
    return 0;
}

int l_hud_pulse(lua_State* L) {
    Runner& r = runner_of(L);
    need(L, Perm::DrawHud, "hud.pulse");
    r.pulses[panel_index(L, r, 1, "hud.pulse")] = r.clock;
    return 0;
}

Font font_named(lua_State* L, std::string_view f) {
    static constexpr struct { const char* name; Font font; } kFonts[] = {
        {"caption", Font::Caption}, {"small", Font::Small}, {"body", Font::Body}, {"title", Font::Title},
        {"heading", Font::Heading}, {"display", Font::Display}, {"number", Font::Number},
    };
    for (const auto& k : kFonts)
        if (f == k.name) return k.font;
    luaL_error(L, "font: one of caption, small, body, title, heading, display, number");
    return Font::Body;
}

Font font_of(lua_State* L, int t) { return font_named(L, opt_str(L, t, "font", "body", 16)); }

// At most `cap` bytes of s, never splitting a character.
std::string cut_utf8(const char* s, size_t n, size_t cap) {
    if (n <= cap) return std::string(s, n);
    size_t end = cap;
    while (end > 0 && ((unsigned char)s[end] & 0xC0) == 0x80) --end;
    return std::string(s, end);
}

std::atomic<std::shared_ptr<const TextMetrics>> g_metrics;

// What a font's text measures before the first frame has told us: about
// half its height a character.
float estimate(Font f, std::string_view s, float& height) {
    static constexpr float kHeight[] = {14, 16, 18, 20, 24, 34, 18};
    height = kHeight[(int)f];
    size_t chars = 0;
    for (const unsigned char c : s) chars += (c & 0xC0) != 0x80;
    return std::round(height * .52f * chars);
}

// hud.text_width(text, font) -> pixels, as hud.text draws it.
int l_hud_text_width(lua_State* L) {
    size_t n = 0;
    const char* s = luaL_checklstring(L, 1, &n);
    const Font font = font_named(L, luaL_optstring(L, 2, "body"));
    const std::string text = cut_utf8(s, n, 300);
    const auto m = g_metrics.load();
    float height = 0;
    lua_pushnumber(L, m && m->width[(int)font] ? m->width[(int)font](text) : estimate(font, text, height));
    return 1;
}

// hud.font_height(font) -> pixels from the top of a line to the bottom.
int l_hud_font_height(lua_State* L) {
    const Font font = font_named(L, luaL_optstring(L, 1, "body"));
    const auto m = g_metrics.load();
    float height = 0;
    if (m && m->height[(int)font] > 0) height = m->height[(int)font];
    else estimate(font, "", height);
    lua_pushnumber(L, height);
    return 1;
}

int l_hud_text(lua_State* L) {
    Runner& r = runner_of(L);
    current(L, r, "hud.text");
    Frame& f = *r.building;
    Op op;
    op.kind = Op::Text;
    op.x = (float)luaL_checknumber(L, 1);
    op.y = (float)luaL_checknumber(L, 2);
    size_t n = 0;
    const char* s = luaL_tolstring(L, 3, &n);
    const std::string text = cut_utf8(s, n, 300);
    lua_pop(L, 1);
    op.font = font_of(L, 4);
    const std::string align = opt_str(L, 4, "align", "left", 8);
    op.align = align == "right" ? Align::Right : align == "center" ? Align::Center : Align::Left;
    op.ink = opt_ink(L, 4, "color", Ink{Ink::Text});
    op.w = (float)opt_num(L, 4, "max_w", 0);
    op.str = add_text(L, f, text, op.str_len);
    f.ops.push_back(op);
    return 0;
}

int l_hud_rect(lua_State* L) {
    Runner& r = runner_of(L);
    current(L, r, "hud.rect");
    Op op;
    op.kind = Op::Rect;
    op.x = (float)luaL_checknumber(L, 1);
    op.y = (float)luaL_checknumber(L, 2);
    op.w = (float)luaL_checknumber(L, 3);
    op.h = (float)luaL_checknumber(L, 4);
    op.ink = opt_ink(L, 5, "color", Ink{Ink::Faint});
    op.radius = clampf(opt_num(L, 5, "radius", 0), 0, 200);
    op.width = clampf(opt_num(L, 5, "stroke", 0), 0, 20);
    r.building->ops.push_back(op);
    return 0;
}

int l_hud_line(lua_State* L) {
    Runner& r = runner_of(L);
    current(L, r, "hud.line");
    Op op;
    op.kind = Op::Line;
    op.x = (float)luaL_checknumber(L, 1);
    op.y = (float)luaL_checknumber(L, 2);
    op.w = (float)luaL_checknumber(L, 3);   // x2
    op.h = (float)luaL_checknumber(L, 4);   // y2
    op.ink = opt_ink(L, 5, "color", Ink{Ink::Muted});
    op.width = clampf(opt_num(L, 5, "width", 1), .5, 20);
    r.building->ops.push_back(op);
    return 0;
}

int l_hud_circle(lua_State* L) {
    Runner& r = runner_of(L);
    current(L, r, "hud.circle");
    Op op;
    op.kind = Op::Circle;
    op.x = (float)luaL_checknumber(L, 1);
    op.y = (float)luaL_checknumber(L, 2);
    op.radius = clampf(luaL_checknumber(L, 3), 0, 2000);
    op.ink = opt_ink(L, 4, "color", Ink{Ink::Accent});
    op.width = clampf(opt_num(L, 4, "stroke", 0), 0, 20);
    r.building->ops.push_back(op);
    return 0;
}

int l_hud_graph(lua_State* L) {
    Runner& r = runner_of(L);
    current(L, r, "hud.graph");
    Frame& f = *r.building;
    Op op;
    op.kind = Op::Graph;
    op.x = (float)luaL_checknumber(L, 1);
    op.y = (float)luaL_checknumber(L, 2);
    op.w = (float)luaL_checknumber(L, 3);
    op.h = (float)luaL_checknumber(L, 4);
    luaL_checktype(L, 5, LUA_TTABLE);
    const int n = lua_objlen(L, 5);
    if (n > 4000) luaL_error(L, "hud.graph: up to 4000 values");
    if (f.values.size() + (size_t)n > 40000) luaL_error(L, "hud.graph: over 40000 values in one frame");
    op.first = (uint32_t)f.values.size();
    float lo = 1e30f, hi = -1e30f;
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 5, i);
        const float v = (float)lua_tonumber(L, -1);
        lua_pop(L, 1);
        f.values.push_back(v);
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
    op.count = (uint32_t)n;
    const int t = 6;
    if (field(L, t, "times")) {
        if (!lua_istable(L, -1) || lua_objlen(L, -1) != n) luaL_error(L, "hud.graph: times has one unix time per value");
        f.times.resize(f.values.size() - (size_t)n);   // aligned with values
        for (int i = 1; i <= n; ++i) {
            lua_rawgeti(L, -1, i);
            f.times.push_back(lua_tonumber(L, -1));
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        op.has_times = true;
    }
    if (n > 0 && hi <= lo) { lo -= 1; hi += 1; }
    const float pad = (hi - lo) * .08f;
    op.lo = (float)opt_num(L, t, "min", lo - pad);
    op.hi = (float)opt_num(L, t, "max", hi + pad);
    op.ink = opt_ink(L, t, "color", Ink{Ink::Accent});
    op.fill = opt_bool(L, t, "fill", true);
    op.width = clampf(opt_num(L, t, "width", 1.5), .5, 8);
    op.decimals = (int)std::clamp(opt_num(L, t, "decimals", 2), 0.0, 8.0);
    const std::string pre = opt_str(L, t, "prefix", "", 16), suf = opt_str(L, t, "suffix", "", 24);
    op.pre = add_text(L, f, pre, op.pre_len);
    op.suf = add_text(L, f, suf, op.suf_len);
    const std::string label = opt_str(L, t, "label", "", 60);
    op.str = add_text(L, f, label, op.str_len);
    const std::string change = opt_str(L, t, "change", "percent", 12);
    op.change = change == "difference" ? Op::Difference : change == "none" ? Op::NoChange : Op::Percent;
    f.ops.push_back(op);
    return 0;
}

// hud.marker(x, y, z, opts): a mark on the game screen at a world point.
int l_hud_marker(lua_State* L) {
    Runner& r = runner_of(L);
    Frame& f = frame_of(L, r, "hud.marker");
    if (f.markers.size() >= 256) luaL_error(L, "hud.marker: up to 256 a frame");
    script::Marker m;
    m.at = {(float)luaL_checknumber(L, 1), (float)luaL_checknumber(L, 2), (float)luaL_checknumber(L, 3)};
    if (!std::isfinite(m.at.x) || !std::isfinite(m.at.y) || !std::isfinite(m.at.z)) luaL_error(L, "hud.marker: not a position");
    const int t = 4;
    m.ink = opt_ink(L, t, "color", Ink{Ink::Accent});
    // icon: an ability or item by the game's name, or a hero by theirs.
    const std::string icon = opt_str(L, t, "icon", "", 64);
    if (!icon.empty()) {
        game::kit::Cell cell{};
        if (const game::kit::Ability* a = game::kit::ability(icon.c_str())) {
            cell = a->icon;
            m.picture = (a->flags & game::kit::Flag::Picture) != 0;
        } else if (const game::kit::Hero* h = game::kit::hero_named(icon.c_str())) {
            cell = h->icon;
            m.picture = true;
        } else {
            luaL_error(L, "hud.marker: no ability, item or hero is named \"%s\"", icon.c_str());
        }
        m.has_icon = true;
        m.icon[0] = cell.x, m.icon[1] = cell.y, m.icon[2] = cell.w, m.icon[3] = cell.h;
    }
    m.size = clampf(opt_num(L, t, "size", m.has_icon ? 12 : 4), 1, 40);
    const std::string shape = opt_str(L, t, "shape", "dot", 10);
    m.shape = shape == "diamond" ? script::Marker::Diamond : shape == "ring" ? script::Marker::Ring : script::Marker::Dot;
    m.lift = clampf(opt_num(L, t, "lift", 0), -2000, 2000);
    m.distance = opt_bool(L, t, "distance", false);
    m.str = add_text(L, f, opt_str(L, t, "text", "", 80), m.str_len);
    f.markers.push_back(m);
    return 0;
}

// hud.ring(x, y, z, radius, {color, width, fill, text}): a circle flat on the
// ground around a world point, e.g. an ability's radius.
int l_hud_ring(lua_State* L) {
    Runner& r = runner_of(L);
    Frame& f = frame_of(L, r, "hud.ring");
    if (f.rings.size() >= 64) luaL_error(L, "hud.ring: up to 64 a frame");
    script::Ring g;
    g.at = {(float)luaL_checknumber(L, 1), (float)luaL_checknumber(L, 2), (float)luaL_checknumber(L, 3)};
    g.radius = (float)luaL_checknumber(L, 4);
    if (!std::isfinite(g.at.x) || !std::isfinite(g.at.y) || !std::isfinite(g.at.z)) luaL_error(L, "hud.ring: not a position");
    if (!std::isfinite(g.radius) || g.radius <= 0 || g.radius > 20000) luaL_error(L, "hud.ring: a radius from 0 to 20000 units");
    const int t = 5;
    g.ink = opt_ink(L, t, "color", Ink{Ink::Accent});
    g.width = clampf(opt_num(L, t, "width", 2), 1, 8);
    g.fill = clampf(opt_num(L, t, "fill", 0), 0, 1);
    g.str = add_text(L, f, opt_str(L, t, "text", "", 80), g.str_len);
    f.rings.push_back(g);
    return 0;
}

// hud.visible(id) -> shown?; hud.visible(id, on) shows or hides it (its "On screen" switch).
int l_hud_visible(lua_State* L) {
    Runner& r = runner_of(L);
    need(L, Perm::DrawHud, "hud.visible");
    PanelSpot& s = *r.box->panels[(size_t)panel_index(L, r, 1, "hud.visible")];
    if (!lua_isnoneornil(L, 2)) s.shown->set(lua_toboolean(L, 2) != 0);
    lua_pushboolean(L, s.shown->get());
    return 1;
}

int l_hud_tip(lua_State* L) {
    Runner& r = runner_of(L);
    current(L, r, "hud.tip");
    Frame& f = *r.building;
    Op op;
    op.kind = Op::Tip;
    op.x = (float)luaL_checknumber(L, 1);
    op.y = (float)luaL_checknumber(L, 2);
    op.w = (float)luaL_checknumber(L, 3);
    op.h = (float)luaL_checknumber(L, 4);
    luaL_checktype(L, 5, LUA_TTABLE);
    op.str = add_text(L, f, opt_str(L, 5, "title", "", 80), op.str_len);
    op.first = (uint32_t)f.tips.size();
    if (field(L, 5, "rows")) {
        const int rows = lua_gettop(L);
        const int n = std::min(lua_objlen(L, rows), 16);
        for (int i = 1; i <= n; ++i) {
            lua_rawgeti(L, rows, i);
            const int row = lua_gettop(L);
            TipRow tr{};
            if (lua_istable(L, row)) {
                lua_rawgeti(L, row, 1);
                size_t ln = 0;
                const char* l = lua_isstring(L, -1) ? lua_tolstring(L, -1, &ln) : "";
                tr.label = add_text(L, f, {l, std::min<size_t>(ln, 60)}, tr.label_len);
                lua_pop(L, 1);
                lua_rawgeti(L, row, 2);
                size_t vn = 0;
                const char* v = lua_isstring(L, -1) ? lua_tolstring(L, -1, &vn) : "";
                tr.value = add_text(L, f, {v, std::min<size_t>(vn, 80)}, tr.value_len);
                lua_pop(L, 1);
                tr.ink = opt_ink(L, row, "color", Ink{Ink::Text});
                f.tips.push_back(tr);
            }
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    }
    op.count = (uint32_t)(f.tips.size() - op.first);
    f.ops.push_back(op);
    return 0;
}

// ---- notify ------------------------------------------------------------------------------------

int l_notify(lua_State* L) {
    Runner& r = runner_of(L);
    need(L, Perm::Notify, "notify");
    const std::string text = str_arg(L, 1, 100);
    const std::string kind = opt_str_arg(L, 2, 8);
    r.notify_tokens = std::min(5.0, r.notify_tokens + (r.clock - r.notify_at) / 2);
    r.notify_at = r.clock;
    if (r.notify_tokens < 1) {
        lua_pushboolean(L, false);   // dropped: too many too fast
        return 1;
    }
    r.notify_tokens -= 1;
    const notice::Kind k = kind == "good" ? notice::Kind::Good : kind == "warn" ? notice::Kind::Warn
                         : kind == "bad"  ? notice::Kind::Bad  : notice::Kind::Info;
    notice::post(k, "%s: %s", r.name.c_str(), text.c_str());
    lua_pushboolean(L, true);
    return 1;
}

// ---- chat ----------------------------------------------------------------------------------------

// chat.say(text) / chat.team(text): one line to everyone or to your team,
// sent as you (game/chat cleans it into one `say`). False when it's dropped:
// the bucket is empty, chat isn't usable, the line is empty or the queue is
// full.
int chat_line(lua_State* L, bool team, const char* fn) {
    Runner& r = runner_of(L);
    need(L, Perm::ChatSend, fn);
    const std::string text = str_arg(L, 1, 512);
    r.chat_tokens = std::min(3.0, r.chat_tokens + (r.clock - r.chat_at) / 5);
    r.chat_at = r.clock;
    if (r.chat_tokens < 1 || !game::chat::post(team, text)) {
        lua_pushboolean(L, false);
        return 1;
    }
    r.chat_tokens -= 1;
    lua_pushboolean(L, true);
    return 1;
}
int l_chat_say(lua_State* L) { return chat_line(L, false, "chat.say"); }
int l_chat_team(lua_State* L) { return chat_line(L, true, "chat.team"); }

int l_chat_ready(lua_State* L) {
    need(L, Perm::ChatSend, "chat.ready");
    lua_pushboolean(L, game::chat::usable());
    return 1;
}

// ---- net -----------------------------------------------------------------------------------------

int l_net_get(lua_State* L) {
    Runner& r = runner_of(L);
    need(L, Perm::NetGet, "net.get");
    size_t n = 0;
    const char* url = luaL_checklstring(L, 1, &n);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    std::string host, path, error;
    if (n > 2048 || !net::parse_url({url, n}, host, path, error))
        luaL_error(L, "net.get: %s", n > 2048 ? "the address is over 2048 bytes" : error.c_str());
    if (!r.header.allows_host(host))
        luaL_error(L, "net.get: %s isn't one of its hosts: add  --@permission net.get %s  to the header", host.c_str(), host.c_str());
    if (r.net_waiting.size() + (size_t)net::pending(r.net_owner) >= 8)
        luaL_error(L, "net.get: 8 requests are already waiting");
    lua_pushvalue(L, 2);
    const uint64_t id = r.next_request++;
    r.net_callbacks[id] = lua_ref(L, -1);
    lua_pop(L, 1);
    r.net_waiting.push_back({id, host, path});
    return 0;
}

// ---- game ------------------------------------------------------------------------------------------

void push_player(lua_State* L, const game::players::Player& p) {
    lua_createtable(L, 0, 24);
    auto num = [&](const char* k, double v) { lua_pushnumber(L, v); lua_setfield(L, -2, k); };
    auto flag = [&](const char* k, bool v) { lua_pushboolean(L, v); lua_setfield(L, -2, k); };
    lua_pushstring(L, p.name);
    lua_setfield(L, -2, "name");
    char id[24];
    snprintf(id, sizeof id, "%llu", (unsigned long long)p.steam_id);
    lua_pushstring(L, id);
    lua_setfield(L, -2, "steam_id");
    if (p.hero) {
        lua_pushstring(L, p.hero->name);
        lua_setfield(L, -2, "hero");
    }
    flag("bot", p.steam_id == 0 && !p.relay);
    flag("me", p.local);
    flag("relay", p.relay);
    flag("connected", p.connected);
    flag("playing", p.playing);
    flag("alive", p.alive);
    flag("watching_you", p.watching_you);
    num("team", p.team);
    num("level", p.level);
    num("souls", p.souls);
    num("kills", p.kills);
    num("deaths", p.deaths);
    num("assists", p.assists);
    num("last_hits", p.last_hits);
    num("denies", p.denies);
    num("hero_damage", p.hero_damage);
    num("objective_damage", p.objective_damage);
    num("healing", p.healing);
}

int l_game_players(lua_State* L) {
    need(L, Perm::GamePlayers, "game.players");
    const auto& s = game::players::acquire_for_scripts();
    lua_createtable(L, s.count, 0);
    for (int i = 0; i < s.count; ++i) {
        push_player(L, s.player[i]);
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

int l_game_me(lua_State* L) {
    need(L, Perm::GamePlayers, "game.me");
    const auto& s = game::players::acquire_for_scripts();
    for (int i = 0; i < s.count; ++i)
        if (s.player[i].local) {
            push_player(L, s.player[i]);
            return 1;
        }
    lua_pushnil(L);
    return 1;
}

int l_game_phase(lua_State* L) {
    need(L, Perm::GamePlayers, "game.phase");
    lua_pushstring(L, game::players::acquire_for_scripts().match.phase);
    return 1;
}

int l_game_match(lua_State* L) {
    need(L, Perm::GamePlayers, "game.match");
    const auto m = game::players::acquire_for_scripts().match;
    if (!m.phase) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 3);
    lua_pushstring(L, m.phase);
    lua_setfield(L, -2, "phase");
    if (m.paused >= 0) {
        lua_pushboolean(L, m.paused);
        lua_setfield(L, -2, "paused");
    }
    if (m.winning_team) {
        lua_pushinteger(L, m.winning_team);
        lua_setfield(L, -2, "winning_team");
    }
    return 1;
}

int l_steam_name(lua_State* L) {
    need(L, Perm::SteamName, "steam.name");
    char name[256]{};
    if (steam::read_name(name)) lua_pushstring(L, name);
    else lua_pushnil(L);
    return 1;
}

int l_steam_set_name(lua_State* L) {
    need(L, Perm::SteamName, "steam.set_name");
    size_t n = 0;
    const char* text = luaL_checklstring(L, 1, &n);
    const char* error = steam::set_name({text, n});
    lua_pushboolean(L, !error);
    if (!error) return 1;
    lua_pushstring(L, error);
    return 2;
}

int l_game_in_match(lua_State* L) {
    need(L, Perm::GamePlayers, "game.in_match");
    const auto& s = game::players::acquire_for_scripts();
    bool you = false;
    for (int i = 0; i < s.count; ++i) you |= s.player[i].local;
    lua_pushboolean(L, you);
    return 1;
}

void set_num(lua_State* L, const char* k, double v) { lua_pushnumber(L, v); lua_setfield(L, -2, k); }
void set_flag(lua_State* L, const char* k, bool v) { lua_pushboolean(L, v); lua_setfield(L, -2, k); }
void set_str(lua_State* L, const char* k, const char* v) { lua_pushstring(L, v); lua_setfield(L, -2, k); }
void set_pos(lua_State* L, V3 p) { set_num(L, "x", p.x); set_num(L, "y", p.y); set_num(L, "z", p.z); }
// The top of its collision box above its origin; left out when its bounds
// couldn't be read.
void set_height(lua_State* L, V3 mins, V3 maxs) {
    if (maxs.z > mins.z && maxs.z > 0) set_num(L, "height", maxs.z);
}

// game.view(): where you are and look, or nil outside a match. Cheap: for
// on_draw, where game.world() would build every table 30 times a second.
int l_game_view(lua_State* L) {
    need(L, Perm::GameWorld, "game.view");
    game::world::want_scripts();
    const game::World& w = game::world::for_scripts();
    if (!w.in_match || !w.local.valid) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 5);
    set_pos(L, w.local.origin);
    set_num(L, "yaw", w.local.yaw);
    set_num(L, "pitch", w.local.pitch);
    return 1;
}

// A hero's stats (game.stats) as the `stats` field of the table on top:
// every stat the calculator gave and the barrier left. Left out until the
// snapshot has the hero.
void set_stats(lua_State* L, const game::properties::Snapshot* snap, uint32_t pawn) {
    const game::properties::HeroStats* s = snap ? snap->stats_of(pawn) : nullptr;
    if (!s) return;
    lua_createtable(L, 0, game::stats::kForScriptsCount + 1);
    for (int i = 0; i < game::stats::kForScriptsCount; ++i)
        if (s->known & (1u << i)) set_num(L, game::stats::kForScripts[i].key, s->value[i]);
    if (s->has_barrier) set_num(L, "barrier", s->barrier);
    lua_setfield(L, -2, "stats");
}

// What your own spirit hits on `h` measured (game/hits) as the
// `spirit_taken` field of the table on top: the newest within kTakenWithin
// seconds that still describes it. Left out otherwise.
constexpr double kTakenWithin = 10;
void set_taken(lua_State* L, const game::Hero& h, const game::LocalPlayer& me) {
    if (!me.valid || !h.handle) return;
    const double t = now();
    game::hits::Taken k;
    if (!game::hits::taken(game::hits::index_of(h.handle), game::hits::index_of(me.pawn), t, kTakenWithin, k) ||
        !game::hits::still_applies(k, h))
        return;
    lua_createtable(L, 0, 5);
    set_num(L, "multiplier", k.multiplier);
    set_num(L, "health", k.health_before);
    set_num(L, "age", t - k.time);
    set_num(L, "hits", k.hits);
    set_num(L, "agree", k.agree);
    lua_setfield(L, -2, "spirit_taken");
}

// Whether an ability hit that takes all of `h`'s health kills them
// (game/survival.h) as the `survival` field of the table on top.
void set_survival(lua_State* L, const game::Hero& h, float clock) {
    const game::Saves s = game::saves(h, game::ents::from_handle(h.handle), clock);
    const game::Survival v = game::survival(h, game::HitKind::Spirit, s);
    lua_createtable(L, 0, 2);
    set_str(L, "fate", game::fate_name(v.fate));
    if (v.why && v.why[0]) set_str(L, "why", v.why);
    lua_setfield(L, -2, "survival");
}

// The fate set_survival named; Unknown for anything else.
game::Fate fate_named(const char* name) {
    for (game::Fate k : {game::Fate::Dies, game::Fate::CantDie, game::Fate::Saved})
        if (name && !strcmp(name, game::fate_name(k))) return k;
    return game::Fate::Unknown;
}

// The shop items a hero holds (game.stats) as the `items` field of the table
// on top: each its game name, shop name, slot, tier, price and whether it's
// pressed. Left out while they couldn't be read.
void set_items(lua_State* L, const game::Hero* h) {
    if (!h || h->items < 0) return;
    lua_createtable(L, h->items, 0);
    int n = 0;
    for (int i = 0; i < h->items && i < game::Hero::kMaxItems; ++i) {
        const game::items::Item* it = game::items::by_id(h->item[i]);
        if (!it) continue;
        lua_createtable(L, 0, 7);
        set_str(L, "id", it->name);
        set_str(L, "name", it->display[0] ? it->display : it->name);
        set_str(L, "slot", game::items::slot_name(it->slot));
        set_num(L, "tier", it->tier);
        if (it->broker_tier) set_num(L, "broker_tier", it->broker_tier);
        set_num(L, "cost", it->cost);
        set_flag(L, "active", it->active);
        lua_rawseti(L, -2, ++n);
    }
    lua_setfield(L, -2, "items");
}

// game.world(): nil outside a match; else you, the other heroes, the crates
// and the Sinner's Sacrifices, from the world snapshot (game/world.h). With
// game.stats, you and each hero carry `stats`.
int l_game_world(lua_State* L) {
    need(L, Perm::GameWorld, "game.world");
    game::world::want_scripts();
    game::roster::want(game::roster::Kind::Crate);
    game::roster::want(game::roster::Kind::Sinner);
    const game::World& w = game::world::for_scripts();
    if (!w.in_match || !w.local.valid) {
        lua_pushnil(L);
        return 1;
    }
    const game::properties::Snapshot* snap = nullptr;
    if (runner_of(L).header.has(Perm::GameStats)) {
        game::properties::want_stats();
        snap = &game::properties::for_scripts();
    }
    lua_createtable(L, 0, 4);

    const game::LocalPlayer& me = w.local;
    lua_createtable(L, 0, 10);
    set_pos(L, me.origin);
    set_num(L, "yaw", me.yaw);
    set_num(L, "pitch", me.pitch);
    set_num(L, "team", me.team);
    set_num(L, "health", me.health);
    set_num(L, "max_health", me.max_health);
    if (me.hero[0]) set_str(L, "hero", me.hero);
    if (snap) {
        set_stats(L, snap, me.pawn);
        const game::Hero* mine = nullptr;
        for (int i = 0; i < w.heroes && !mine; ++i)
            if (w.hero[i].handle == me.pawn) mine = &w.hero[i];
        set_items(L, mine);
    }
    lua_setfield(L, -2, "me");

    lua_createtable(L, w.heroes, 0);
    for (int i = 0; i < w.heroes; ++i) {
        const game::Hero& h = w.hero[i];
        lua_createtable(L, 0, 12);
        set_str(L, "name", h.name);
        set_str(L, "player", h.player);
        set_num(L, "team", h.team);
        set_flag(L, "enemy", h.enemy);
        set_flag(L, "alive", h.alive);
        set_flag(L, "dormant", h.dormant);
        set_pos(L, h.origin);
        set_height(L, h.mins, h.maxs);
        set_num(L, "health", h.health);
        set_num(L, "max_health", h.max_health);
        if (snap) {
            set_stats(L, snap, h.handle);
            set_items(L, &h);
            if (h.enemy) {
                set_taken(L, h, me);
                set_survival(L, h, w.clock);
            }
        }
        lua_rawseti(L, -2, i + 1);
    }
    lua_setfield(L, -2, "heroes");

    int crates = 0, sinners = 0;
    for (int i = 0; i < w.units; ++i) {
        crates += w.unit[i].kind == game::UnitKind::Crate;
        sinners += w.unit[i].kind == game::UnitKind::Sinner;
    }
    lua_createtable(L, crates, 0);
    for (int i = 0, n = 0; i < w.units; ++i) {
        const game::Unit& u = w.unit[i];
        if (u.kind != game::UnitKind::Crate) continue;
        lua_createtable(L, 0, 9);
        set_pos(L, u.origin);
        set_height(L, u.mins, u.maxs);
        set_num(L, "health", u.health);
        set_num(L, "max_health", u.max_health);
        set_flag(L, "alive", u.alive);
        set_flag(L, "dormant", u.dormant);
        static constexpr const char* kKinds[] = {"crate", "hideout", "parade", "troll"};
        set_str(L, "kind", kKinds[u.variant < 4 ? u.variant : 0]);
        lua_rawseti(L, -2, ++n);
    }
    lua_setfield(L, -2, "crates");
    lua_createtable(L, sinners, 0);
    for (int i = 0, n = 0; i < w.units; ++i) {
        const game::Unit& u = w.unit[i];
        if (u.kind != game::UnitKind::Sinner) continue;
        lua_createtable(L, 0, 10);
        set_pos(L, u.origin);
        set_height(L, u.mins, u.maxs);
        set_num(L, "health", u.health);
        set_num(L, "max_health", u.max_health);
        set_flag(L, "alive", u.alive);
        set_flag(L, "dormant", u.dormant);
        set_flag(L, "hideout", u.variant == game::roster::kHideout);
        set_num(L, "state", u.state);
        set_num(L, "souls_per_hit", u.souls_per_hit);
        lua_rawseti(L, -2, ++n);
    }
    lua_setfield(L, -2, "sinners");
    return 1;
}

// t.stats[key] as a finite number.
bool stat_of(lua_State* L, int t, const char* key, float& out) {
    if (lua_type(L, t) != LUA_TTABLE) return false;
    lua_getfield(L, t, "stats");
    bool ok = false;
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, key);
        if (lua_type(L, -1) == LUA_TNUMBER) {
            out = (float)lua_tonumber(L, -1);
            ok = std::isfinite(out);
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return ok;
}

// t.spirit_taken.multiplier, when every measured hit in it agrees.
bool taken_of(lua_State* L, int t, float& out) {
    if (lua_type(L, t) != LUA_TTABLE) return false;
    lua_getfield(L, t, "spirit_taken");
    bool ok = false;
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, "multiplier");
        lua_getfield(L, -2, "hits");
        lua_getfield(L, -3, "agree");
        if (lua_type(L, -3) == LUA_TNUMBER && lua_type(L, -2) == LUA_TNUMBER && lua_type(L, -1) == LUA_TNUMBER) {
            out = (float)lua_tonumber(L, -3);
            ok = std::isfinite(out) && out >= 0 && lua_tonumber(L, -2) >= 1 && lua_tonumber(L, -1) == lua_tonumber(L, -2);
        }
        lua_pop(L, 3);
    }
    lua_pop(L, 1);
    return ok;
}

// game.spirit_hit(amount, target, caster?): `amount` of spirit damage from
// `caster` (you, when left out) as it reaches `target`'s health: the
// caster's spirit damage, then the target's spirit resist, then its barrier
// (game/damage.h). Both are game.world() entries with their stats. The
// target's measured spirit_taken, when it has one that agrees, stands in for
// its spirit resist. nil when a stat it needs is unknown. Report the inputs
// used with the result, and the target's survival: `kills` only when
// nothing keeps them alive.
int l_game_spirit_hit(lua_State* L) {
    need(L, Perm::GameStats, "game.spirit_hit");
    const double amount = luaL_checknumber(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    float resist = 0, barrier = 0, out_pct = 0, taken = 0;
    const bool measured = taken_of(L, 2, taken);
    if (measured) resist = (1 - taken) * 100;
    bool known = std::isfinite((float)amount) && (measured || stat_of(L, 2, "spirit_resist", resist)) &&
                 stat_of(L, 2, "barrier", barrier);
    if (lua_isnoneornil(L, 3)) {
        game::properties::want_stats();
        const game::World& w = game::world::for_scripts();
        const game::properties::HeroStats* me =
            w.in_match && w.local.valid ? game::properties::for_scripts().stats_of(w.local.pawn) : nullptr;
        int k = 0;
        while (k < game::stats::kForScriptsCount && strcmp(game::stats::kForScripts[k].key, "spirit_damage")) ++k;
        known = known && me && k < game::stats::kForScriptsCount && (me->known & (1u << k));
        if (known) out_pct = me->value[k];
    } else {
        luaL_checktype(L, 3, LUA_TTABLE);
        known = known && stat_of(L, 3, "spirit_damage", out_pct);
    }
    lua_getfield(L, 2, "health");
    const bool has_health = lua_type(L, -1) == LUA_TNUMBER;
    const double health = has_health ? lua_tonumber(L, -1) : 0;
    lua_pop(L, 1);
    if (!known || !std::isfinite(out_pct)) {
        lua_pushnil(L);
        return 1;
    }
    const game::SpiritHit h = game::spirit_hit((float)amount, out_pct, resist, barrier);
    if (!std::isfinite(h.dealt)) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 9);
    set_str(L, "source", measured ? "measured" : "stats");
    set_num(L, "spirit_resist", h.resist);
    set_num(L, "barrier", h.barrier);
    set_num(L, "absorbed", std::min(h.barrier, h.dealt));
    set_num(L, "dealt", h.dealt);
    set_num(L, "to_health", h.to_health);
    // The target's survival from game.world(), copied over: whether reaching
    // their health kills them at all.
    game::Fate fate = game::Fate::Unknown;
    lua_getfield(L, 2, "survival");
    const bool read = lua_istable(L, -1);
    if (read) {
        lua_getfield(L, -1, "fate");
        fate = fate_named(lua_tostring(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, -1, "why");
        if (lua_type(L, -1) == LUA_TSTRING) lua_setfield(L, -3, "why");   // result.why
        else lua_pop(L, 1);
    }
    lua_pop(L, 1);
    if (!read) set_str(L, "why", "their survival isn't read");
    set_str(L, "fate", game::fate_name(fate));
    // Kills: reaches their health and nothing keeps them alive. Left out
    // while either isn't known.
    if (has_health && std::isfinite(health)) {
        const bool reaches = h.to_health >= health;
        if (!reaches || fate == game::Fate::CantDie || fate == game::Fate::Saved) set_flag(L, "kills", false);
        else if (fate == game::Fate::Dies) set_flag(L, "kills", true);
    }
    return 1;
}

// game.abilities(): nil outside a match; else one entry per hero, with where
// they are and their four slots: what sits there, its cooldown and charges,
// and (when the client has the ability itself) every number its VData lists,
// each with where it came from (game/properties.h).
int l_game_abilities(lua_State* L) {
    need(L, Perm::GameAbilities, "game.abilities");
    game::world::want_scripts();
    game::properties::want();
    game::orders::want();
    const game::World& w = game::world::for_scripts();
    const game::properties::Snapshot& values = game::properties::for_scripts();
    const game::orders::Yours& yours = game::orders::for_scripts();
    if (!w.in_match || !w.local.valid) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, w.heroes, 0);
    for (int i = 0; i < w.heroes; ++i) {
        const game::Hero& h = w.hero[i];
        lua_createtable(L, 0, 12);
        set_str(L, "hero", h.name);
        set_str(L, "player", h.player);
        set_num(L, "team", h.team);
        set_flag(L, "enemy", h.enemy);
        const bool me = h.handle == w.local.pawn;
        set_flag(L, "me", me);
        set_flag(L, "alive", h.alive);
        set_flag(L, "dormant", h.dormant);
        set_pos(L, h.origin);
        lua_createtable(L, 4, 0);
        int n = 0;
        for (int s = 0; s < 4; ++s) {
            const game::abilities::Slot& sl = h.slot[s];
            if (!sl.kit && !sl.handle) continue;
            lua_createtable(L, 0, 9);
            set_num(L, "slot", s + 1);
            if (sl.kit) {
                set_str(L, "id", sl.kit->id);
                set_str(L, "name", sl.kit->name);
            }
            set_flag(L, "locked", sl.locked);
            // Yours: the game's own cast check, every requirement it has;
            // anyone else's: the cooldown alone.
            const int code = me && yours.time > 0 && now() - yours.time <= 1 && yours.handle[s] == sl.handle && sl.handle
                                 ? yours.code[s]
                                 : game::orders::kUnknown;
            if (code != game::orders::kUnknown) {
                char why[48];
                set_flag(L, "ready", code == game::orders::kSuccess);
                if (code != game::orders::kSuccess) set_str(L, "why", game::orders::words(code, why, sizeof why));
            }
            if (sl.known) {
                const float left = sl.remaining(w.clock);
                if (code == game::orders::kUnknown) set_flag(L, "ready", !sl.locked && left <= 0);
                set_num(L, "cooldown", left);
            }
            if (sl.charges >= 0) set_num(L, "charges", sl.charges);
            const game::properties::AbilityValues* a =
                sl.handle ? values.find(sl.handle)
                          : sl.kit ? values.find(h.handle, game::properties::ability_id(sl.kit->id)) : nullptr;
            if (a) {
                lua_createtable(L, 0, a->n);
                for (int k = 0; k < a->n; ++k) {
                    const game::properties::Named& v = a->value[k];
                    if (v.source == game::properties::Source::None) continue;
                    lua_createtable(L, 0, 4);
                    set_num(L, "value", v.value);
                    if (v.has_base) set_num(L, "base", v.base);
                    set_str(L, "source", game::properties::source_name(v.source));
                    set_flag(L, "current", v.source == game::properties::Source::Live ||
                                               v.source == game::properties::Source::Client ||
                                               v.source == game::properties::Source::Formula);
                    lua_setfield(L, -2, v.name);
                }
                lua_setfield(L, -2, "values");
            }
            lua_rawseti(L, -2, ++n);
        }
        lua_setfield(L, -2, "abilities");
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

// ---- store -----------------------------------------------------------------------------------------

Store& store_of(lua_State* L, const char* fn) {
    need(L, Perm::Store, fn);
    Runner& r = runner_of(L);
    if (!r.store) luaL_error(L, "%s: the store isn't open", fn);
    return *r.store;
}

int l_store_get(lua_State* L) {
    Store& s = store_of(L, "store.get");
    const nlohmann::json* v = s.get(luaL_checkstring(L, 1));
    if (v) push_json(L, *v);
    else lua_pushnil(L);
    return 1;
}

int l_store_set(lua_State* L) {
    Store& s = store_of(L, "store.set");
    const std::string key = luaL_checkstring(L, 1);
    nlohmann::json j;
    std::string error;
    if (!to_json(L, 2, j, error) || !s.set(key, std::move(j), error)) luaL_error(L, "store.set: %s", error.c_str());
    return 0;
}

int l_store_keys(lua_State* L) {
    Store& s = store_of(L, "store.keys");
    const auto keys = s.keys();
    lua_createtable(L, (int)keys.size(), 0);
    for (size_t i = 0; i < keys.size(); ++i) {
        lua_pushlstring(L, keys[i].data(), keys[i].size());
        lua_rawseti(L, -2, (int)i + 1);
    }
    return 1;
}

int l_store_append(lua_State* L) {
    Store& s = store_of(L, "store.append");
    const std::string log = luaL_checkstring(L, 1);
    nlohmann::json j;
    std::string error;
    if (!to_json(L, 2, j, error) || !s.append(log, j, error)) luaL_error(L, "store.append: %s", error.c_str());
    return 0;
}

int l_store_tail(lua_State* L) {
    Store& s = store_of(L, "store.tail");
    const std::string log = luaL_checkstring(L, 1);
    const int n = std::clamp((int)luaL_optnumber(L, 2, 20), 0, 1000);
    std::vector<nlohmann::json> rows;
    std::string error;
    if (!s.tail(log, n, rows, error)) luaL_error(L, "store.tail: %s", error.c_str());
    lua_createtable(L, (int)rows.size(), 0);
    for (size_t i = 0; i < rows.size(); ++i) {
        push_json(L, rows[i]);
        lua_rawseti(L, -2, (int)i + 1);
    }
    return 1;
}

// ---- timer ---------------------------------------------------------------------------------------

int add_timer(lua_State* L, bool repeat) {
    Runner& r = runner_of(L);
    const double s = luaL_checknumber(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    if (!(s >= 0) || s > 86400 * 7) luaL_error(L, "timer: 0 seconds to a week");
    if (repeat && s < .05) luaL_error(L, "timer.every: at least 0.05 s (use on_tick for faster)");
    if (r.timers.size() >= 64) luaL_error(L, "timer: up to 64 at once");
    lua_pushvalue(L, 2);
    const int ref = lua_ref(L, -1);
    lua_pop(L, 1);
    const uint64_t id = r.next_timer++;
    r.timers[id] = {r.clock + s, repeat ? s : 0, ref};
    lua_pushnumber(L, (double)id);
    return 1;
}
int l_timer_after(lua_State* L) { return add_timer(L, false); }
int l_timer_every(lua_State* L) { return add_timer(L, true); }
int l_timer_cancel(lua_State* L) {
    Runner& r = runner_of(L);
    auto it = r.timers.find((uint64_t)luaL_checknumber(L, 1));
    if (it != r.timers.end()) {
        lua_unref(L, it->second.ref);
        r.timers.erase(it);
    }
    return 0;
}

// ---- color ---------------------------------------------------------------------------------------

Color check_fixed(lua_State* L, int idx, const char* fn) {
    Ink ink;
    size_t n = 0;
    const char* s = luaL_checklstring(L, idx, &n);
    if (!parse_ink({s, n}, ink) || ink.theme != Ink::Fixed) luaL_error(L, "%s: colours here are \"#rrggbb\" or \"#rrggbbaa\"", fn);
    return ink.rgba;
}

int l_color_rgb(lua_State* L) {
    auto ch = [&](int i, double def) { return (float)std::clamp(luaL_optnumber(L, i, def), 0.0, 255.0) / 255.f; };
    const std::string h = hex({ch(1, 0), ch(2, 0), ch(3, 0), ch(4, 255)});
    lua_pushlstring(L, h.data(), h.size());
    return 1;
}

int l_color_mix(lua_State* L) {
    const Color a = check_fixed(L, 1, "color.mix"), b = check_fixed(L, 2, "color.mix");
    const std::string h = hex(mix(a, b, (float)luaL_checknumber(L, 3)));
    lua_pushlstring(L, h.data(), h.size());
    return 1;
}

int l_color_alpha(lua_State* L) {
    Color c = check_fixed(L, 1, "color.alpha");
    c.a = (float)std::clamp(luaL_checknumber(L, 2), 0.0, 1.0);
    const std::string h = hex(c);
    lua_pushlstring(L, h.data(), h.size());
    return 1;
}

// ---- registration ------------------------------------------------------------------------------

void lib(lua_State* L, const char* name, std::initializer_list<luaL_Reg> fns) {
    lua_createtable(L, 0, (int)fns.size());
    for (const luaL_Reg& f : fns) {
        lua_pushcfunction(L, f.func, f.name);
        lua_setfield(L, -2, f.name);
    }
    lua_setglobal(L, name);
}

} // namespace

void install_api(Runner& r) {
    lua_State* L = r.vm->main();
    lua_pushcfunction(L, l_print, "print");
    lua_setglobal(L, "print");
    lib(L, "time", {{"now", l_time_now}, {"unix", l_time_unix}, {"date", l_time_date}});
    lib(L, "fmt", {{"number", l_fmt_number}, {"compact", l_fmt_compact}, {"percent", l_fmt_percent},
                   {"ago", l_fmt_ago}, {"duration", l_fmt_duration}, {"distance", l_fmt_distance}});
    lib(L, "json", {{"encode", l_json_encode}, {"decode", l_json_decode}});
    lib(L, "ui", {{"window", l_ui_window}, {"log", l_ui_log}, {"card", l_ui_card}, {"note", l_ui_note}, {"toggle", l_ui_toggle}, {"slider", l_ui_slider},
                  {"choice", l_ui_choice}, {"color", l_ui_color}, {"input", l_ui_input}, {"key", l_ui_key},
                  {"button", l_ui_button}, {"stat", l_ui_stat}, {"get", l_ui_get}, {"set", l_ui_set}});
    lib(L, "timer", {{"after", l_timer_after}, {"every", l_timer_every}, {"cancel", l_timer_cancel}});
    lib(L, "color", {{"rgb", l_color_rgb}, {"mix", l_color_mix}, {"alpha", l_color_alpha}});
    lib(L, "hud", {{"panel", l_hud_panel}, {"list", l_hud_list}, {"begin", l_hud_begin}, {"rows", l_hud_rows},
                   {"pulse", l_hud_pulse}, {"text", l_hud_text}, {"rect", l_hud_rect}, {"line", l_hud_line},
                   {"circle", l_hud_circle}, {"graph", l_hud_graph}, {"tip", l_hud_tip}, {"visible", l_hud_visible},
                   {"marker", l_hud_marker}, {"ring", l_hud_ring}, {"text_width", l_hud_text_width},
                   {"font_height", l_hud_font_height}});
    lua_pushcfunction(L, l_notify, "notify");
    lua_setglobal(L, "notify");
    lib(L, "net", {{"get", l_net_get}});
    lib(L, "steam", {{"name", l_steam_name}, {"set_name", l_steam_set_name}});
    lib(L, "chat", {{"say", l_chat_say}, {"team", l_chat_team}, {"ready", l_chat_ready}});
    lib(L, "game", {{"players", l_game_players}, {"me", l_game_me}, {"in_match", l_game_in_match}, {"phase", l_game_phase},
                    {"match", l_game_match}, {"world", l_game_world},
                    {"view", l_game_view}, {"abilities", l_game_abilities}, {"spirit_hit", l_game_spirit_hit}});
    lib(L, "store", {{"get", l_store_get}, {"set", l_store_set}, {"keys", l_store_keys}, {"append", l_store_append},
                     {"tail", l_store_tail}});
    // Who it is: script.name, script.file.
    lua_createtable(L, 0, 2);
    lua_pushstring(L, r.name.c_str());
    lua_setfield(L, -2, "name");
    lua_pushstring(L, r.file.c_str());
    lua_setfield(L, -2, "file");
    lua_setglobal(L, "script");
}

// Shared with the HUD's graph readout.
std::string format_number(double v, int decimals) { return group(v, decimals); }

void set_text_metrics(std::shared_ptr<const TextMetrics> m) { g_metrics.store(std::move(m)); }

std::string format_distance(double units) {
    const double m = std::fabs(units) / kUnitsPerMetre;
    char buf[32];
    // 9.96 m rounds to "10.0": it is shown as "10 m", as 10 is.
    if (std::round(m * 10) < 100) snprintf(buf, sizeof buf, "%.1f m", m);
    else snprintf(buf, sizeof buf, "%s m", group(m, 0).c_str());
    return buf;
}

} // namespace gk::script
