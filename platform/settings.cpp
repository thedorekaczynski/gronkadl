#include "platform/settings.h"
#include "core/log.h"
#include <windows.h>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace gk::cfg {

namespace {
// Head and tail of the registry, constant-initialised so settings in any
// translation unit can register during static initialisation.
constinit Var* g_first = nullptr;
constinit Var* g_last = nullptr;
constinit int g_count = 0;

bool iequal(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return false;
    return true;
}
std::string_view trim(std::string_view s) {
    while (!s.empty() && isspace((unsigned char)s.front())) s.remove_prefix(1);
    while (!s.empty() && isspace((unsigned char)s.back())) s.remove_suffix(1);
    return s;
}
bool to_double(std::string_view s, double* out) {
    char buf[64];
    s = trim(s);
    if (s.empty() || s.size() >= sizeof buf) return false;
    memcpy(buf, s.data(), s.size()); buf[s.size()] = 0;
    char* end = nullptr;
    const double v = strtod(buf, &end);
    if (end == buf || !std::isfinite(v)) return false;
    *out = v;
    return true;
}
} // namespace

Var::Var(Type type, const char* path, const char* label, const char* help, uint8_t flags)
    : type_(type), flags_(flags), path_(path), label_(label), help_(help ? help : "") {
    if (flags & Detached) return;
    for (Var* v = g_first; v; v = v->next_)
        if (!strcmp(v->path_, path)) GK_ERROR("setting path \"%s\" is declared twice", path);
    if (g_last) g_last->next_ = this; else g_first = this;
    g_last = this;
    ++g_count;
}
Var* Var::first() { return g_first; }
int Var::count() { return g_count; }
Var* Var::find(std::string_view path) {
    for (Var* v = g_first; v; v = v->next_) if (path == v->path_) return v;
    return nullptr;
}

// ---- Bool ----
void Bool::format(char* out, size_t n) const { snprintf(out, n, "%s", v_ ? "On" : "Off"); }
void Bool::format_default(char* out, size_t n) const { snprintf(out, n, "%s", def_ ? "On" : "Off"); }
void Bool::format_value(double v, char* out, size_t n) const { snprintf(out, n, "%s", v != 0 ? "On" : "Off"); }
bool Bool::parse(std::string_view s) {
    s = trim(s);
    if (iequal(s, "on") || iequal(s, "true") || s == "1") { set(true); return true; }
    if (iequal(s, "off") || iequal(s, "false") || s == "0") { set(false); return true; }
    return false;
}

// ---- Int ----
void Int::format(char* out, size_t n) const { snprintf(out, n, opts.fmt, v_); }
void Int::format_default(char* out, size_t n) const { snprintf(out, n, opts.fmt, def_); }
void Int::format_value(double v, char* out, size_t n) const { snprintf(out, n, opts.fmt, clamp(from_number(v))); }
bool Int::parse(std::string_view s) {
    double d;
    if (!to_double(s, &d)) return false;
    set(clamp((int)std::lround(d)));
    return true;
}

// ---- Float ----
float Float::clamp(float v) const {
    if (!std::isfinite(v)) return def_;
    if (opts.step > 0) v = std::round(v / opts.step) * opts.step;
    return v < opts.lo ? opts.lo : v > opts.hi ? opts.hi : v;
}
void Float::format(char* out, size_t n) const {
    if (opts.zero && v_ == 0) snprintf(out, n, "%s", opts.zero);
    else snprintf(out, n, opts.fmt, v_);
}
void Float::format_default(char* out, size_t n) const {
    if (opts.zero && def_ == 0) snprintf(out, n, "%s", opts.zero);
    else snprintf(out, n, opts.fmt, def_);
}
void Float::format_value(double v, char* out, size_t n) const {
    const float f = clamp((float)v);
    if (opts.zero && f == 0) snprintf(out, n, "%s", opts.zero);
    else snprintf(out, n, opts.fmt, f);
}
bool Float::parse(std::string_view s) {
    if (opts.zero && trim(s) == opts.zero) { set(clamp(0)); return true; }
    double d;
    if (!to_double(s, &d)) return false;
    set(clamp((float)d));
    return true;
}

