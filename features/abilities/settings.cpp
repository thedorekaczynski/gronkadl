#include "features/abilities/settings.h"
#include <cstring>
#include <deque>
#include <optional>
#include <string>
#include <vector>

namespace gk::abilities {

namespace kit = game::kit;

// ---- an ability's own ----
cfg::Float snipe_cone{"vindicta.silent_cone", "Target cone", 8, {.lo = 2, .hi = 40, .fmt = "%.0f\xC2\xB0"},
                      "pSilent: how far from the crosshair a target may be."};
cfg::Bool snipe_draw{"vindicta.draw_cone", "Draw when scoped", true,
                     "pSilent: while you are scoped, this cone is drawn in place of aim's FOV circle. It is measured "
                     "through the zoomed view, so it covers exactly what the shot may reach."};
cfg::Color snipe_color{"vindicta.cone_color", "Cone colour", rgb(0xffffff, .35f)};
cfg::Bool snipe_auto{"vindicta.auto_fire", "Fire when lethal", true, "pSilent: the shot goes out by itself once it kills."};
cfg::Bool snipe_wait{"vindicta.wait_lethal", "Hold shots until lethal", false,
                     "A shot you fire at an enemy waits until the charge kills them, or until it is full, "
                     "instead of going out weak."};
cfg::Float snipe_margin{"vindicta.margin_hp", "Kill margin", 15, {.lo = 0, .hi = 100, .fmt = "%.0f HP"},
                        "Extra damage required on top of their health, for regeneration and rounding."};
cfg::Int snipe_dwell{"vindicta.dwell_ms", "Lethal dwell", 40, {.lo = 0, .hi = 300, .fmt = "%d ms"},
                     "How long the target must stay lethal before the shot."};
cfg::Bool snipe_esp{"vindicta.esp", "Kill charge", true,
                    "Above each enemy in range: Assassinate's icon and the charge a body shot needs to kill them, "
                    "after their spirit resistance and barrier. Yellow until you are scoped and charged that far, "
                    "then green: Trigger fires at that charge. Nothing when a full charge won't kill. Their "
                    "resistance is the "
                    "figure your game has for them, which may not count their items."};
cfg::Float snipe_range{"vindicta.esp_range", "Kill charge range", 100, {.lo = 10, .hi = 300, .fmt = "%.0f m"},
                       "Drawn only on enemies this close."};
cfg::Bool owl_esp{"talon.owl_esp", "Lethal to owl", true,
                  "Guided Owl's icon over enemies it would kill now: the hit at your spirit power against their "
                  "health, spirit resistance and barrier, or the execute of its third upgrade when the hit leaves "
                  "them under its threshold. Green while your ultimate is ready, yellow while it cools down. "
                  "Their resistance is the figure your game has for them, which may not count their items."};
cfg::Bool owl_wide{"talon.owl_mapwide", "Map-wide", true,
                   "Marks them anywhere on the map, not only within the range below: the owl flies to them."};
cfg::Float owl_range{"talon.owl_range", "Range", 100, {.lo = 10, .hi = 300, .fmt = "%.0f m"},
                     "Without Map-wide, marked only on enemies this close."};
cfg::Bool owl_notify{"talon.owl_notify", "Notify when lethal", true,
                     "A notice when an enemy becomes lethal to the owl while your ultimate is ready."};
cfg::Bool blow_esp{"shiv.blow_esp", "Executable", true,
                   "While it's ready: Killing Blow's icon over enemies it would execute now, under its health "
                   "threshold, not immune, and within its leap and slash."};
cfg::Choice stone_target{"ivy.target", "Target", StoneClosest, {"Closest", "Crosshair"},
                         "Which enemy to land on: the closest to you, or the one nearest your crosshair."};
cfg::Float stone_range{"ivy.range", "Range", 800, {.lo = 200, .hi = 3000, .fmt = "%.0f u", .step = 25},
                       "Only enemies this close along the ground are picked. Stone Form's stun reaches "
                       "5.75 m (226 u) around where you land."};
cfg::Float stone_strength{"ivy.speed", "Speed", 100, {.lo = 10, .hi = 100, .fmt = "%.0f%%", .step = 5},
                          "How much of Stone Form's movement speed it may use. Under 100% you may not keep up "
                          "with a hero running away."};
cfg::Bool stone_dodge{"ivy.dodge", "Dodge", false,
                      "Casts Stone Form by itself just before an enemy ability or item lands on you that its "
                      "invulnerability stops. The framed icons below are the ones it dodges: ultimates and "
                      "anything that stuns, sleeps, silences, lifts, pulls, roots or hexes, unless you click "
                      "them. Invulnerability starts as you press and lasts until a little after you land."};
cfg::Int stone_dodge_early{"ivy.dodge.early_ms", "Cast early by", 150, {.lo = 30, .hi = 600, .fmt = "%d ms"},
                           "How long before the hit Stone Form goes up. Earlier is safer against a hit that comes "
                           "sooner than forecast; later leaves more of its invulnerability for what follows."};
cfg::Text stone_dodge_on{"ivy.dodge.on", "Also dodged", "",
                         "Enemy abilities and items dodged though they don't disable and aren't ultimates: their "
                         "icons, clicked on the card."};
cfg::Text stone_dodge_off{"ivy.dodge.off", "Never dodged", "",
                          "Enemy abilities and items never dodged: their icons, clicked on the card."};

// ---- a switch, a mode and the aiming of each assisted ability ----
namespace {

constexpr const char* kAiming[] = {"pSilent", "Steer camera", "Wait for crosshair"};
constexpr const char* kAimHelp =
    "Aims this ability's cast. pSilent points only the cast at the target: the camera never moves. Steer camera "
    "turns your view onto the target first. Wait for crosshair moves nothing and holds the cast until you are "
    "on target.";

// The abilities with modes of their own; every other aimed ability takes kAiming.
struct Own { const char* id; const char* const* names; int count; const char* help; };
constexpr const char* kSnipe[] = {"Trigger", "pSilent"};
constexpr const char* kBlow[] = {"pSilent", "Auto kill"};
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
    {"citadel_ability_shiv_killing_blow", kBlow, 2,
     "Executes. pSilent: your press goes to an enemy in range that it kills, instead of whoever is under the "
     "crosshair. Auto kill: cast by itself the moment an enemy in range can be executed."},
};
const Own* own_of(const kit::Ability& a) {
    for (const Own& o : kOwn) if (!strcmp(o.id, a.id)) return &o;
    return nullptr;
}

// Aimed in the game's data, but not offered.
constexpr const char* kNotAssisted[] = {
    // Ivy: only Stone Form.
    "citadel_ability_tengu_urn",       // Entangling Thorns
    "citadel_ability_tangotether",     // Kudzu Connection
    "citadel_ability_tengu_airlift",   // Air Drop
    // Grey Talon: the owl is flown by hand; its card is the lethal indicator.
    "ability_guided_arrow",            // Guided Owl
    // Vindicta: the stake tethers whoever is around where it lands, so its
    // throw isn't aimed at one hero.
    "citadel_ability_hornet_chain",    // Stake
};
bool not_assisted(const kit::Ability& a) {
    for (const char* id : kNotAssisted) if (!strcmp(id, a.id)) return true;
    return false;
}

// Thrown low: these go under the target's chest, where their wide sweep
// still covers the body if the target crouches or lands.
constexpr const char* kLow[] = {"ability_sleep_dagger", "citadel_ability_shiv_dagger"};
int point_for(const kit::Ability& a) {
    for (const char* id : kLow) if (!strcmp(id, a.id)) return AimPelvis;
    return AimChest;
}

std::string path_of(const kit::Ability& a, const char* leaf) { return std::string("abilities.") + a.id + "." + leaf; }

} // namespace

