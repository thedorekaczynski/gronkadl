// gronkadl, the DLL. Sandbox only: a -insecure bot match, never online.
//
// DllMain only starts the init thread. That thread opens the log, installs
// the crash handler, loads the config, starts MinHook and then becomes the
// worker: it keeps trying the render hooks until D3D11 is in the process,
// and runs ev::tick until an unload is asked for.
//
// Unload undoes everything in reverse and frees the DLL, so a new build can
// be injected into the same game:
//   ev::shutdown -> close the menu (the window thread gives the raw mouse
//   back) -> restore the window procedure -> disable the hooks -> wait for
//   threads still inside them -> free the trampolines -> release the GPU
//   objects -> save the config -> close the log -> FreeLibraryAndExitThread.
// If a step can't be done safely (something subclassed the window after us,
// a hook won't come off, a thread stays inside one), the DLL stays loaded
// with the worker stopped, and says so in the log and on screen.
//
// Asking for an unload: Settings > Menu > Unload, platform/lifecycle.h from
// code, an unload.request file in the data folder (app/outside.h; what
// tools/live.ps1 unload writes), or the named event
// Local\gronkadl-unload-<pid> from outside.
//
// GRONKADL_HOME in the host's environment moves the config and log
// folder (the host test uses it, so it never touches the real config).
#include "app/app.h"
#include "app/hooks.h"
#include "app/outside.h"
#include "app/worker_pace.h"
#include "core/build.h"
#include "core/clock.h"
#include "core/crash.h"
#include "core/log.h"
#include "game/game.h"
#include "platform/binds.h"
#include "features/abilities/bind_scope.h"
#include "platform/config.h"
#include "platform/events.h"
#include "platform/lifecycle.h"
#include "platform/notice.h"
#include "platform/probe.h"
#include "ui/menu.h"
#include "ui/ui.h"
#include <windows.h>
#include <cstdio>
#include <string>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace gk::app {
namespace {

HANDLE g_single = nullptr;          // one gronkadl per process
HANDLE g_unload_event = nullptr;
Probe p_worker{"App", "Worker"};
Probe p_pacing{"App", "Worker pacing"};

// One copy per process: two would hook Present twice and fight over the
// window procedure. Per process, not per session: the test host loads its
// own while the game has one.
void single_name(char* out, size_t n) {
    snprintf(out, n, "Local\\%08X%08X-%lu", 0x67A1C3E9u, 0x4B9D2F51u, GetCurrentProcessId());
}

void open_log() {
    char home[MAX_PATH];
    const DWORD n = GetEnvironmentVariableA("GRONKADL_HOME", home, sizeof home);
    if (n && n < sizeof home) config::set_folder(home);
    const std::string logs = std::string(config::folder()) + "\\logs";
    log::open(logs.c_str());
    crash::install();
    char exe[MAX_PATH] = "?";
    GetModuleFileNameA(nullptr, exe, sizeof exe);
    const char* base = strrchr(exe, '\\');
    GK_INFO("[app] gronkadl %s, in %s (pid %lu)", build::describe(), base ? base + 1 : exe, GetCurrentProcessId());
}

bool unload_signalled() {
    if (lifecycle::unload_requested()) return true;
    if (g_unload_event && WaitForSingleObject(g_unload_event, 0) == WAIT_OBJECT_0) {
        lifecycle::request_unload("the unload event");
        return true;
    }
    return false;
}

class WorkerWait {
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                          TIMER_MODIFY_STATE | SYNCHRONIZE);
    int priority = THREAD_PRIORITY_NORMAL;
    bool failed = false;
public:
    ~WorkerWait() { if (timer) CloseHandle(timer); }
    void set_normal(bool normal) {
        const int wanted = normal ? THREAD_PRIORITY_NORMAL : THREAD_PRIORITY_BELOW_NORMAL;
        if (priority == wanted || failed) return;
        if (SetThreadPriority(GetCurrentThread(), wanted)) priority = wanted;
        else {
            failed = true;
            GK_WARN("[app] worker priority change failed (%lu)", GetLastError());
        }
    }
    const char* mode() const { return priority == THREAD_PRIORITY_NORMAL ? "normal" : "background"; }
    void pause(double seconds) {
        if (timer && seconds < .050) {
            LARGE_INTEGER due{};
            due.QuadPart = -static_cast<LONGLONG>(seconds * 1e7);
            if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) &&
                WaitForSingleObject(timer, INFINITE) == WAIT_OBJECT_0) return;
            CloseHandle(timer);
            timer = nullptr;
        }
        Sleep(seconds >= .050 ? 50 : 4);
    }
};

