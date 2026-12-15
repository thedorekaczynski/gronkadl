#include "platform/lifecycle.h"
#include <atomic>

namespace gk::lifecycle {
namespace {
std::atomic<bool> g_unloadable{false};
std::atomic<const char*> g_reason{nullptr};
} // namespace

void set_unloadable(bool on) { g_unloadable.store(on); }
bool unloadable() { return g_unloadable.load(); }

void request_unload(const char* why) {
    const char* expected = nullptr;
    g_reason.compare_exchange_strong(expected, why && *why ? why : "requested");
}
bool unload_requested() { return g_reason.load() != nullptr; }
const char* unload_reason() { const char* r = g_reason.load(); return r ? r : ""; }

} // namespace gk::lifecycle
