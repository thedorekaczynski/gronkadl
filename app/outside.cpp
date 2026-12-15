#include "app/outside.h"
#include "core/log.h"
#include "platform/config.h"
#include "platform/events.h"
#include "platform/lifecycle.h"
#include "platform/probe.h"
#include "platform/settings.h"
#include "ui/menu.h"
#include <windows.h>
#include <cstdio>
#include <mutex>
#include <string>

namespace gk::app::outside {
namespace {
double g_next = 0;

// set.request's lines, from the worker to the render thread (settings are
// written there only: platform/settings.h).
std::mutex g_set_lock;
std::string g_set;
// menu.request: "Category/Page[/Tab]" to open, or "close". Same lock.
std::string g_menu;

// True once per request: the file was there and is now gone.
bool take(const std::string& path) {
    if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    DeleteFileA(path.c_str());
    return true;
}

// The file's text, then the file gone; empty when there's none.
std::string take_text(const std::string& path) {
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") || !f) return {};
    std::string s;
    char buf[1024];
    for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0 && s.size() < 16384;) s.append(buf, n);
    fclose(f);
    DeleteFileA(path.c_str());
    return s;
}

// Render thread: each "path=value" line, as the menu would set it.
void apply_sets(const ev::Frame&) {
    std::string text, menu;
    {
        std::lock_guard<std::mutex> l(g_set_lock);
        if (g_set.empty() && g_menu.empty()) return;
        text.swap(g_set);
        menu.swap(g_menu);
    }
    while (!menu.empty() && (menu.back() == '\n' || menu.back() == '\r' || menu.back() == ' ')) menu.pop_back();
    if (menu == "close") { ui::show_menu(false); GK_INFO("[outside] menu closed"); }
    else if (!menu.empty()) { ui::open_page(menu.c_str()); GK_INFO("[outside] menu opened on %s", menu.c_str()); }
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        const size_t eq = line.find('=');
        if (line.empty() || eq == std::string::npos) continue;
        const std::string path = line.substr(0, eq), value = line.substr(eq + 1);
        cfg::Var* v = cfg::Var::find(path);
        char now[96] = "";
        if (!v) GK_WARN("[outside] set %s: no such setting", path.c_str());
        else if (!v->parse(value)) GK_WARN("[outside] set %s: \"%s\" isn't a value it takes", path.c_str(), value.c_str());
        else { v->format(now, sizeof now); GK_INFO("[outside] set %s = %s", path.c_str(), now); }
    }
}
GK_SUBSCRIBE(ev::frame, apply_sets, ev::order::first);
} // namespace

void tick(double now) {
    if (now < g_next) return;
    g_next = now + 1;
    const std::string home = config::folder();
    if (take(home + "\\probes.request")) {
        const std::string out = home + "\\logs\\probes.txt";
        if (!Probe::write_all(out.c_str())) GK_WARN("[outside] couldn't write %s", out.c_str());
    }
    if (take(home + "\\unload.request")) lifecycle::request_unload("an unload request file");
    std::string sets = take_text(home + "\\set.request");
    if (!sets.empty()) {
        std::lock_guard<std::mutex> l(g_set_lock);
        g_set += sets;
        if (g_set.back() != '\n') g_set += '\n';
    }
    std::string menu = take_text(home + "\\menu.request");
    if (!menu.empty()) {
        std::lock_guard<std::mutex> l(g_set_lock);
        g_menu = menu;
    }
}

} // namespace gk::app::outside