// ---- Choice ----
Choice::Choice(const char* path, const char* label, int def, std::initializer_list<const char*> list,
               const char* help, uint8_t flags)
    : Held(path, label, def, help, flags) {
    for (const char* s : list) if (count < kMax) names[count++] = s;
    v_ = def_ = clamp(def);
}
Choice::Choice(const char* path, const char* label, int def, const char* const* list, int n, const char* help,
               uint8_t flags)
    : Held(path, label, def, help, flags) {
    for (int i = 0; i < n && list && count < kMax; ++i) names[count++] = list[i];
    v_ = def_ = clamp(def);
}
void Choice::format(char* out, size_t n) const { snprintf(out, n, "%s", name(v_)); }
void Choice::format_value(double v, char* out, size_t n) const { snprintf(out, n, "%s", name(clamp(from_number(v)))); }
void Choice::format_default(char* out, size_t n) const { snprintf(out, n, "%s", name(def_)); }
bool Choice::parse(std::string_view s) {
    s = trim(s);
    for (int i = 0; i < count; ++i) if (iequal(s, names[i])) { set(i); return true; }
    double d;
    if (to_double(s, &d) && d >= 0 && d < count) { set((int)d); return true; }
    return false;
}

// ---- Color ----
namespace {
void hex(const gk::Color& c, char* out, size_t n) {
    const unsigned a = (unsigned)std::lround(clamp01(c.a) * 255);
    if (a == 255) snprintf(out, n, "#%06x", to_rgb(c));
    else snprintf(out, n, "#%06x%02x", to_rgb(c), a);
}
} // namespace
void Color::format(char* out, size_t n) const { hex(v_, out, n); }
void Color::format_default(char* out, size_t n) const { hex(def_, out, n); }
bool Color::parse(std::string_view s) {
    s = trim(s);
    if (!s.empty() && s.front() == '#') s.remove_prefix(1);
    if (s.size() != 6 && s.size() != 8) return false;
    unsigned v = 0;
    for (char ch : s) {
        const int d = isdigit((unsigned char)ch) ? ch - '0' : (tolower((unsigned char)ch) >= 'a' && tolower((unsigned char)ch) <= 'f') ? tolower((unsigned char)ch) - 'a' + 10 : -1;
        if (d < 0) return false;
        v = v << 4 | (unsigned)d;
    }
    const float a = s.size() == 8 ? (v & 255) / 255.f : 1.f;
    set(rgb(s.size() == 8 ? v >> 8 : v, a));
    return true;
}

// ---- Key ----
void Key::format(char* out, size_t n) const { snprintf(out, n, "%s", key_name(v_)); }
void Key::format_default(char* out, size_t n) const { snprintf(out, n, "%s", key_name(def_)); }
bool Key::parse(std::string_view s) {
    const int vk = key_from_name(trim(s));
    if (vk < 0) return false;
    set(vk);
    return true;
}

// ---- Text ----
Text::Text(const char* path, const char* label, const char* def, const char* help, uint8_t flags)
    : Var(Type::Text, path, label, help, flags) {
    strncpy(def_, def ? def : "", kCap - 1);
    memcpy(v_, def_, kCap);
}
void Text::set(std::string_view s) {
    char next[kCap]{};
    memcpy(next, s.data(), std::min(s.size(), kCap - 1));
    if (strcmp(next, v_)) { memcpy(v_, next, kCap); changed(); }
}
void Text::reset() { set(def_); }
bool Text::is_default() const { return !strcmp(v_, def_); }
void Text::format(char* out, size_t n) const { snprintf(out, n, "%s", v_); }
void Text::format_default(char* out, size_t n) const { snprintf(out, n, "%s", def_); }