void worker() {
    WorkerWait wait;
    WorkerPace pace;
    wait.set_normal(false);
    double expected = 0, worst_gap = 0, worst_late = 0, worst_work = 0;
    ev::Tick t{};
    double last = now(), next_render_try = 0, next_probe = 0;
    bool started = false;
    float busy_ms = 0;
    while (!unload_signalled()) {
        const double t0 = now();
        const char* mode = wait.mode();
        if (expected && t.in_match) {
            worst_gap = std::max(worst_gap, t0 - last);
            worst_late = std::max(worst_late, t0 - expected);
        }
        if (!render_installed() && t0 >= next_render_try) {
            wait.set_normal(false);
            render_install();
            next_render_try = t0 + .5;
        }
        if (!started) { ev::startup.emit(); started = true; }
        // Evaluate hero-scoped holds against the pawn from this update.
        game::tick();
        // Maintenance, file I/O and event subscribers stay below normal.
        wait.set_normal(false);
        binds::tick(ui::menu_visible() && ui::typing(), [](const char* path) {
            return abilities::bind_applies(path, game::world::for_worker());
        });
        config::autosave_tick();
        if (!command_installed()) command_install();   // once client.dll is in; tries once
        if (!minimap_installed()) minimap_install();   // the same, after the schema
        if (!screen_fx_tried()) screen_fx_install();   // the same
        if (!netmsg_installed()) netmsg_install();     // once game/netmsg has looked
        if (!outline_installed()) outline_install();   // once client.dll is up
        scene_install();
        los_install();                                 // the same; then its watchdog
        los_tick(t0);
        outside::tick(t0);
        t.time = t0;
        t.dt = (float)(t0 - last);
        t.n++;
        t.in_match = game::in_match();
        last = t0;
        ev::tick.emit(t);
        const double work = now() - t0;
        worst_work = std::max(worst_work, work);
        const float ms = (float)(work * 1000);
        busy_ms = busy_ms ? busy_ms * .98f + ms * .02f : ms;
        if (t0 >= next_probe) {
            next_probe = t0 + .25;
            p_worker.set("tick %lld, %.2f ms busy, %s", t.n, busy_ms, t.in_match ? "in a match" : "no match");
            p_pacing.set("%s, max gap %.2f ms, late %.2f ms, work %.2f ms", mode,
                         worst_gap * 1000, worst_late * 1000, worst_work * 1000);
            worst_gap = worst_late = worst_work = 0;
        }
        const double end = now();
        const double delay = pace.delay(end, end - t0, t.in_match);
        wait.set_normal(pace.normal(end, t.in_match));
        expected = now() + delay;
        wait.pause(delay);
    }
    wait.set_normal(false);
}

// Waits up to `ms` for `done`, on the worker.
template <class F> bool wait_for(F done, int ms) {
    for (int waited = 0; !done(); waited += 10) {
        if (waited >= ms) return false;
        Sleep(10);
    }
    return true;
}

// Returns only when the DLL could not be unloaded safely.
void unload() {
    GK_INFO("[app] unloading: %s", lifecycle::unload_reason());
    ev::shutdown.emit();
    los_shutdown();
    game::shutdown();
    if (render_installed()) {
        input_request(MenuRequest::Close);
        if (!wait_for([] { return !input_grabbing(); }, 1000))
            GK_WARN("[app] the window thread did not give the mouse back within 1 s; doing it from here");
    }
    bool safe = input_detach();
    safe = safe && hooks::disable_all();
    safe = safe && hooks::drain(3000);
    if (!safe) {
        GK_ERROR("[app] unload stopped: it is not safe to free the DLL. Restart the game to load a new build.");
        notice::post(notice::Kind::Bad, "Couldn't unload safely. Restart the game to load a new build.");
        return;
    }
    hooks::release();
    render_release();
    config::save();
    lifecycle::set_unloadable(false);
    GK_INFO("[app] unloaded cleanly");
    crash::uninstall();
    log::close();
    if (g_unload_event) { CloseHandle(g_unload_event); g_unload_event = nullptr; }
    if (g_single) { CloseHandle(g_single); g_single = nullptr; }
    FreeLibraryAndExitThread((HMODULE)&__ImageBase, 0);
}

DWORD WINAPI run(void*) {
    open_log();
    config::load();
    char name[64];
    snprintf(name, sizeof name, "Local\\gronkadl-unload-%lu", GetCurrentProcessId());
    g_unload_event = CreateEventA(nullptr, TRUE, FALSE, name);
    if (!g_unload_event) GK_WARN("[app] no unload event (%lu); unload from the menu instead", GetLastError());
    if (!hooks::init()) return 0;
    lifecycle::set_unloadable(true);
    worker();
    unload();
    return 0;
}

} // namespace
} // namespace gk::app

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID reserved) {
    using namespace gk::app;
    if (reason == DLL_PROCESS_ATTACH) {
        char name[64];
        single_name(name, sizeof name);
        g_single = CreateMutexA(nullptr, FALSE, name);
        if (!g_single) return FALSE;
        if (GetLastError() == ERROR_ALREADY_EXISTS) { CloseHandle(g_single); g_single = nullptr; return FALSE; }
        // Thread notifications stay on: the static CRT's thread_locals need them.
        HANDLE t = CreateThread(nullptr, 0, run, nullptr, 0, nullptr);
        if (!t) { CloseHandle(g_single); g_single = nullptr; return FALSE; }
        CloseHandle(t);
    } else if (reason == DLL_PROCESS_DETACH && !reserved && g_single) {
        // FreeLibrary by someone other than our unload: nothing is safe to undo
        // from under the loader lock, so only the instance lock goes.
        CloseHandle(g_single);
        g_single = nullptr;
    }
    return TRUE;
}
