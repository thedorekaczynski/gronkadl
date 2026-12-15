#include "features/abilities/settings.h"
#include <cstring>
#include <deque>
#include <optional>
#include <string>
#include <vector>

namespace gk::abilities {

namespace kit = game::kit;

// ---- shared ----
cfg::Bool assist{"assist.enabled", "Ability assist", false,
                 "Runs the assists switched on in each hero's ability cards, and draws their indicators. Without "
                 "it, nothing is assisted or drawn."};
cfg::Bool visible_only{"assist.visible_only", "Visible only", true,
                       "Every ability targets only what the game's line-of-sight trace can see. Off, a "
                       "target behind cover can be cast at."};
cfg::Choice request{"assist.request", "Request", 0, {"Press", "Hold"},
                    "Press: one press asks for a cast, which waits for a target until the timeout. "
                    "Hold: the request lasts while the key is held."};
cfg::Float cone{"assist.cone", "Target cone", 20, {.lo = 2, .hi = 90, .fmt = "%.0f\xC2\xB0"},
                "How far from the crosshair a target may be."};
cfg::Int timeout{"assist.timeout_ms", "Request timeout", 1200, {.lo = 200, .hi = 3000, .fmt = "%d ms", .step = 50}};
cfg::Float cancel{"assist.cancel_deg", "Cancel angle", 6, {.lo = 1, .hi = 15, .fmt = "%.1f\xC2\xB0"},
                  "Pulling the crosshair this far away from the target drops a waiting request."};
cfg::Bool prediction{"assist.prediction", "Prediction marker", true, "Where a projectile cast would meet the target."};
cfg::Bool yaw_only{"assist.yaw_only", "Yaw only", false, "Steer camera leaves pitch to you."};
cfg::Float response{"assist.response_ms", "Camera response", 240, {.lo = 80, .hi = 800, .fmt = "%.0f ms"}};
cfg::Float speed{"assist.speed", "Camera speed limit", 240, {.lo = 20, .hi = 720, .fmt = "%.0f\xC2\xB0/s"}};
cfg::Float alignment{"assist.alignment", "Cast alignment", .35f, {.lo = .05f, .hi = 1, .fmt = "%.2f\xC2\xB0"}};
cfg::Float indicator_range{"assist.indicator_range", "Indicator range", 60, {.lo = 10, .hi = 200, .fmt = "%.0f m"},
                           "Lethal indicators (the charge Assassinate needs, a dagger that kills) are drawn only on "
                           "enemies this close. Grey Talon's owl indicator can reach past it (Map-wide)."};

// ---- an ability's own ----
cfg::Float snipe_cone{"vindicta.silent_cone", "Target cone", 8, {.lo = 2, .hi = 40, .fmt = "%.0f\xC2\xB0"},
                      "pSilent: how far from the crosshair a target may be."};
cfg::Bool snipe_draw{"vindicta.draw_cone", "Draw when scoped", true,
                     "pSilent: while you are scoped, this cone is drawn in place of aim's FOV circle. It is measured "
                     "through the zoomed view, so it covers exactly what the shot may reach."};
cfg::Color snipe_color{"vindicta.cone_color", "Cone colour", rgb(0xffffff, .35f)};
cfg::Bool snipe_auto{"vindicta.auto_fire", "Fire when lethal", true, "pSilent: the shot goes out by itself once it kills."};
cfg::Bool snipe_wait{"vindicta.wait_lethal", "Hold shots until lethal", false,
                     "A shot you fire waits until the charge kills, instead of going out weak."};
cfg::Float snipe_margin{"vindicta.margin_hp", "Kill margin", 15, {.lo = 0, .hi = 100, .fmt = "%.0f HP"},
                        "Extra damage required on top of their health, for regeneration and rounding."};
cfg::Int snipe_dwell{"vindicta.dwell_ms", "Lethal dwell", 40, {.lo = 0, .hi = 300, .fmt = "%d ms"},
                     "How long the target must stay lethal before the shot."};
cfg::Bool snipe_esp{"vindicta.esp", "Kill charge", true,
                    "Above each enemy within the indicator range: the charge Assassinate needs to kill them."};
cfg::Bool dagger_esp{"haze.dagger_esp", "Lethal dagger", true,
                     "Marks enemies within the indicator range that a ready Sleep Dagger would kill."};
cfg::Float dagger_margin{"haze.margin_hp", "Kill margin", 10, {.lo = 0, .hi = 100, .fmt = "%.0f HP"},
                         "Extra damage the dagger must deal on top of their health before it is marked."};
cfg::Bool owl_esp{"talon.owl_esp", "Lethal to owl", true,
                  "Marks enemies a Guided Owl would kill now: its damage at your spirit power against their health "
                  "and spirit resistance."};
cfg::Bool owl_wide{"talon.owl_mapwide", "Map-wide", true,
                   "Marks them anywhere on the map, not only within the indicator range: the owl flies to them."};
cfg::Bool owl_notify{"talon.owl_notify", "Notify when lethal", true,
                     "A notice when an enemy becomes lethal to the owl while your ultimate is ready."};
cfg::Choice stone_target{"ivy.target", "Target", StoneClosest, {"Closest", "Crosshair"},
                         "Which enemy to land on: the closest to you, or the one nearest your crosshair."};
cfg::Float stone_range{"ivy.range", "Range", 800, {.lo = 200, .hi = 3000, .fmt = "%.0f u", .step = 25},
                       "Only enemies this close along the ground are picked. Stone Form's stun reaches "
                       "5.75 m (226 u) around where you land."};
cfg::Float stone_strength{"ivy.speed", "Speed", 100, {.lo = 10, .hi = 100, .fmt = "%.0f%%", .step = 5},
                          "How much of Stone Form's movement speed it may use. Under 100% you may not keep up "
                          "with a hero running away."};
cfg::Float stone_lead{"ivy.close_s", "Closing time", .25f, {.lo = .1f, .hi = .75f, .fmt = "%.2f s", .step = .05f},
                      "How fast it closes the gap: about two-thirds of it in this time, while matching the "
                      "target's own movement. Shorter is snappier; close to them it slows down anyway, so you "
                      "don't sail past."};

// ---- a switch and a mode per assisted ability ----
namespace {

constexpr const char* kAiming[] = {"pSilent", "Steer camera", "Wait for crosshair"};
constexpr const char* kAimHelp =
    "Aims this ability's cast. pSilent points only the cast at the target: the camera never moves. Steer camera "
    "turns your view onto the target first. Wait for crosshair moves nothing and holds the cast until you are "
    "on target.";

// The abilities with modes of their own; every other aimed ability takes kAiming.
struct Own { const char* id; const char* const* names; int count; const char* help; };
constexpr const char* kSnipe[] = {"Trigger", "pSilent"};
// count 0: no mode. The flow: press 3, the game casts Stone Form; holding 3
// has the assist move you over the player. That's this switch with a Hold
// bind on 3: binds never consume their key, so the game still gets the 3
// and casts.
constexpr Own kOwn[] = {
    {"citadel_ability_tengu_stone_form", nullptr, 0,
     "While it's on and you're in Stone Form, moves your hero over the closest enemy hero so you land on them. "
     "To have it only while you hold Stone Form's key, right-click this switch and bind it to that key with "
     "Hold: the game still gets the key and casts."},
    {"citadel_ability_hornet_snipe", kSnipe, 2,
     "Shoots when the shot kills. Trigger moves nothing: while you are scoped on a target, it fires once the "
     "charge kills them. pSilent aims the shot at a target in the cone."},
};
const Own* own_of(const kit::Ability& a) {
    for (const Own& o : kOwn) if (!strcmp(o.id, a.id)) return &o;
    return nullptr;
}

// Aimed in the game's data, but not offered: nothing to assist that the game
// doesn't already do well enough.
constexpr const char* kNotAssisted[] = {
    // Ivy: only Stone Form.
    "citadel_ability_tengu_urn",       // Entangling Thorns
    "citadel_ability_tangotether",     // Kudzu Connection
    "citadel_ability_tengu_airlift",   // Air Drop
};
bool not_assisted(const kit::Ability& a) {
    for (const char* id : kNotAssisted) if (!strcmp(id, a.id)) return true;
    return false;
}

struct PerAbility {
    PerAbility(const kit::Ability& a, const Own* o)
        : on_path(std::string("abilities.") + a.id + ".on"), mode_path(std::string("abilities.") + a.id + ".mode"),
          on(on_path.c_str(), a.name, false, o ? o->help : kAimHelp) {
        if (!o || o->count > 0)
            mode.emplace(mode_path.c_str(), "Mode", 0, o ? o->names : kAiming, o ? o->count : 3, o ? o->help : kAimHelp);
        assist = {&on, mode ? &*mode : nullptr};
    }
    std::string on_path, mode_path;   // before the settings: they keep pointers to them
    cfg::Bool on;
    std::optional<cfg::Choice> mode;  // none for an ability with no modes
    Assist assist;
};

struct Table {
    std::deque<PerAbility> settings;   // a deque: elements never move, so paths and registrations stay put
    std::vector<const Assist*> by_index;   // kit::abilities() index -> its assist
};

// Built on first use, which is during static initialisation either way (the
// line below, or the hero pages asking first), so every setting exists
// before the config file is read. Filled in place, never copied: each
// setting registered its own address and its path's.
Table& table() {
    static Table t;
    static const bool filled = [] {
        const auto all = kit::abilities();
        t.by_index.assign(all.size(), nullptr);
        for (size_t i = 0; i < all.size(); ++i) {
            const Own* o = own_of(all[i]);
            if (o || (all[i].aimed() && !not_assisted(all[i])))
                t.by_index[i] = &t.settings.emplace_back(all[i], o).assist;
        }
        return true;
    }();
    (void)filled;
    return t;
}
const bool g_built = (table(), true);

} // namespace

const Assist* assist_of(const kit::Ability& a) {
    const auto all = kit::abilities();
    if (&a < all.data() || &a >= all.data() + all.size()) return nullptr;
    return table().by_index[(size_t)(&a - all.data())];
}

} // namespace gk::abilities
