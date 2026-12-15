#include "platform/probe.h"
#include <cstdarg>
#include <cstdio>

namespace gk {
namespace {
constinit Probe* g_first = nullptr;
constinit Probe* g_last = nullptr;
} // namespace

Probe::Probe(const char* group, const char* name) : group_(group), name_(name) {
    if (g_last) g_last->next_ = this; else g_first = this;
    g_last = this;
}

Probe* Probe::first() { return g_first; }

bool Probe::write_all(const char* path) {
    FILE* f = fopen(path, "w");
    if (!f) return false;
    for (const Probe* p = g_first; p; p = p->next()) fprintf(f, "%s / %s: %s\n", p->group(), p->name(), p->text());
    return fclose(f) == 0;
}

void Probe::set(const char* fmt, ...) {
    char buf[sizeof text_];
    va_list va;
    va_start(va, fmt);
    vsnprintf(buf, sizeof buf, fmt, va);
    va_end(va);
    // Copy whole, terminator last: a reader sees old text, new text or a mix,
    // never an unterminated buffer.
    size_t i = 0;
    for (; i + 1 < sizeof text_ && buf[i]; ++i) text_[i] = buf[i];
    text_[i] = 0;
    text_[sizeof text_ - 1] = 0;
}

} // namespace gk
