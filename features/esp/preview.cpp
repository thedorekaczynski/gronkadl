// features/esp/preview.cpp - the Layout card on Visuals / Players: a hero
// with its ESP drawn by the same code as in a match (features/esp/elements),
// where each element is dragged to the side and slot it should take.
//
// Dragging: press on an element, move past an edge of the box to put it on
// that side (through the middle keeps the side it had), along the side to
// choose its slot. The rest of the layout moves out of the way while you
// drag, and the drop is saved (esp.layout.*).
//
// The hero is its real mesh with its idle loop (gfx/mesh, the meshes that
// tools/hero_models.py exports to artifacts/hero-models); without one, its
// card art. The arrows under it pick the hero.
#include "features/esp/elements.h"
#include "features/esp/marks.h"
#include "features/esp/preview.h"
#include "features/esp/settings.h"
#include "core/clock.h"
#include "game/kit.h"
#include "game/states.h"
#include "gfx/mesh.h"
#include "gfx/renderer.h"
#include "platform/events.h"
#include "ui/art.h"
#include "ui/ui.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace gk::esp {

namespace L = layout;

namespace {

constexpr float kSampleMetres = 27;   // how far the stage's hero stands

// The hero on the stage: a made-up enemy wearing the picked hero's kit, one
// ability counting down and the ultimate ready, as a match would show them.
game::Hero sample(const game::kit::Hero& k, float clock) {
    game::Hero h{};
    h.alive = h.known = h.enemy = true;
    h.health = 430;
    h.max_health = 720;
    snprintf(h.name, sizeof h.name, "%s", k.name);
    snprintf(h.player, sizeof h.player, "%s", "player");
    for (int i = 0; i < 4; ++i) {
        game::abilities::Slot& s = h.slot[i];
        s.kit = game::kit::signature(k, i);
        s.known = true;
        s.tiers = (int8_t)i;   // none bought on the first, all three on the ultimate
    }
    // The first ability: 8 s cooldowns, ready for 2 s between.
    const float start = std::floor(clock / 10) * 10;
    h.unspent = 1250;
    h.drop = {game::souls::Known::Exact, 640};
    h.slot[0].cooling = true;
    h.slot[0].cooldown_start = start;
    h.slot[0].cooldown_end = start + 8;
    // Invulnerable, so its status shows where it would go.
    const int inv = game::states::invulnerable.get();
    h.states.words = (uint8_t)std::min(game::modifiers::kMaxWords, (inv >> 5) + 1);
    h.states.bits[inv >> 5] |= 1u << (inv & 31);
    return h;
}

struct Drag {
    int element = -1;   // being dragged; -1 none
    Point grab{};       // the pointer's offset into its rect at the press
    int side = 0;
    bool moved = false;
};
Drag g_drag;

gfx::Mesh g_mesh;
int g_hero = -1;   // into kit::heroes(); -1 = not picked yet (Haze)
Rect g_box{};      // the last drawn box, and the next-hero arrow (layout_box)
Point g_next{};
bool g_fits = false;

const game::kit::Hero* stage_hero() {
    const auto all = game::kit::heroes();
    if (all.empty()) return nullptr;
    if (g_hero < 0 || g_hero >= (int)all.size()) {
        g_hero = 0;
        for (int i = 0; i < (int)all.size(); ++i)
            if (!strcmp(all[i].code, "haze")) g_hero = i;
    }
    return &all[g_hero];
}

// %APPDATA%\gronkadl\hero-models\<code>.ghm (tools/hero_models.py writes
// them), in UTF-8. Fixed, not the config folder: the meshes are a cache of
// the installed game, and the harness, which moves the config folder, uses
// them too.
std::string mesh_path(const char* code) {
    wchar_t home[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"APPDATA", home, MAX_PATH)) return {};
    char u8[MAX_PATH * 3]{};
    if (!WideCharToMultiByte(CP_UTF8, 0, home, -1, u8, sizeof u8, nullptr, nullptr)) return {};
    return std::string(u8) + "\\gronkadl\\hero-models\\" + code + ".ghm";
}

// No reading thread outlives the module.
void stop_reading() { g_mesh.wait(); }
GK_SUBSCRIBE(ev::shutdown, stop_reading, ev::order::last);

// A faint band along the side of the box an element would go to.
void side_band(gfx::Renderer& r, Rect b, int side, Color c) {
    const float t = 3;
    Rect band;
    switch (side) {
    case L::Left: band = {b.x - t - 1, b.y, t, b.h}; break;
    case L::Right: band = {b.r() + 1, b.y, t, b.h}; break;
    case L::Top: band = {b.x, b.y - t - 1, b.w, t}; break;
    default: band = {b.x, b.b() + 1, b.w, t}; break;
    }
    r.rect(band, c, 1.5f);
}

} // namespace

bool model_loading() { return g_mesh.state() == gfx::Mesh::State::Loading; }