Aimed::Aimed(const kit::Ability& a)
    : p_visible(path_of(a, "visible_only")), p_cone(path_of(a, "cone")), p_point(path_of(a, "point")),
      p_circle(path_of(a, "circle")), p_color(path_of(a, "circle_color")), p_prediction(path_of(a, "prediction")),
      p_sure(path_of(a, "sure")), p_request(path_of(a, "request")), p_timeout(path_of(a, "timeout_ms")), p_cancel(path_of(a, "cancel_deg")),
      p_response(path_of(a, "response_ms")), p_speed(path_of(a, "speed")), p_alignment(path_of(a, "alignment")),
      p_yaw(path_of(a, "yaw_only")), p_ready(path_of(a, "ready")), p_ready_kills(path_of(a, "ready_kills")),
      visible_only(p_visible.c_str(), "Visible only", true,
                   "Targets only what the game's line-of-sight trace can see. Off, a target behind cover can be "
                   "cast at."),
      cone(p_cone.c_str(), "Target cone", 20, {.lo = 2, .hi = 90, .fmt = "%.0f\xC2\xB0"},
           "How far from the crosshair a target may be."),
      point(p_point.c_str(), "Aim at", point_for(a), {"Head", "Chest", "Pelvis"},
            "Where on the hero the cast goes. A cast on the ground always goes to their feet."),
      circle(p_circle.c_str(), "Cone circle", true, "The target cone, drawn around the crosshair while the cast waits "
                                                    "or goes out."),
      color(p_color.c_str(), "Circle colour", rgb(0xffffff, .35f)),
      prediction(p_prediction.c_str(), "Prediction marker", true, "Where the projectile meets the target."),
      sure(p_sure.c_str(), "Sure hits only", false,
           "Casts only when the projectile still hits whatever they do from now on: keep running, stop, run any "
           "way or jump. A dash, a movement ability or an item can still take them out of it."),
      request(p_request.c_str(), "Request", RequestPress, {"Press", "Hold"},
              "Press: one press asks for a cast, which waits for a target until the timeout. Hold: the request "
              "lasts while the key is held."),
      timeout(p_timeout.c_str(), "Request timeout", 1200, {.lo = 200, .hi = 3000, .fmt = "%d ms", .step = 50},
              "Press: how long a cast waits for a target before it is dropped."),
      cancel(p_cancel.c_str(), "Cancel angle", 6, {.lo = 1, .hi = 15, .fmt = "%.1f\xC2\xB0"},
             "Pulling the crosshair this far away from the target drops a waiting cast."),
      response(p_response.c_str(), "Camera response", 240, {.lo = 80, .hi = 800, .fmt = "%.0f ms"},
               "Steer camera: how quickly the view turns onto the target."),
      speed(p_speed.c_str(), "Camera speed limit", 240, {.lo = 20, .hi = 720, .fmt = "%.0f\xC2\xB0/s"}),
      alignment(p_alignment.c_str(), "Cast alignment", .35f, {.lo = .05f, .hi = 1, .fmt = "%.2f\xC2\xB0"},
                "Steer camera and Wait for crosshair: how close to the point counts as on it, at the least. A "
                "target's own size counts too."),
      yaw_only(p_yaw.c_str(), "Yaw only", false, "Steer camera leaves pitch to you."),
      ready(p_ready.c_str(), "Ready mark", false,
            "Its icon in green over an enemy while casting it now would land: it's ready, they're in its range and "
            "line of sight (Visible only), and with Sure hits only on, nothing they do gets them out of it. Shown "
            "with the assist off too."),
      ready_kills(p_ready_kills.c_str(), "Only when it kills", false,
                  "The mark only while its Damage, after their spirit resist and barrier, takes all their health. "
                  "A grey mark with \"?\" when that can't be read (an ability whose damage isn't one hit).") {}

namespace {

struct PerAbility {
    PerAbility(const kit::Ability& a, const Own* o)
        : on_path(path_of(a, "on")), mode_path(path_of(a, "mode")), on(on_path.c_str(), a.name, false, o ? o->help : kAimHelp) {
        if (!o || o->count > 0)
            mode.emplace(mode_path.c_str(), "Mode", 0, o ? o->names : kAiming, o ? o->count : 3, o ? o->help : kAimHelp);
        if (!o) aimed.emplace(a);
        assist = {&on, mode ? &*mode : nullptr, aimed ? &*aimed : nullptr};
    }
    std::string on_path, mode_path;   // before the settings: they keep pointers to them
    cfg::Bool on;
    std::optional<cfg::Choice> mode;  // none for an ability with no modes
    std::optional<Aimed> aimed;       // aimed abilities with the shared modes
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