// ---- key names ----
namespace {
struct KeyName { int vk; const char* name; };
constexpr KeyName kKeys[] = {
    {0, "None"},
    {VK_LBUTTON, "Mouse 1"}, {VK_RBUTTON, "Mouse 2"}, {VK_MBUTTON, "Mouse 3"},
    {VK_XBUTTON1, "Mouse 4"}, {VK_XBUTTON2, "Mouse 5"},
    {VK_BACK, "Backspace"}, {VK_TAB, "Tab"}, {VK_RETURN, "Enter"}, {VK_SHIFT, "Shift"},
    {VK_CONTROL, "Ctrl"}, {VK_MENU, "Alt"}, {VK_PAUSE, "Pause"}, {VK_CAPITAL, "Caps Lock"},
    {VK_ESCAPE, "Esc"}, {VK_SPACE, "Space"}, {VK_PRIOR, "Page Up"}, {VK_NEXT, "Page Down"},
    {VK_END, "End"}, {VK_HOME, "Home"}, {VK_LEFT, "Left"}, {VK_UP, "Up"}, {VK_RIGHT, "Right"},
    {VK_DOWN, "Down"}, {VK_INSERT, "Insert"}, {VK_DELETE, "Delete"},
    {VK_LSHIFT, "Left Shift"}, {VK_RSHIFT, "Right Shift"}, {VK_LCONTROL, "Left Ctrl"},
    {VK_RCONTROL, "Right Ctrl"}, {VK_LMENU, "Left Alt"}, {VK_RMENU, "Right Alt"},
    {VK_NUMPAD0, "Num 0"}, {VK_NUMPAD1, "Num 1"}, {VK_NUMPAD2, "Num 2"}, {VK_NUMPAD3, "Num 3"},
    {VK_NUMPAD4, "Num 4"}, {VK_NUMPAD5, "Num 5"}, {VK_NUMPAD6, "Num 6"}, {VK_NUMPAD7, "Num 7"},
    {VK_NUMPAD8, "Num 8"}, {VK_NUMPAD9, "Num 9"}, {VK_MULTIPLY, "Num *"}, {VK_ADD, "Num +"},
    {VK_SUBTRACT, "Num -"}, {VK_DECIMAL, "Num ."}, {VK_DIVIDE, "Num /"},
    {VK_OEM_1, ";"}, {VK_OEM_PLUS, "="}, {VK_OEM_COMMA, ","}, {VK_OEM_MINUS, "-"},
    {VK_OEM_PERIOD, "."}, {VK_OEM_2, "/"}, {VK_OEM_3, "`"}, {VK_OEM_4, "["},
    {VK_OEM_5, "\\"}, {VK_OEM_6, "]"}, {VK_OEM_7, "'"},
};
} // namespace

const char* key_name(int vk) {
    static thread_local char buf[16];
    for (const KeyName& k : kKeys) if (k.vk == vk) return k.name;
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) { snprintf(buf, sizeof buf, "%c", vk); return buf; }
    if (vk >= VK_F1 && vk <= VK_F24) { snprintf(buf, sizeof buf, "F%d", vk - VK_F1 + 1); return buf; }
    snprintf(buf, sizeof buf, "Key %d", vk);
    return buf;
}
int key_from_name(std::string_view s) {
    for (const KeyName& k : kKeys) if (iequal(s, k.name)) return k.vk;
    if (s.size() == 1 && isalnum((unsigned char)s[0])) return toupper((unsigned char)s[0]);
    if (s.size() >= 2 && (s[0] == 'F' || s[0] == 'f')) {
        const int n = atoi(std::string(s.substr(1)).c_str());
        if (n >= 1 && n <= 24) return VK_F1 + n - 1;
    }
    if (s.size() > 4 && iequal(s.substr(0, 4), "Key ")) return atoi(std::string(s.substr(4)).c_str());
    return -1;
}

} // namespace gk::cfg