void model_preview(Color front, Color back) {
    ui::card("Preview");
    const auto a = ui::area("model-preview", 284);
    if (!a.r) return;
    auto& r = *a.r;
    const Rect st = a.rect;
    const auto* k = stage_hero();
    const float wall = std::round(st.h * .52f);
    r.rect(st, rgb(0x14191e), 8);
    r.rect({st.x, st.y + wall, st.w, st.h - wall}, rgb(0x262d37), 6);
    if (k) {
        g_mesh.load(mesh_path(k->code).c_str());
        const float scale = r.scale();
        gfx::MeshShot s;
        s.time = now();
        s.height = st.h * .78f * scale;
        s.yaw = .42f;
        s.flat = true;
        s.foot = {st.w * .5f * scale, st.h * .9f * scale};
        s.color = front;
        s.covered = back;
        s.wall = wall * scale;
        s.clear = rgb(0x171c22);
        if (auto* view = g_mesh.render(r, (int)std::lround(st.w * scale), (int)std::lround(st.h * scale), s)) {
            r.texture(st, view, {1,1,1,1}, 8);
            r.line({st.x, st.y + wall}, {st.r(), st.y + wall}, rgb(0x596170), 1);
        } else {
            // A missing mesh cannot demonstrate the two model colors.
            r.rect(st, ui::colors().raised, 8);
            const auto& cell = k->card;
            const auto art = ui::art::icon(cell.x, cell.y, cell.w, cell.h, ui::art::Look::Picture);
            const Rect card{st.center().x - 44, st.y + wall - 60, 88, 120};
            ui::art::draw(r, card, art, {1, 1, 1, .75f}, 6);
            r.text_centered({st.x, card.b() + 8, st.w, 20},
                            g_mesh.state() == gfx::Mesh::State::Failed ? "3D model unavailable" : "Loading model",
                            ui::colors().label, ui::F_Small);
        }
    }
    r.text({st.x + 10, st.y + 9}, "Visible", front, ui::F_Small);
    r.text({st.x + 10, st.b() - 24}, back.a ? "Behind walls" : "Hidden", back.a ? back : ui::colors().muted, ui::F_Small);
    ui::end_area();
}

