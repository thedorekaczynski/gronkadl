// Nurse Harrow has the only Heroes page. Other dedicated ability cards
// share Combat / Abilities. All defensive settings live in Combat / Dodge.
#include "features/combat/guards.h"
#include "features/dodge/dodge.h"
#include "features/abilities/settings.h"
#include "game/frame.h"
#include "gfx/renderer.h"
#include "ui/art.h"
#include "ui/ui.h"
#include <cstring>
#include <span>

namespace gk::abilities {
namespace {

namespace kit = game::kit;

ui::Icon glyph(const kit::Ability& a) { return ui::art::icon(a.icon.x, a.icon.y, a.icon.w, a.icon.h, ui::art::Look::Glyph); }
ui::Icon portrait(const kit::Hero& h) { return ui::art::icon(h.icon.x, h.icon.y, h.icon.w, h.icon.h, ui::art::Look::Picture); }

// A cone setting's icon: the drawn cone (game_art.py's marks). Rows in the
// tables below name it by kCone, resolved as they're drawn.
constexpr ui::Icon kCone = ui::Icon(0x3FFFFF01u);
ui::Icon resolve(ui::Icon i) {
    if (i != kCone) return i;
    const kit::Mark* m = kit::mark("cone");
    return m ? ui::art::icon(m->icon.x, m->icon.y, m->icon.w, m->icon.h, ui::art::Look::Glyph) : ui::Icon::circle;
}

// ---- what each ability has beyond its switch and mode ----

constexpr uint32_t kAnyMode = ~0u;
constexpr uint32_t only(int mode) { return 1u << mode; }

struct Extra {
    cfg::Var* var;
    ui::Icon icon;
    uint32_t modes = kAnyMode;        // the modes that use it; greyed in the others
    cfg::Color* swatch = nullptr;     // a colour beside its switch
    bool own = false;                 // drawn over enemies: its own switch, not the ability's; any mode
    const cfg::Bool* gate = nullptr;  // also greyed while this is off
};

const Extra kSnipe[] = {
    {&snipe_cone, kCone, only(SnipeSilent)},
    {&snipe_draw, ui::Icon::eye, only(SnipeSilent), &snipe_color},
    {&snipe_auto, ui::Icon::bolt, only(SnipeSilent)},
    {&snipe_wait, ui::Icon::hand},
    {&snipe_margin, ui::Icon::heart},
    {&snipe_dwell, ui::Icon::hourglass},
    {&snipe_esp, ui::Icon::skull, kAnyMode, nullptr, true},
    {&snipe_range, ui::Icon::ruler, kAnyMode, nullptr, true, &snipe_esp},
};
const Extra kOwl[] = {
    {&owl_esp, ui::Icon::skull, kAnyMode, nullptr, true},
    {&owl_wide, ui::Icon::map, kAnyMode, nullptr, true, &owl_esp},
    {&owl_range, ui::Icon::ruler, kAnyMode, nullptr, true, &owl_esp},
    {&owl_distance, ui::Icon::ruler, kAnyMode, nullptr, true},
    {&owl_buffer, ui::Icon::heart, kAnyMode, nullptr, true},
    {&owl_notify, ui::Icon::bell, kAnyMode, nullptr, true},
};
const Extra kBlow[] = {
    {&blow_esp, ui::Icon::skull, kAnyMode, nullptr, true},
};
const Extra kStone[] = {
    {&stone_target, ui::Icon::crosshair_dot},
    {&stone_range, ui::Icon::ruler},
    {&stone_strength, ui::Icon::gauge},
};

struct Extras { const char* id; std::span<const Extra> rows; };
const Extras kExtras[] = {
    {"citadel_ability_hornet_snipe", kSnipe},
    {"ability_guided_arrow", kOwl},
    {"citadel_ability_shiv_killing_blow", kBlow},
    {"citadel_ability_tengu_stone_form", kStone},
};

std::span<const Extra> extras_of(const kit::Ability& a) {
    for (const Extras& e : kExtras) if (!strcmp(e.id, a.id)) return e.rows;
    return {};
}

bool needles(const kit::Ability& a) { return !strcmp(a.id, "ability_nurse_healing_needles"); }
void control(const Extra& e) {
    cfg::Var& v = *e.var;
    const ui::Icon icon = resolve(e.icon);
    switch (v.type()) {
    case cfg::Type::Bool:
        if (e.swatch) ui::toggle_color(static_cast<cfg::Bool&>(v), *e.swatch, icon);
        else ui::toggle(static_cast<cfg::Bool&>(v), icon);
        break;
    case cfg::Type::Float: ui::slider(static_cast<cfg::Float&>(v), icon); break;
    case cfg::Type::Int: ui::slider(static_cast<cfg::Int&>(v), icon); break;
    case cfg::Type::Choice: ui::select(static_cast<cfg::Choice&>(v), icon); break;
    case cfg::Type::Key: ui::keybind(static_cast<cfg::Key&>(v), icon); break;
    default: break;
    }
}

// An aimed ability's secondary aiming, behind the gear on its switch.
void aimed_gear(const kit::Ability& a, Aimed& m, int mode) {
    if (!ui::gear("Line of sight, where on the body, the request, the circle and steering, for this ability alone."))
        return;
    ui::toggle(m.visible_only, ui::Icon::eye);
    ui::begin_disabled(a.aim == kit::Aim::Ground);   // a ground cast goes to the feet
    ui::select(m.point, ui::Icon::crosshair_dot);
    ui::end_disabled();
    ui::toggle_color(m.circle, m.color, ui::Icon::circle);
    ui::begin_disabled(a.aim != kit::Aim::Projectile);
    ui::toggle(m.prediction, ui::Icon::map_pin);
    if (strcmp(a.id, "ability_sleep_dagger")) ui::toggle(m.sure, ui::Icon::target);
    ui::end_disabled();
    ui::choice(m.request, ui::Icon::hand);
    ui::begin_disabled(m.request.get() != RequestPress);
    ui::slider(m.timeout, ui::Icon::hourglass);
    ui::end_disabled();
    ui::begin_disabled(mode == Silent);
    ui::slider(m.cancel, ui::Icon::ban);
    ui::slider(m.alignment, ui::Icon::ruler);
    ui::end_disabled();
    ui::begin_disabled(mode != Steer);
    ui::slider(m.response, ui::Icon::wave);
    ui::slider(m.speed, ui::Icon::gauge);
    ui::end_disabled();
    ui::begin_disabled(mode == Wait);
    ui::toggle(m.yaw_only, ui::Icon::arrow_up_right);
    ui::end_disabled();
    ui::end_gear();
}

// A read-only kit reference beside the two Healing Needles preferences.
void nurse_kit(const kit::Hero& h) {
    ui::column(1);
    if (ui::card("Abilities")) {
        const auto a = ui::area("nurse-kit", 108);
        if (a.r) {
            auto& r = *a.r;
            const auto& c = ui::colors();
            const auto& cell = h.card;
            const auto pic = ui::art::icon(cell.x, cell.y, cell.w, cell.h, ui::art::Look::Picture);
            const Rect photo{a.rect.x, a.rect.y, 79, 108};
            r.rect(photo, c.raised, 6);
            ui::art::draw(r, photo, pic, {1, 1, 1, 1}, 6);
            for (int i = 0; i < 4; ++i) {
                const auto* slot = kit::signature(h, i);
                if (!slot) continue;
                const float y = a.rect.y + 27 * i;
                const float x = photo.r() + 9;
                const bool focus = needles(*slot);
                ui::art::draw(r, {x, y + 5, 17, 17}, glyph(*slot), focus ? c.accent : c.muted);
                r.text_fit({x + 23, y + (27 - r.font_height(ui::F_Small)) * .5f}, slot->name,
                           focus ? c.text : c.label, ui::F_Small, a.rect.r() - x - 23);
            }
            ui::end_area();
        }
    }
    ui::column(-1);
}

void ability_card(const kit::Ability& a) {
    const Assist* s = assist_of(a);
    const bool on = s && *s->on;
    const int mode = s && s->mode ? s->mode->get() : 0;
    ui::push_id(a.id);
    ui::card(a.name, needles(a) ? "Ability 3" : nullptr);
    if (needles(a)) {
        ui::toggle(needles_allies, glyph(a));
        ui::toggle(needles_status, ui::Icon::keyboard);
        const auto* w = game::frame().world;
        if (w && w->in_match && w->local.is_nurse() && w->local.valid && w->local.health > 0 && !w->local.form) {
            const auto clip = w->local.clip;
            const bool loaded = clip == game::weapon::Clip::Needles;
            ui::stat_tone("Magazine", loaded ? ui::Tone::Good : ui::Tone::Neutral, "%s",
                          loaded ? "Healing Needles" : clip == game::weapon::Clip::Normal ? "Normal rounds" : "Unknown");
        }
        ui::note("Recast Healing Needles to switch back to normal rounds.");
    }
    if (s) {
        ui::toggle(*s->on, glyph(a));
        if (s->aimed) aimed_gear(a, *s->aimed, mode);
        ui::begin_disabled(!on);
        if (s->mode) ui::select(*s->mode, ui::Icon::crosshair_dot);
        if (s->aimed) ui::slider(s->aimed->cone, resolve(kCone));
        ui::end_disabled();
        if (s->aimed) {
            if (!strcmp(a.id, "ability_sleep_dagger")) {
                ui::toggle(s->aimed->sure, ui::Icon::target);
                ui::note("Hold Alt to throw manually. Tab passes upgrades through.");
            }
            ui::toggle(s->aimed->ready, ui::Icon::circle_dot);
            if (ui::gear("When the mark shows.")) {
                ui::toggle(s->aimed->ready_kills, ui::Icon::skull);
                ui::end_gear();
            }
        }
    }
    for (const Extra& e : extras_of(a)) {
        if (e.var == &snipe_esp) ui::card("Enemy indicators");
        const bool owl_filter = e.var == &owl_wide || e.var == &owl_range;
        const bool used = (e.own || !s || on) && (e.own || (e.modes >> mode & 1)) &&
                          (owl_filter ? (owl_esp || owl_notify) : (!e.gate || *e.gate)) &&
                          (e.var != &owl_range || !owl_wide);
        ui::begin_disabled(!used);
        control(e);
        ui::end_disabled();
    }
    ui::pop_id();
}

void show_ability(const char* id) {
    const auto* a = kit::ability(id);
    if (!a) return;
    ability_card(*a);
    if (combat::guards::find(id)) {
        ui::column(1);
        dodge::guard_link_card(id);
        ui::column(-1);
    }
}

const auto* nurse = kit::hero("nurse");
ui::Page nurse_page{"Heroes", nurse ? nurse->name : "Nurse Harrow", "General",
                    [] { show_ability("ability_nurse_healing_needles"); if (nurse) nurse_kit(*nurse); },
                    nurse ? portrait(*nurse) : ui::Icon::user};

ui::Page haze{"Combat", "Abilities", "Haze", [] { show_ability("ability_sleep_dagger"); }, ui::Icon::bolt, 0, 40};
ui::Page ivy{"Combat", "Abilities", "Ivy", [] { show_ability("citadel_ability_tengu_stone_form"); }, ui::Icon::bolt, 0, 40};
ui::Page shiv{"Combat", "Abilities", "Shiv", [] { show_ability("citadel_ability_shiv_killing_blow"); }, ui::Icon::bolt, 0, 40};
ui::Page talon{"Combat", "Abilities", "Grey Talon", [] { show_ability("ability_guided_arrow"); }, ui::Icon::bolt, 0, 40};
ui::Page vindicta{"Combat", "Abilities", "Vindicta", [] { show_ability("citadel_ability_hornet_snipe"); }, ui::Icon::bolt, 0, 40};

} // namespace
} // namespace gk::abilities
