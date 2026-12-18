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
    for (const Probe* p = g_first; p; p = p->next()) fprintf(f, "%s / %s: %s\n", p->group(), p->name(), p->text().data());
    return fclose(f) == 0;
}

void Probe::set(const char* fmt, ...) {
    Line buf{};
    va_list va;
    va_start(va, fmt);
    vsnprintf(buf.data(), buf.size(), fmt, va);
    va_end(va);
    std::lock_guard lock(mu_);
    text_ = buf;
}

} // namespace gk
