// platform/lifecycle.h - the program's own lifetime, as far as the layers
// below the app need to know it.
//
// The app (app/main.cpp) owns loading and unloading. A page that offers
// "Unload" asks for it here; the app's worker sees the request on its next
// tick and runs the unload path (app/main.cpp). The harness and the tests
// have no app: there, unloadable() is false and the request does nothing.
#pragma once

namespace gk::lifecycle {

// Set by the app once it is running in a host process and can unload itself.
void set_unloadable(bool on);
bool unloadable();

// Any thread. The first reason given is kept, for the log.
void request_unload(const char* why);
bool unload_requested();
const char* unload_reason();

} // namespace gk::lifecycle
