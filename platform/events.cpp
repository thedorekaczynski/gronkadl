// The bus objects are inline variables in events.h; this file anchors the
// platform library's event-related code and the feature registry.
#include "platform/events.h"
#include "platform/feature.h"
#include "platform/notice.h"
#include "core/log.h"
#include <cctype>
#include <cstdio>
#include <cstring>

namespace gk {

namespace detail {
int guard_filter(unsigned long code, unsigned long* out) {
    *out = code;
    // Severity "error" (top two bits set): access violations, divide by zero,
    // stack overflow, C++ exceptions (0xE06D7363). Breakpoints (0x80000003),
    // single steps, debug prints and thread naming are not errors: they go on.
    return (code >> 30) == 3 ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
}
// "…\features\aim\tick.cpp" -> "aim"; empty when the file isn't a feature's.
static void feature_folder(const char* where, char* out, size_t n) {
    out[0] = 0;
    const char* p = where ? strstr(where, "features") : nullptr;
    if (!p) return;
    p += 8;
    if (*p != '\\' && *p != '/') return;
    ++p;
    size_t i = 0;
    while (p[i] && p[i] != '\\' && p[i] != '/' && i + 1 < n) { out[i] = p[i]; ++i; }
    out[i] = 0;
}

void report_fault(const char* event, const char* subscriber, const char* where, unsigned long code) {
    char folder[32];
    feature_folder(where, folder, sizeof folder);
    GK_ERROR("[events] %s in %s: exception 0x%08lX%s%s; it is switched off (stack above, if it was ours)",
             subscriber && *subscriber ? subscriber : "a subscriber", event, code, folder[0] ? ", feature " : "", folder);
    // What the player reads: the feature's display name when it registered
    // one, else its folder; the log has the rest.
    Feature* f = folder[0] ? Feature::find(folder) : nullptr;
    if (f) f->fail("an exception switched part of it off; the log has the stack");
    char name[32];
    if (f) snprintf(name, sizeof name, "%s", f->name);
    else if (folder[0]) { snprintf(name, sizeof name, "%s", folder); name[0] = (char)toupper((unsigned char)name[0]); }
    else snprintf(name, sizeof name, "Something");
    notice::post(notice::Kind::Bad, "%s hit an error and was switched off. Details are in the log.", name);
}

void report_recovered(const char* where) {
    char folder[32];
    feature_folder(where, folder, sizeof folder);
    if (Feature* f = folder[0] ? Feature::find(folder) : nullptr) {
        f->recover();
        GK_INFO("[events] %s switched back on", f->name);
    }
}
} // namespace detail
namespace {
constinit Feature* g_first_feature = nullptr;
constinit Feature* g_last_feature = nullptr;
} // namespace

Feature::Feature(const char* id, const char* name, const char* about) : id(id), name(name), about(about) {
    if (g_last_feature) g_last_feature->next_ = this; else g_first_feature = this;
    g_last_feature = this;
}
Feature* Feature::first() { return g_first_feature; }
Feature* Feature::find(const char* id) {
    for (Feature* f = g_first_feature; f; f = f->next_) if (!strcmp(f->id, id)) return f;
    return nullptr;
}
} // namespace gk
