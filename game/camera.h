// game/camera.h - turning your view: the angles the camera renders from and
// the next command is built from. Game thread.
//
// The view is CCitadelInput's: GetViewAngles / SetViewAngles (game/layout.h,
// "the view the camera renders from"), found by shape at load, each one's
// displacements checked against the other's. The input is the `this` of
// the CreateMove call being hooked: app/command binds it around on_command,
// so the view can be turned only from there.
//
// steer() moves the view toward `to` by a bounded step each call: a critically
// damped approach with the given response, capped at `speed` degrees a
// second, so the turn reads as a hand, never a snap.
#pragma once
#include "core/mem.h"
#include "game/angles.h"

namespace gk::game::camera {

struct Steer {
    float response = .24f;   // seconds: most of the way there in about this long
    float speed = 240;       // degrees a second at most
};

// ---- the view's functions, found by shape ----
struct Found {
    uintptr_t get = 0, set = 0;    // GetViewAngles, SetViewAngles
    int count = 0, records = 0;    // CCitadelInput: pending samples, their array
    int angles = 0;                // CCitadelInput: its own angles
    char why[160] = "";
    explicit operator bool() const { return get && set; }
};
// The search itself, over any image (the tests run it on the installed
// client.dll mapped as data).
Found locate(mem::Module image);
// Once client.dll is in.
void find(mem::Module client);
bool searched();

// app/command: the input of the CreateMove call in progress; null after it.
void bind(void* input);

// Whether the view can be turned now, and why not.
bool available(const char** why = nullptr);

// The view's angles now. False when it can't be read.
bool view(Angles& out);

// One step toward `to`, written and read back. False when the view can't be
// turned.
bool steer(Angles to, const Steer& how, double now);

// The step itself: from `at` toward `to` over `dt` seconds. Pure.
Angles step(Angles at, Angles to, const Steer& how, float dt);

} // namespace gk::game::camera