void layout_card() {
    const ui::Area a = ui::area("esp-layout-stage", 292);
    if (!a.r) return;
    gfx::Renderer& r = *a.r;
    const ui::Palette& pal = ui::colors();
    const Rect st = a.rect;

    // The stage: a dark room, with the hero picker on a strip at the bottom.
    r.rect(st, rgb(0x15171b), 8);
    constexpr float kHint = 28, kPicker = 36;
    const float strip_y = st.b() - kPicker;
    r.rect({st.x, strip_y, st.w, kPicker}, rgb(0x1d2026), 8);

    const game::kit::Hero* k = stage_hero();
    if (!k) { ui::end_area(); return; }
    const float clock = (float)std::fmod(now(), 1000.0);
    const game::Hero h = sample(*k, clock);

    // The hero in its box (feet on the bottom edge, head on the top, as the
    // ESP frames a real one), with everything around it centred in the room
    // between the hint and the picker: elements put under the box or beside
    // it take their room from the space, not from the picker.
    const Rect room{st.x + 8, st.y + kHint, st.w - 16, strip_y - 8 - (st.y + kHint)};
    float bh = std::round(room.h * .62f);
    Rect b{};
    for (;;) {
        b = {0, 0, std::round(bh * .42f), bh};
        Items at_origin;
        items_for(r, h, b, kSampleMetres, clock, at_origin);
        const L::Placed p = L::place(b, at_origin, kElementGap);
        Rect all = b;
        for (int e = 0; e < L::kElements; ++e)
            if (p.shown[e]) all = unite(all, p.rect[e]);
        // Keep the hero centred horizontally even with a portrait on one
        // side. Leave the picker clear as more labels stack above or below.
        const float excess = std::max(all.h - room.h, all.w - room.w);
        if (excess > 0 && bh > 48) {
            bh = std::max(48.f, bh - std::ceil(excess));
            continue;
        }
        const float left = room.x - all.x;
        const float right = std::max(left, room.r() - all.r());
        b.x = std::round(std::clamp(room.center().x - b.w * .5f, left, right));
        b.y = std::round(room.center().y - all.center().y);
        break;
    }
    const float bw = b.w;
    g_box = b;
    // A soft shadow where the feet stand.
    r.rect({b.center().x - bw * .75f, b.b() - 3, bw * 1.5f, 6}, rgb(0x000000, .35f), 3);
    g_mesh.load(mesh_path(k->code).c_str());
    const float s = r.scale();
    gfx::MeshShot shot;
    shot.yaw = .45f;   // a three-quarter turn reads as 3D
    shot.height = bh * s;
    shot.foot = {(b.center().x - st.x) * s, (b.b() - st.y) * s};
    shot.clear = rgb(0x15171b);
    shot.time = now();
    if (ID3D11ShaderResourceView* view = g_mesh.render(r, (int)std::lround(st.w * s), (int)std::lround(st.h * s), shot)) {
        r.texture(st, view, {1, 1, 1, 1}, 8);
    } else {
        // Still reading, or no mesh exported: the hero's card art.
        const float card_w = std::round(bh * (k->card.w / (float)std::max(1, (int)k->card.h)));
        const Rect card{std::round(b.center().x - card_w * .5f), b.y, card_w, bh};
        const ui::Icon pic = ui::art::icon(k->card.x, k->card.y, k->card.w, k->card.h, ui::art::Look::Picture);
        ui::art::draw(r, card, pic, {1, 1, 1, g_mesh.state() == gfx::Mesh::State::Loading ? .35f : .9f}, 6);
    }

    // The hero picker on its strip: < name >.
    const auto all = game::kit::heroes();
    const float pick_y = std::round(strip_y + kPicker * .5f);
    for (int side = 0; side < 2; ++side) {
        const Rect arrow{side ? st.r() - 34 : st.x + 10, pick_y - 12, 24, 24};
        if (side) g_next = arrow.center();
        const bool over = a.hovered && arrow.contains(a.mouse);
        if (over) r.rect(arrow, alpha(pal.text, .08f), 6);
        const float cx = arrow.center().x, cy = arrow.center().y, d = side ? 1.f : -1.f;
        r.line({cx - 2.5f * d, cy - 5}, {cx + 2.5f * d, cy}, over ? pal.text : pal.muted, 1.6f);
        r.line({cx + 2.5f * d, cy}, {cx - 2.5f * d, cy + 5}, over ? pal.text : pal.muted, 1.6f);
        if (over && a.pressed && !all.empty()) {
            g_hero = (g_hero + (int)d + (int)all.size()) % (int)all.size();
            g_drag = {};
        }
    }
    const char* note = g_mesh.state() == gfx::Mesh::State::Failed ? g_mesh.status() : nullptr;
    r.text_centered({st.x, pick_y - (note ? 15 : 9), st.w, 18}, k->name, pal.text, ui::F_Small);
    if (note) r.text_fit({st.x + 40, st.b() - 16}, note, pal.faint, ui::F_Small, st.w - 80);
    const Color c = box_visible.get();
    if (box) mark::box(r, b, c, box_style);

    // The saved layout, and where a drag would put things.
    Items items;
    items_for(r, h, b, kSampleMetres, clock, items);
    L::Placed saved;
    {
        // Laid out once without drawing, for hit tests and drop slots.
        saved = L::place(b, items, kElementGap);
    }
    int hovered = -1;
    for (int e = L::kElements - 1; e >= 0 && hovered < 0; --e)
        if (saved.shown[e] && expand(saved.rect[e], 3).contains(a.mouse) && a.hovered) hovered = e;

    if (a.pressed && hovered >= 0) {
        g_drag = {hovered, {a.mouse.x - saved.rect[hovered].x, a.mouse.y - saved.rect[hovered].y}, items[hovered].side, false};
    }
    Items shown_items;
    memcpy(&shown_items, &items, sizeof items);
    const bool dragging = g_drag.element >= 0 && (a.held || a.released);
    if (dragging) {
        const int e = g_drag.element;
        if (std::fabs(a.mouse.x - a.press_at.x) + std::fabs(a.mouse.y - a.press_at.y) > 3) g_drag.moved = true;
        g_drag.side = L::side_at(b, a.mouse, g_drag.side);
        const int order = L::order_at(saved, items, e, g_drag.side, a.mouse);
        L::move(shown_items, e, g_drag.side, order);
        side_band(r, b, g_drag.side, alpha(pal.accent, .7f));
        if (a.released) {
            if (g_drag.moved) save_spots(shown_items);
            g_drag = {};
        }
    } else if (!a.held) {
        g_drag = {};
    }

    L::Placed placed;
    draw_elements(r, h, b, c, kSampleMetres, clock, shown_items, &placed);
    Rect bounds = b;
    for (int e = 0; e < L::kElements; ++e)
        if (placed.shown[e]) bounds = unite(bounds, placed.rect[e]);
    g_fits = bounds.x >= st.x && bounds.r() <= st.r() && bounds.y >= st.y + kHint - 1 && bounds.b() < strip_y;

    // What can be grabbed, and what is held.
    if (dragging && g_drag.element >= 0) {
        const int e = g_drag.element;
        const Rect at = placed.rect[e];
        r.rect(expand(at, 3), alpha(pal.accent, .9f), 4, 1.5f);
        const Rect ghost{a.mouse.x - g_drag.grab.x, a.mouse.y - g_drag.grab.y, saved.rect[e].w, saved.rect[e].h};
        r.rect(expand(ghost, 3), alpha(pal.accent, .35f), 4);
    } else if (hovered >= 0) {
        r.rect(expand(placed.rect[hovered], 3), alpha(pal.text, .6f), 4, 1);
        r.text({st.x + 12, st.y + 10}, L::name(hovered), pal.muted, ui::F_Small);
    } else {
        r.text({st.x + 12, st.y + 8}, "Drag labels to move", pal.muted, ui::F_Small);
    }
    ui::end_area();
}

Rect layout_box() { return g_box; }
Point layout_next_arrow() { return g_next; }
bool layout_fits() { return g_fits; }

} // namespace gk::esp
