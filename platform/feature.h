// platform/feature.h - the module registry.
//
// Each feature declares one Feature object: its identity and live status for
// the Developer page (the menu itself shows no status badges). What it does is wired
// through events (GK_SUBSCRIBE), settings (cfg::*) and pages (ui::Page), all
// declared in its own files: removing a feature is deleting its folder.
#pragma once

namespace gk {

enum class Health { Off, Ok, Waiting, Degraded, Failed };

struct Feature {
    Feature(const char* id, const char* name, const char* about = "");
    const char* id;
    const char* name;
    const char* about;
    // Written by the feature (any thread); read by the menu. `why` must
    // outlive the feature: a string literal.
    Health health = Health::Off;
    const char* detail = "";

    // A Failed feature stays Failed until recover(): a subscriber that still
    // runs (ESP's units after its heroes faulted) must not paint over it.
    void set(Health h, const char* why = "") {
        if (health == Health::Failed) return;
        health = h;
        detail = why;
    }
    // The event bus: one of the feature's subscribers faulted and was switched off.
    void fail(const char* why) { health = Health::Failed; detail = why; }
    // The event bus: its failed subscribers were switched back on.
    void recover() {
        if (health != Health::Failed) return;
        health = Health::Off;
        detail = "";
    }
    Feature* next() const { return next_; }
    static Feature* first();
    static Feature* find(const char* id);

private:
    Feature* next_ = nullptr;
};

} // namespace gk
