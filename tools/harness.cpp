// tools/harness.cpp - renders the menu offscreen (WARP, no window) through
// scripted input, and writes a PNG per state: the UI's visual test bench.
//
//   gk_harness.exe <out-dir> [scenario-substring]
//
// Every scenario starts from the same state; time advances 1/60 s per frame,
// so animations land in the same place every run.
#include "core/crash.h"
#include "core/log.h"
#include "core/clock.h"
#include "features/abilities/cast_live.h"
#include "features/abilities/marks_live.h"
#include "features/aim/limits.h"
#include "features/aim/live.h"
#include "features/aim/settings.h"
#include "features/esp/preview.h"
#include "features/esp/settings.h"
#include "features/chams/settings.h"
#include "features/crosshair/crosshair.h"
#include "features/crosshair/settings.h"
#include "features/dodge/dodge.h"
#include "features/mapdraw/settings.h"
#include "features/minimap/settings.h"
#include "features/parry/settings.h"
#include "features/scripts/scripts.h"
#include "game/angles.h"
#include "game/frame.h"
#include "game/properties.h"
#include "game/survival.h"
#include "game/world.h"
#include "script/host.h"
#include "script/net.h"
#include "script/store.h"
#include "gfx/input.h"
#include "gfx/renderer.h"
#include "platform/binds.h"
#include "platform/config.h"
#include "platform/events.h"
#include "platform/notice.h"
#include "tools/scene.h"
#include "ui/internal.h"
#include "ui/menu.h"
#include "ui/window.h"
#include "ui/pages.h"
#include "ui/prefs.h"
#include "ui/profile.h"
#include "ui/theme.h"
#include <d3d11.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;
using namespace gk;

namespace gk::hud {
extern cfg::Int keybinds_x, keybinds_y, notices_x, notices_y, spectators_x, spectators_y;
extern cfg::Bool keybinds_active_only, spectators_always;
}

namespace {

// Scripts run in step with the frames while a script scenario is on (their
// host runs here in place of its thread, on the clock run_for moves on).
bool g_script_steps = false;

// The wall clock, which advance() doesn't move: what a scenario really took.
double real_now() {
    LARGE_INTEGER f{}, t{};
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart / (double)f.QuadPart;
}

int failures = 0;

struct Bench {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Texture2D> target, staging;
    ComPtr<ID3D11RenderTargetView> rtv;
    int W = 0, H = 0;
    gfx::Renderer r;        // the menu and HUD, in logical units
    gfx::Renderer world;    // the backdrop and world features, in pixels: as the app has it
    int world_fonts = -1;
    gfx::Input in;
    double t = 1;
    std::string out;
    int shots = 0;
    // Draw a standard arrow at the mouse, `in.pointer` tall, so a shot shows
    // what the pointer covers (a tooltip's text, say).
    bool show_pointer = false;

    bool init() {
        const D3D_FEATURE_LEVEL want[] = {D3D_FEATURE_LEVEL_11_0};
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, want, 1,
                                     D3D11_SDK_VERSION, &dev, nullptr, &ctx))) return false;
        return r.init(dev.Get(), ctx.Get()) && world.init(dev.Get(), ctx.Get());
    }
    void size(int w, int h) {
        W = w; H = h;
        D3D11_TEXTURE2D_DESC d{};
        d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_RENDER_TARGET;
        target.Reset(); staging.Reset(); rtv.Reset();
        dev->CreateTexture2D(&d, nullptr, &target);
        dev->CreateRenderTargetView(target.Get(), nullptr, &rtv);
        d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        dev->CreateTexture2D(&d, nullptr, &staging);
    }

    // A stand-in for the game: a dusk scene with soft coloured light, so the
    // window's translucency and shadow read the way they do in a match.
    // Drawn in pixels on the world renderer, under everything.
    void backdrop() {
        gfx::Renderer& g = world;
        const float w = g.width(), h = g.height();
        g.set_layer(0);
        g.vgradient({0, 0, w, h * .55f}, rgb(0x3b4a63), rgb(0x8a7a7c));
        g.vgradient({0, h * .55f, w, h * .45f}, rgb(0x4a4642), rgb(0x23211f));
        g.shadow({w * .62f, h * .18f, w * .18f, h * .2f}, 200, 220, rgb(0xffcf8a, .55f), {0, 0});
        g.shadow({w * .08f, h * .6f, w * .3f, h * .25f}, 200, 160, rgb(0x2f6d8f, .5f), {0, 0});
        g.shadow({w * .55f, h * .62f, w * .25f, h * .2f}, 200, 140, rgb(0xa13d2d, .45f), {0, 0});
        for (int i = 0; i < 7; ++i) {
            const float x = w * (.1f + i * .13f), y = h * (.5f + (i % 3) * .04f);
            g.rect({x, y - 120 - i * 9.f, 34, 120 + i * 9.f}, rgb(0x1c1b1a, .55f), 3);
        }
    }

    // Whether the last frame built hasn't been drawn yet: shot() draws it.
    bool owed = false;

    // Builds a frame and, with `raster`, draws it at once.
    void frame(bool raster = true) {
        if (g_script_steps) script::step(now());
        // As app/render.cpp does it: the frame, the world, then HUD and menu on top.
        ev::frame.emit({(float)W, (float)H, t});
        if (ui::font_generation() != world_fonts) {
            world.set_fonts(ui::font_specs(), 1);
            world_fonts = ui::font_generation();
        }
        world.begin((float)W, (float)H, 1);
        backdrop();
        world.set_layer(0);
        ev::draw_world.emit(world);
        ui::begin(r, in, t, (float)W, (float)H);
        ev::draw_hud.emit(r);
        ui::draw_menu();
        if (show_pointer) {
            const Point p = in.mouse;
            const float h = in.pointer;
            const Point a = p, b = {p.x, p.y + h}, c = {p.x + h * .72f, p.y + h * .72f};
            r.set_layer(gfx::kLayerTop);
            r.triangle(a, b, c, rgb(0xffffff));
            const Point edge[3] = {a, b, c};
            r.polyline(edge, 3, rgb(0x111214), 1.2f, true);
        }
        ui::end();
        owed = true;
        if (raster) draw();
        t += 1.0 / 60;
    }
    // Draws the last frame built (software rendering: the costly part).
    void draw() {
        const float clear[4] = {0, 0, 0, 1};
        ctx->ClearRenderTargetView(rtv.Get(), clear);
        world.render(rtv.Get());
        r.render(rtv.Get());
        ui::profile::rendered(r.stats(), world.stats().batches);
        owed = false;
    }
    // Advance every input, layout and animation step. None is drawn: a shot
    // draws the last one. Direct frame() calls still draw every frame.
    void frames(int n) {
        static const bool all = getenv("GK_RASTER_ALL") != nullptr;
        for (int i = 0; i < n; ++i) frame(all);
    }

    // ---- input, in logical units ----
    LPARAM at(Point p) const {
        const float s = ui::scale();
        return MAKELPARAM((int)std::lround(p.x * s), (int)std::lround(p.y * s));
    }
    void move(Point p, int n = 1) { in.feed(WM_MOUSEMOVE, 0, at(p)); frames(n); }
    void click(Point p) {
        move(p, 2);
        // Only a second click in the same place can be a double-click.
        const double wait = in.press_time + .41 - now();
        if (wait > 0 && std::fabs(in.mouse.x - in.press_at.x) < 5 && std::fabs(in.mouse.y - in.press_at.y) < 5)
            advance(wait);
        in.feed(WM_LBUTTONDOWN, MK_LBUTTON, at(p)); frames(1);
        in.feed(WM_LBUTTONUP, 0, at(p)); frames(2);
    }
    void rclick(Point p) {
        move(p, 2);
        in.feed(WM_RBUTTONDOWN, MK_RBUTTON, at(p)); frames(1);
        in.feed(WM_RBUTTONUP, 0, at(p)); frames(2);
    }
    void drag(Point a, Point b, int steps = 8) {
        move(a, 2);
        in.feed(WM_LBUTTONDOWN, MK_LBUTTON, at(a)); frames(1);
        for (int i = 1; i <= steps; ++i) {
            const float k = (float)i / steps;
            in.feed(WM_MOUSEMOVE, MK_LBUTTON, at({a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k})); frames(1);
        }
        in.feed(WM_LBUTTONUP, 0, at(b)); frames(2);
    }
    // A drag that stays held, for a shot of what shows only mid-drag; end it with release().
    void hold(Point a, Point b, int steps = 8) {
        move(a, 2);
        in.feed(WM_LBUTTONDOWN, MK_LBUTTON, at(a)); frames(1);
        for (int i = 1; i <= steps; ++i) {
            const float k = (float)i / steps;
            in.feed(WM_MOUSEMOVE, MK_LBUTTON, at({a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k})); frames(1);
        }
        frames(2);
    }
    void release(Point b) { in.feed(WM_LBUTTONUP, 0, at(b)); frames(2); }
    void key(int vk, bool ctrl = false) {
        if (ctrl) in.feed(WM_KEYDOWN, VK_CONTROL, 0);
        in.feed(WM_KEYDOWN, vk, 0); frames(1);
        in.feed(WM_KEYUP, vk, 0);
        if (ctrl) in.feed(WM_KEYUP, VK_CONTROL, 0);
        frames(1);
    }
    void type(const char* s) { for (; *s; ++s) in.feed(WM_CHAR, (WPARAM)(unsigned char)*s, 0); frames(2); }
    void wheel(Point p, float notches) {
        move(p);
        in.feed(WM_MOUSEWHEEL, MAKEWPARAM(0, (short)(notches * WHEEL_DELTA)), at(p)); frames(1);
    }

    // The rect of the last frame's item labelled `label` (of `kind`, if given).
    Rect item(const char* label, char kind = 0) const {
        for (const auto& it : ui::detail::g.items)
            if (!strcmp(it.label, label) && (!kind || it.kind == kind)) return it.rect;
        ++failures;
        fprintf(stderr, "  ! no item \"%s\" (%c)\n", label, kind ? kind : '*');
        return {};
    }
    Point center(const char* label, char kind = 0) const { return item(label, kind).center(); }
    // Whether the last frame's page column lists `name`.
    bool listed(const char* name) const {
        for (const auto& it : ui::detail::g.items)
            if (it.kind == 'p' && !strcmp(it.label, name)) return true;
        return false;
    }

    // Saves the frame, cropped to the menu window plus its shadow (or `crop`).
    std::vector<uint8_t> shot(const char* name, Rect crop = {}) {
        if (owed) draw();
        if (crop.empty()) {
            // The window and anything open over it, plus room for shadows.
            Rect m = ui::menu_rect();
            auto include = [&](Rect p) {
                if (p.empty()) return;
                if (m.empty()) { m = p; return; }
                const float x = std::min(m.x, p.x), y = std::min(m.y, p.y);
                m = {x, y, std::max(m.r(), p.r()) - x, std::max(m.b(), p.b()) - y};
            };
            for (int i = 0; i < ui::detail::g.npop; ++i) include(ui::detail::g.pops[i].rect);
            include(ui::detail::g.tip_rect);
            for (const auto& it : ui::detail::g.items)
                if (it.kind == 'w') include(it.rect);
            crop = m.empty() ? Rect{0, 0, r.width(), r.height()} : expand(m, 40);
            crop = intersect(crop, {0, 0, r.width(), r.height()});
        }
        const float s = ui::scale();
        const int x0 = (int)(crop.x * s), y0 = (int)(crop.y * s);
        const int cw = std::min(W - x0, (int)(crop.w * s)), ch = std::min(H - y0, (int)(crop.h * s));
        if (x0 < 0 || y0 < 0 || cw <= 0 || ch <= 0) {
            ++failures;
            fprintf(stderr, "  ! invalid crop for %s\n", name);
            return {};
        }
        const D3D11_BOX region{(UINT)x0, (UINT)y0, 0, (UINT)(x0 + cw), (UINT)(y0 + ch), 1};
        ctx->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, target.Get(), 0, &region);
        D3D11_MAPPED_SUBRESOURCE map{};
        if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) {
            ++failures;
            fprintf(stderr, "  ! could not capture %s\n", name);
            return {};
        }
        std::vector<uint8_t> bgr((size_t)cw * ch * 3);
        for (int y = 0; y < ch; ++y) {
            const uint8_t* row = (const uint8_t*)map.pData + (size_t)y * map.RowPitch;
            for (int x = 0; x < cw; ++x) memcpy(&bgr[((size_t)y * cw + x) * 3], row + x * 4, 3);
        }
        ctx->Unmap(staging.Get(), 0);
        char file[512];
        snprintf(file, sizeof file, "%s\\%02d-%s.png", out.c_str(), ++shots, name);
        if (!save_png(file, bgr.data(), cw, ch)) {
            ++failures;
            fprintf(stderr, "  ! could not write %s\n", file);
            return {};
        }
        printf("  %s\n", file);
        return bgr;
    }

    static bool save_png(const char* path, const uint8_t* bgr, int w, int h) {
        ComPtr<IWICImagingFactory> f;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) return false;
        wchar_t wpath[512];
        if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, 512)) return false;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> enc;
        ComPtr<IWICBitmapFrameEncode> frame;
        WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;
        return SUCCEEDED(f->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(wpath, GENERIC_WRITE)) &&
               SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
               SUCCEEDED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
               SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
               SUCCEEDED(frame->SetSize(w, h)) && SUCCEEDED(frame->SetPixelFormat(&fmt)) &&
               IsEqualGUID(fmt, GUID_WICPixelFormat24bppBGR) &&
               SUCCEEDED(frame->WritePixels(h, w * 3, w * h * 3, (BYTE*)bgr)) &&
               SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
    }
};

Bench B;

// Back to a known state between scenarios.
void reset() {
    // Window moves, resizes and closed-menu previews must not move a later
    // scenario's hit targets or put the menu over a HUD capture.
    ui::show_menu(true);
    for (auto path : {"menu.x", "menu.y", "menu.w", "menu.h"})
        if (auto* var = cfg::Var::find(path)) var->reset();
    ui::detail::close_all_popovers();
    ui::detail::g.focus = ui::detail::g.capture = 0;
    B.move({4, 4}, 1);
    B.frames(30);
}

// Draws the world from tools/scene instead of the (absent) game, or stops.
void esp_scene(bool on, bool full = false, bool healing = false, const char* playing = nullptr) {
    static game::World world;
    static game::Matrix matrix;
    if (!on) { game::fake_frame(nullptr, nullptr); return; }
    scene::build(world);
    if (playing) snprintf(world.local.hero, sizeof world.local.hero, "%s", playing);
    if (healing) {
        snprintf(world.local.hero, sizeof world.local.hero, "Nurse Harrow");
        world.local.clip = game::weapon::Clip::Needles;
    }
    if (full) {
        for (const char* name : {"Grey Talon", "Deadman Danny", "Wraith"}) {
            const auto* hero = game::kit::hero_named(name);
            if (!hero || world.heroes == game::kMaxHeroes) continue;
            auto& enemy = world.hero[world.heroes++];
            enemy = world.hero[0];
            enemy.handle += world.heroes;
            snprintf(enemy.name, sizeof enemy.name, "%s", name);
            for (int i = 0; i < 4; ++i) enemy.slot[i].kit = game::kit::signature(*hero, i);
        }
    }
    const scene::Camera c = scene::camera();
    matrix = game::look(c.eye, c.pitch, c.yaw, c.fov, {(float)B.W, (float)B.H});
    game::fake_frame(&world, &matrix);
}

void go(const char* category, const char* page, const char* tab = nullptr) {
    B.click(B.center(category, 'n'));
    if (page) B.click(B.center(page, 'p'));
    // A page with one tab has no tab bar: there's nothing to click.
    if (tab) {
        B.frames(2);
        bool bar = false;
        for (const auto& it : ui::detail::g.items) bar |= it.kind == 'a';
        if (bar) B.click(B.center(tab, 'a'));
    }
    B.move({4, 4});
    B.frames(30);
}

// A setting by path, as the config file would set it.
void set(const char* path, const char* value) {
    cfg::Var* v = cfg::Var::find(path);
    if (!v || !v->parse(value)) {
        ++failures;
        fprintf(stderr, "  ! can't set %s to %s\n", path, value);
    }
    B.frames(2);
}

// Opens a hero's page, scrolling the page column until its row is in view.
void open_hero(const char* name) {
    go("Heroes", nullptr);
    const Rect m = ui::menu_rect();
    const Point column{m.x + ui::detail::M().rail_w + ui::detail::M().column_w * .5f, m.y + m.h * .5f};
    B.wheel(column, 40);   // the column keeps its scroll: back to the top first
    B.frames(30);
    for (int i = 0; i < 20; ++i) {
        for (const auto& it : ui::detail::g.items)
            if (it.kind == 'p' && !strcmp(it.label, name) && it.rect.y >= m.y + ui::detail::M().header_h &&
                it.rect.b() < m.b() - 8) {
                B.click(it.rect.center());
                B.move({4, 4});
                B.frames(30);
                return;
            }
        B.wheel(column, -2);
        B.frames(12);
    }
    ++failures;
    fprintf(stderr, "  ! no hero page \"%s\"\n", name);
}

// What silent aim publishes mid-engagement (features/aim/live.h), stamped
// now: the page treats a state older than a second as no commands at all.
void aim_live() {
    aim::Live L;
    L.time = now();
    L.state = "Aiming";
    L.phase = "turning";
    L.has_point = L.locked = true;
    snprintf(L.target, sizeof L.target, "Haze");
    L.in_fov = 2;
    L.writes = 418;
    aim::live.back() = L;
    aim::live.publish();
}

// Silent aim mid-turn onto Haze's head in the scene: the lock and the last
// corrections, each a little older and nearer the target.
void aim_engaged() {
    static game::World w;
    scene::build(w);
    aim::Live L;
    L.time = now();
    L.state = "Aiming";
    L.has_point = L.locked = true;
    L.point = w.hero[0].head;
    snprintf(L.target, sizeof L.target, "%s", w.hero[0].name);
    // The turn so far: eight commands, each a little further toward the head.
    const scene::Camera c = scene::camera();
    game::Angles to;
    game::angles_to(c.eye, L.point, to);
    const game::Angles full = game::delta({c.pitch, c.yaw}, to);
    for (int i = 0; i < 8; ++i) {
        const float k = (float)(i + 1) / 8;
        L.stroke(L.time - .05 * (7 - i), full.pitch * k * k, full.yaw * k);   // a slight arc, not a ruler
    }
    aim::live.back() = L;
    aim::live.publish();
}

// The hero cards' marks over the scene's enemies: one each kind, and a
// stack of two.
void marks_engaged() {
    static game::World w;
    scene::build(w);
    abilities::MarksLive L;
    L.time = now();
    // Each mark is its ability's icon in the mark's colour; a value under it
    // when it has a number (features/abilities/marks.cpp).
    struct Mark { const char* ability; Color color; const char* value; };
    struct Want { const char* hero; Mark a, b, c; };
    // Haze's third: a Ready mark (an aimed ability that lands now).
    const Want want[] = {
        {"Haze", {"citadel_ability_hornet_snipe", rgb(0x5ee07a), "48%"},
         {"citadel_ability_shiv_killing_blow", rgb(0x5ee07a), ""}, {"ability_sleep_dagger", rgb(0x5ee07a), ""}},
        {"Abrams", {"citadel_ability_hornet_snipe", rgb(0xffd166), "62%"}, {"ability_guided_arrow", rgb(0xff4848), "21m"},
         {nullptr, {}, ""}},
        {"Vyper", {"citadel_ability_hornet_snipe", rgb(0xffd166), "85%"}, {"ability_guided_arrow", rgb(0xffa32c), ""},
         {nullptr, {}, ""}},
    };
    auto put = [](abilities::Tag& t, const Mark& m) {
        t.kit = game::kit::ability(m.ability);
        t.color = m.color;
        snprintf(t.value, sizeof t.value, "%s", m.value);
    };
    for (int i = 0; i < w.heroes && L.n < game::kMaxHeroes; ++i)
        for (const Want& x : want) {
            if (std::strcmp(w.hero[i].name, x.hero) != 0) continue;
            abilities::HeroMarks& m = L.hero[L.n++];
            m.handle = w.hero[i].handle;
            put(m.tag[0], x.a);
            put(m.tag[1], x.b);
            m.n = 2;
            if (x.c.ability) put(m.tag[m.n++], x.c);
        }
    abilities::marks_live.back() = L;
    abilities::marks_live.publish();
}

// A Developer page. The category is hidden until its preference is on, so
// each scenario turns it on: any of them can run alone.
void dev(const char* page, const char* tab = nullptr) {
    ui::prefs::developer.set(true);
    B.frames(2);
    go("Developer", page, tab);
}

// ---- scripts: the shipped examples, installed fresh, over the scene ----

game::World g_script_world;
game::properties::Snapshot g_script_values;
game::players::Snapshot g_script_players;
game::Matrix g_script_matrix;

// Frames, drawn only at the end, until the hero model being read on its own
// thread is in (at most 3 s).
void settle_model() {
    for (int i = 0; i < 600; ++i) {
        B.frame(false);
        if (i >= 2 && !esp::model_loading()) break;
        Sleep(5);
    }
    B.frames(2);
}

// Frames through `seconds` on the clock (the script host's): the clock is
// moved on (core/clock advance) rather than waited for. A frame every 0.1 s
// (the scripts' tick), then the last 0.2 s a frame's time apart so motion
// settles; only the last frame is drawn.
void run_for(double seconds) {
    constexpr double kCoarse = .1, kFine = 1.0 / 60, kSettle = .2;
    const int coarse = std::max(0, (int)std::floor((seconds - kSettle) / kCoarse));
    for (int i = 0; i < coarse; ++i) {
        advance(kCoarse);
        B.frame(false);
    }
    const int fine = std::max(1, (int)std::ceil((seconds - coarse * kCoarse) / kFine));
    for (int i = 0; i < fine; ++i) {
        advance(kFine);
        B.frame(false);
    }
}

std::shared_ptr<const script::View> script_view(const char* file) {
    std::vector<std::shared_ptr<const script::View>> list;
    script::views(list);
    for (const auto& v : list)
        if (v->file == file) return v;
    ++failures;
    fprintf(stderr, "  ! no script %s\n", file);
    return nullptr;
}

// What met-before and session would have kept from earlier matches: three of
// the scene's players met before (one on another account), and two matches
// logged today. Written the way the scripts write their stores.
void seed_script_data(const std::filesystem::path& dir) {
    using nlohmann::json;
    const double t = (double)time(nullptr);
    const double day = 86400;
    const std::string me = "76561190000000001", alt = "76561190000000099";   // the scene's ids: below real accounts
    json met = {
        {"accounts", {{me, {{"name", "nightowl"}, {"first", t - 90 * day}, {"last", t}, {"matches", 140}}},
                      {alt, {{"name", "owl_two"}, {"first", t - 40 * day}, {"last", t - 2 * day}, {"matches", 31}}}}},
        {"p:76561190000000002", {{"names", {{"Pebble", t - 2 * day}, {"pebbles", t - 9 * day}}}, {"heroes", {{"Abrams", 2}, {"Kelvin", 1}}},
                                 {"matches", 3}, {"first", t - 9 * day}, {"last", t - 2 * day}, {"with", 2}, {"against", 1},
                                 {"by", {{me, 1}, {alt, 2}}}, {"last_by", alt}}},
        {"p:76561190000000007", {{"names", {{"moth.exe", t - 5 * 3600}}}, {"heroes", {{"Vindicta", 5}}}, {"matches", 5},
                                 {"first", t - 20 * day}, {"last", t - 5 * 3600}, {"with", 1}, {"against", 4},
                                 {"by", {{me, 5}}}, {"last_by", me}}},
        {"p:76561190000000009", {{"names", {{"GLASSHOUSE", t - 21 * day}}}, {"heroes", {{"Shiv", 1}}}, {"matches", 1},
                                 {"first", t - 21 * day}, {"last", t - 21 * day}, {"with", 0}, {"against", 1},
                                 {"by", {{me, 1}}}, {"last_by", me}}},
    };
    char today[16];
    const time_t now_t = (time_t)t;
    tm local{};
    localtime_s(&local, &now_t);
    strftime(today, sizeof today, "%Y-%m-%d", &local);
    const json best = {{"started", t - 3 * 3600}, {"ended", t - 3 * 3600 + 1960}, {"hero", "Haze"}, {"kills", 14},
                       {"deaths", 3}, {"assists", 9}, {"souls", 46200}};
    json session = {
        {"totals", {{"matches", 141}, {"seconds", 141 * 1850}, {"kills", 1012}, {"deaths", 688}, {"assists", 1190}, {"souls", 5.1e6}}},
        {"days", {{today, {{"matches", 2}, {"seconds", 3720}, {"kills", 21}, {"deaths", 9}, {"assists", 17}, {"souls", 83900},
                           {"best", best}}}}},
    };
    json birds = {
        {"last_account", me},
        {"account:" + me, {{"first", t - 60 * day}, {"original", "nightowl"}, {"changes", 7},
                           {"name", "4,182,771,093,560,214 more birds"}, {"at", t - 2 * 3600}}},
        {"account:" + alt, {{"first", t - 30 * day}, {"original", "owl_two"}, {"changes", 3},
                            {"name", "8,733,101,449,025,616 more birds"}, {"at", t - 5 * day}}},
    };
    const json names = nlohmann::json::array({
        {{"at", t - 5 * day}, {"account", alt}, {"from", "owl_two"}, {"to", "8,733,101,449,025,616 more birds"}, {"why", "after a match"}, {"ok", true}},
        {{"at", t - 2 * 3600}, {"account", me}, {"from", "3,640,518,927,301,885 more birds"},
         {"to", "4,182,771,093,560,214 more birds"}, {"why", "after a match"}, {"ok", true}},
    });
    std::string log;
    for (int i = 0; i < 8; ++i) {
        json row = names[0];
        row["at"] = t - (14 - i) * day;
        row["from"] = "Finch" + std::to_string(i);
        row["to"] = "Finch" + std::to_string(i + 1);
        row["style"] = "My list";
        row["account"] = i < 6 ? me : alt;
        log += row.dump() + "\n";
    }
    for (const auto& row : names) log += row.dump() + "\n";
    std::error_code ec;
    std::string error;
    std::filesystem::create_directories(dir / "data" / "met-before", ec);
    std::filesystem::create_directories(dir / "data" / "session", ec);
    script::write_atomic(dir / "data" / "met-before" / "store.json", met.dump(1), error);
    script::write_atomic(dir / "data" / "session" / "store.json", session.dump(1), error);
    script::write_atomic(dir / "data" / "more-birds" / "store.json", birds.dump(1), error);
    script::write_atomic(dir / "data" / "more-birds" / "logs" / "names.jsonl", log, error);
}

// Every shipped script installed into an empty folder (as on a first run),
// the scene's match published as the game's, CoinGecko made up. `on`: each
// turned on, and run until their first answers are in.
void scripts_on(bool on) {
    std::error_code ec;
    const std::filesystem::path dir = std::filesystem::path(B.out) / "scripts";
    std::filesystem::remove_all(dir, ec);
    script::net::fake(scene::coingecko);
    scene::players(g_script_players);
    scene::avatars(g_script_players);
    game::players::fake(&g_script_players);
    scene::build(g_script_world);
    scene::props(g_script_world);
    scene::abilities(g_script_world, g_script_values);
    scene::as_haze(g_script_world, g_script_values);
    game::properties::publish(g_script_values);
    // The made-up heroes have no entities to read saves from: none held.
    game::fake_saves(&game::kNoSaves);
    g_script_world.time = now();
    game::world::publish(g_script_world);
    const scene::Camera c = scene::camera();
    g_script_matrix = game::look(c.eye, c.pitch, c.yaw, c.fov, {(float)B.W, (float)B.H});
    game::fake_frame(&g_script_world, &g_script_matrix);
    script::start_manual(dir.string());
    g_script_steps = true;
    B.frames(4);
    seed_script_data(dir);
    if (!on) return;
    std::vector<std::shared_ptr<const script::View>> list;
    script::views(list);
    for (const auto& v : list) script::turn_on(v->file);
    // Crypto's four requests go out one a second.
    run_for(5);
}

// Same scene, with and without a window. Warm up before taking samples.
void window_cost(const char* state, bool expected) {
    B.move({4, 4}, 10);
    ui::profile::reset();
    size_t calls = 0, floating = 0;
    constexpr int frames = 30;
    for (int i = 0; i < frames; ++i) {
        B.frame();
        const auto& d = ui::profile::draws();
        size_t extra = 0;
        for (const auto& w : d.windows) extra += w.calls;
        if (d.total != d.world + d.hud + d.menu + d.overlays + extra || (extra > 0) != expected) {
            ++failures;
            fprintf(stderr, "  ! draw attribution: %s\n", state);
            return;
        }
        calls += d.total;
        floating += extra;
    }
    const auto total = ui::profile::menu();
    double window_us = 0;
    for (const auto& row : ui::profile::rows())
        if (row.card.empty() && row.page.starts_with("Window / ")) window_us += row.avg_us;
    if (expected && window_us <= 0) ++failures;
    fprintf(stderr, "  %s: menu %.3f ms, windows %.3f ms, %.1f draws (%.1f windows), %d frames\n",
            state, total.avg_us / 1000, window_us / 1000, (double)calls / frames, (double)floating / frames, frames);
}

void scripts_off() {
    script::turn_all_off();
    B.frames(4);
    g_script_steps = false;
    script::net::fake(nullptr);
    game::players::fake(nullptr);
    game::fake_saves(nullptr);
    game::fake_frame(nullptr, nullptr);
    game::World empty;
    game::world::publish(empty);
    g_script_values = {};
    game::properties::publish(g_script_values);
    B.frames(4);
}

// Puts a script's panel (by its hud.panel / hud.list order) at x, y.
void put_panel(const char* file, int panel, int x, int y) {
    auto v = script_view(file);
    if (!v || !v->box || panel >= (int)v->box->panels.size()) return;
    v->box->panels[(size_t)panel]->x->set(x);
    v->box->panels[(size_t)panel]->y->set(y);
}

// The first graph in a script's canvas panel, on screen.
Rect graph_on_screen(const char* file, int panel) {
    auto v = script_view(file);
    const Rect body = scripts::panel_body_of(file, panel);
    if (!v || !v->box || body.empty()) return {};
    std::lock_guard lk(v->box->mu);
    const auto& f = v->box->frame;
    if (!f) return {};
    for (const auto& pd : f->panels) {
        if (pd.panel != panel) continue;
        for (uint32_t i = 0; i < pd.ops; ++i) {
            const script::Op& op = f->ops[pd.first_op + i];
            if (op.kind == script::Op::Graph) return {body.x + op.x, body.y + op.y, op.w, op.h};
        }
    }
    return {};
}

struct Scenario { const char* name; std::function<void()> run; };

} // namespace

int main(int argc, char** argv) {
    static const auto fits = [](const char* page, bool preview = false) {
        const float overflow = ui::content_overflow();
        if (overflow > .5f || (preview && !esp::layout_fits())) {
            fprintf(stderr, "  ! %s overflow %.1f, preview fits %d\n", page, overflow, esp::layout_fits());
            ++failures;
        }
    };
    // A tooltip shown, and none of it under the pointer's arrow.
    static const auto pointer_clear = [](const char* where) {
        const Rect tip = ui::detail::g.tip_rect;
        const Point p = B.in.mouse;
        const float h = B.in.pointer;
        const Rect arrow{p.x, p.y, h * .72f, h};
        if (tip.empty()) {
            fprintf(stderr, "  ! no tooltip at %s\n", where);
            ++failures;
        } else if (!intersect(tip, arrow).empty()) {
            fprintf(stderr, "  ! the tooltip at %s is under the pointer\n", where);
            ++failures;
        }
    };
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    B.out = argc > 1 ? argv[1] : "shots";
    const char* only = argc > 2 ? argv[2] : nullptr;
    CreateDirectoryA(B.out.c_str(), nullptr);
    char cfgdir[600];
    snprintf(cfgdir, sizeof cfgdir, "%s\\config", B.out.c_str());
    config::set_folder(cfgdir);
    char logdir[600];
    snprintf(logdir, sizeof logdir, "%s\\logs", B.out.c_str());
    log::open(logdir);
    crash::install();
    if (!B.init()) { fprintf(stderr, "device: %s\n", B.r.error()); return 1; }
    B.size(1920, 1080);

    // Some state, so pages show their live parts.
    aim::enabled.set(true);
    // Nothing ships bound; these are binds a user added, so the chips show.
    binds::set(&aim::enabled, VK_XBUTTON2, binds::Mode::Toggle);
    binds::set(&esp::enabled, VK_F2, binds::Mode::Toggle);

    ui::show_menu(true);
    B.frames(30);

    const std::vector<Scenario> list = {
        {"aim", [] { go("Combat", "Aim", "General"); B.shot("aim"); }},
        {"aim-profiles", [] {
            aim::unsafe_mode.set(true);   // Hit chance past 75 (aim-locked covers it off)
            go("Combat", "Aim", "General");
            B.click(B.center("Backtrack", 't'));
            if (!aim::backtrack) {
                ++failures;
                fprintf(stderr, "  ! Backtrack missing or unavailable on Combat / Aim\n");
            }
            aim::backtrack.reset();
            const auto choose = [](int key) {
                const Rect r = B.item("Profile", 'c');
                B.click({r.r() - 20, r.center().y});
                B.key(key); B.key(VK_RETURN);
                B.move({4, 4}, 20);
            };
            const auto edit = [](const char* value) {
                const Rect r = B.item("Hit chance");
                B.click({r.r() - 16, r.y + 13});
                B.type(value); B.key(VK_RETURN);
                B.move({4, 4}, 20);
            };
            choose(VK_UP);
            edit("42");
            fits("Aim"); B.shot("aim-legit");
            choose(VK_DOWN);
            edit("91");
            B.shot("aim-aggressive");
            choose(VK_UP);
            if (aim::profile != aim::Legit || aim::legit_chance != 42 || aim::aggressive_chance != 91) {
                fprintf(stderr, "  ! switching smoothing profiles lost a hit chance\n");
                ++failures;
            }
            aim::mode.set(aim::Observe);
            B.frames(20); B.shot("aim-observe");
            aim::mode.reset();
            aim::profile.reset();
            aim::legit_chance.reset();
            aim::aggressive_chance.reset();
            aim::unsafe_mode.reset();
            esp_scene(true);
            B.frames(18); fits("Aim in a match"); B.shot("aim-in-match");
            esp_scene(false);
        }},
        {"aim-locked", [] {
            // Without Unsafe mode: Head greyed out in Aim point's list and
            // never picked, Hit chance ending at 75, Limit headshots on and
            // locked, the ceiling ending at 45.
            aim::unsafe_mode.reset();
            aim::hold_limits();
            aim::hit_chance(aim::profile.get()).set(50);
            go("Combat", "Aim", "General");
            fits("Aim, locked"); B.shot("aim-locked");
            // The list's rows, from the top: Head, Chest, Pelvis. A click on
            // Pelvis that takes proves the clicks land; Head's must not.
            const Rect r = B.item("Aim point");
            const auto row_y = [&](int k) { return r.b() + 6 + ui::detail::M().item_h * (k + .5f); };
            B.click({r.r() - 40, r.center().y}); B.frames(20);
            B.move({r.r() - 40, row_y(0)}); B.frames(30); B.shot("aim-locked-head");
            B.click({r.r() - 40, row_y(0)}); B.frames(10);
            if (aim::point != aim::Chest) {
                ++failures;
                fprintf(stderr, "  ! Head was picked without Unsafe mode\n");
            }
            B.key(VK_ESCAPE); B.move({4, 4}, 20);
            B.click({r.r() - 40, r.center().y}); B.frames(20);
            B.click({r.r() - 40, row_y(2)}); B.frames(10); B.move({4, 4}, 20);
            if (aim::point != aim::Pelvis) {
                ++failures;
                fprintf(stderr, "  ! Pelvis wasn't picked from Aim point's list: the clicks miss the rows\n");
            }
            const Rect hc = B.item("Hit chance");
            B.click({hc.r() - 16, hc.y + 13}); B.type("91"); B.key(VK_RETURN); B.move({4, 4}, 20);
            if (aim::hit_chance(aim::profile.get()).stored() != 75) {
                ++failures;
                fprintf(stderr, "  ! Hit chance took %d for 91 without Unsafe mode (75 expected)\n",
                        aim::hit_chance(aim::profile.get()).stored());
            }
            if (!aim::limit_heads.stored()) {
                ++failures;
                fprintf(stderr, "  ! Limit headshots is off without Unsafe mode\n");
            }
            B.click(B.center("Limit headshots", 'g')); B.frames(20); B.shot("aim-locked-ceiling");
            B.key(VK_ESCAPE); B.move({4, 4}, 20);
            // Unsafe mode is on Settings / Menu, not on the aim page.
            go("Settings", "Menu", "General");
            fits("Settings, Unsafe mode"); B.shot("settings-unsafe");
            B.click(B.center("Unsafe mode", 't')); B.frames(10); B.move({4, 4}, 20);
            if (!aim::unsafe_mode) {
                ++failures;
                fprintf(stderr, "  ! Unsafe mode's toggle on Settings / Menu didn't switch it on\n");
            }
            go("Combat", "Aim", "General");
            B.frames(20); B.shot("aim-unsafe");
            for (cfg::Var* v : std::initializer_list<cfg::Var*>{&aim::unsafe_mode, &aim::point,
                                                                 &aim::legit_chance, &aim::aggressive_chance,
                                                                 &aim::limit_heads, &aim::head_ceiling})
                v->reset();
        }},
        {"hover", [] { go("Combat", "Aim", "General"); B.move(B.center("Visible only")); B.frames(12); B.shot("hover"); }},
        {"tooltip", [] {
            // The pointer drawn as the game shows it, and the tooltip kept
            // clear of it: anywhere along a row, and beside a sidebar icon.
            B.show_pointer = true;
            go("Combat", "Aim", "General");
            const Point row = B.center("Visible only");
            B.move(row);
            B.frames(45);
            B.shot("tooltip");
            pointer_clear("a row's middle");
            B.move({row.x, row.y + 9});
            B.frames(45);
            B.shot("tooltip-low");
            pointer_clear("a row's bottom edge");
            const Rect menu = ui::menu_rect();
            B.move({menu.x + 22, menu.y + 140});
            B.frames(45);
            B.shot("tooltip-sidebar");
            pointer_clear("a sidebar icon");
            B.show_pointer = false;
        }},
        {"gear", [] { go("Visuals", "Players", "ESP"); B.click(B.center("Box", 'g')); B.frames(20); B.shot("gear"); }},
        {"heads-gear", [] {
            go("Combat", "Aim", "General");
            B.click(B.center("Limit headshots", 'g')); B.frames(20); B.shot("heads-gear");
            B.key(VK_ESCAPE); B.frames(10);
        }},
        // Every kind but heroes behind one row: the gear, and the row saying
        // what is on once some are.
        {"aim-targets", [] {
            go("Combat", "Aim", "General");
            B.click(B.center("Others", 'g')); B.frames(20); B.shot("aim-targets-gear");
            B.click(B.center("Deadheads", 't')); B.click(B.center("Ghouls", 't'));
            B.key(VK_ESCAPE); B.frames(20);
            if (!aim::deadheads || !aim::ghouls) {
                ++failures;
                fprintf(stderr, "  ! Deadheads or Ghouls missing from the Others gear\n");
            }
            fits("Aim targets"); B.shot("aim-targets-on");
            aim::troopers.set(true);
            aim::orbs.set(true);
            B.frames(20); fits("Aim targets, all"); B.shot("aim-targets-all");
            B.click(B.center("Heroes", 'g')); B.frames(20); B.shot("aim-heroes-gear");
            B.key(VK_ESCAPE); B.frames(10);
            aim::deadheads.reset();
            aim::ghouls.reset();
            aim::troopers.reset();
            aim::orbs.reset();
        }},
        {"screen", [] { go("Visuals", "World"); B.shot("screen"); fits("World, screen effects"); }},
        {"select", [] {
            go("Combat", "Aim", "General");
            const Rect r = B.item("Aim point");
            B.click({r.r() - 40, r.center().y}); B.frames(20); B.shot("select");
            B.move({r.r() - 40, r.b() + 50}); B.frames(10); B.shot("select-hover");
        }},
        {"context", [] { go("Combat", "Aim", "General"); B.rclick(B.center("Visible only")); B.frames(20); B.shot("context"); }},
        {"context-bound", [] { go("Combat", "Aim", "General"); B.rclick(B.center("Aim", 't')); B.frames(20); B.shot("context-bound"); }},
        {"color", [] {
            go("Combat", "Aim", "General");
            const Rect r = B.item("FOV circle");
            B.click({r.r() - 53, r.center().y}); B.frames(20); B.shot("color");   // swatch: left of the switch
        }},
        {"slider-edit", [] {
            go("Combat", "Aim", "General");
            const Rect r = B.item("Field of view");
            B.click({r.r() - 16, r.y + 13}); B.frames(4); B.shot("slider-edit");
            B.type("45"); B.shot("slider-typed");
            B.key(VK_RETURN); B.frames(20); B.shot("slider-committed");
        }},
        {"slider-drag", [] {
            go("Combat", "Aim", "General");
            const Rect r = B.item("Field of view");
            B.drag({r.x + r.w * .2f, r.b() - 10}, {r.x + r.w * .6f, r.b() - 10});
            B.frames(2); B.shot("slider-drag");
        }},
        {"keybind", [] {
            // Adding a bind the way a user does: right-click the switch, the
            // Key chip, a key. Delete on the chip takes it off again.
            go("Combat", "Aim", "General");
            binds::set(&aim::enabled, 0, binds::Mode::Hold);
            const Rect r = B.item("Aim", 't');
            B.rclick({r.x + 60, r.center().y}); B.frames(10); B.shot("keybind-menu");
            const Point at = B.item("Key", 'm').center();
            B.click(at); B.frames(10); B.shot("keybind-listening");
            B.in.feed(WM_XBUTTONDOWN, MAKEWPARAM(0, XBUTTON2), B.at(at)); B.frames(10); B.shot("keybind-set");
            B.click(at); B.frames(4); B.key(VK_DELETE); B.frames(10); B.shot("keybind-cleared");
            B.key(VK_ESCAPE); B.frames(10);
            binds::set(&aim::enabled, VK_XBUTTON2, binds::Mode::Toggle);
        }},
        {"move", [] {
            // The window moves from any empty spot (here the page, below its
            // cards), and the rail, list and tab highlights come with it in
            // the same frame instead of chasing their new place.
            go("Combat", "Parry");
            const Rect w = ui::menu_rect();
            const Point from{w.r() - 60, w.b() - 50}, to{from.x - 240, from.y - 140};
            B.hold(from, to, 3);
            B.shot("move-held", {0, 0, 1920, 1080});
            B.release(to); B.frames(4);
            const Rect n = ui::menu_rect();
            if (std::fabs(n.x - (w.x - 240)) > 2 || std::fabs(n.y - (w.y - 140)) > 2) {
                ++failures;
                fprintf(stderr, "  ! dragging the page didn't move the window: %.0f,%.0f from %.0f,%.0f\n", n.x, n.y, w.x, w.y);
            }
            B.drag({n.r() - 60, n.b() - 50}, {n.r() - 60 + 240, n.b() - 50 + 140}, 3); B.frames(4);
            B.in.feed(WM_LBUTTONDOWN, MK_LBUTTON, B.at(from));
            B.frame();
            for (int i = 0; i < 1024; ++i) {
                B.in.feed(WM_SETCURSOR, 0, 0);
                B.in.feed(WM_MOUSEMOVE, MK_LBUTTON, B.at({from.x - i, from.y - i}));
            }
            B.in.feed(WM_LBUTTONUP, 0, B.at({0, 0}));
            B.frame();
            B.move(from);
            if (B.in.down || ui::menu_rect().x != 8 || ui::menu_rect().y != 8) {
                ++failures;
                fprintf(stderr, "  ! drag burst lost release or failed to stay at the screen edge\n");
            }
        }},
        {"trigger", [] { go("Combat", "Trigger"); B.shot("trigger"); fits("Trigger"); }},
        {"parry", [] {
            go("Combat", "Parry");
            B.shot("parry");
            fits("Parry");
            set("parry.enabled", "On");
            const struct { const char* value; int mode; } modes[] = {
                {"On its swing", parry::LightSwing}, {"1", parry::LightSwing}, {"true", parry::LightSwing},
                {"2", parry::LightSwing}, {"From its press", parry::LightSwing}};
            for (const auto& m : modes) {
                set("parry.light", "Off");
                if (parry::light_melee.get() != parry::LightOff) { ++failures; fprintf(stderr, "  ! light melee stayed on\n"); }
                set("parry.light", m.value);
                if (parry::light_melee.get() != m.mode) {
                    ++failures;
                    fprintf(stderr, "  ! light melee \"%s\" read as %d\n", m.value, parry::light_melee.get());
                }
            }
            B.frames(12);
            B.shot("parry-light");
            parry::enabled.reset();
            parry::light_melee.reset();
        }},
        {"players", [] { go("Visuals", "Players", "ESP"); B.shot("players"); }},
        {"world", [] {
            go("Visuals", "World");
            B.shot("world");
            fits("World");
            esp::ground_orbs.set(true);
            minimap::enabled.set(true);
            mapdraw::enabled.set(true);
            mapdraw::skip_shown.set(true);
            B.frames(15);
            B.shot("world-filter");
            fits("World filter");
            ui::prefs::scale.set(.75f); B.frames(20);
            B.shot("world-small");
            fits("World small");
            ui::prefs::scale.set(1);
            esp::ground_orbs.reset();
            minimap::enabled.reset();
            mapdraw::skip_shown.reset();
            mapdraw::enabled.reset();
        }},
        {"crosshair", [] { go("Visuals", "Crosshair"); B.shot("crosshair"); }},
        // The crosshair over the made-up match, from a made-up gun: the ring
        // at a 2 degree spread, each style, and a shotgun's circle.
        {"crosshair-draw", [] {
            esp_scene(true);
            crosshair::enabled.set(true);
            crosshair::Shot gun{.gun = true, .cone = 2, .pellets = 1};
            crosshair::fake_shot(&gun);
            ui::show_menu(false);
            const Rect crop{(float)B.W / 2 - 110, (float)B.H / 2 - 110, 220, 220};
            const char* names[] = {"dot", "cross", "circle", "t", "classic"};
            for (int s = crosshair::Dot; s <= crosshair::Classic; ++s) {
                crosshair::style.set(s);
                B.frames(2);
                char name[48];
                snprintf(name, sizeof name, "crosshair-%s", names[s]);
                B.shot(name, crop);
            }
            crosshair::dot.set(true);
            gun.cone = .6f;
            B.frames(2);
            B.shot("crosshair-tight-dot", crop);
            gun = {.gun = true, .cone = 4.5f, .pellets = 8};
            B.frames(2);
            B.shot("crosshair-shotgun", crop);
            gun.gun = false;   // no gun in hand: the mark alone
            B.frames(2);
            B.shot("crosshair-no-gun", crop);
            crosshair::fake_shot(nullptr);
            for (cfg::Var* v : {(cfg::Var*)&crosshair::enabled, (cfg::Var*)&crosshair::style, (cfg::Var*)&crosshair::dot}) v->reset();
            ui::show_menu(true);
            B.frames(30);
            esp_scene(false);
        }},
        {"minimap", [] {
            go("Visuals", "World");
            minimap::enabled.set(true);
            B.frames(6);
            B.shot("world-minimap-on");
            minimap::enabled.set(false);
        }},
        {"heroes", [] { open_hero("Nurse Harrow"); B.shot("heroes-nurse"); }},
        {"link-hero", [] {
            const auto expect = [](const char* path) {
                char actual[160]{};
                cfg::Var::find("menu.page")->format(actual, sizeof actual);
                if (strcmp(actual, path)) {
                    ++failures;
                    fprintf(stderr, "  ! expected %s, got %s\n", path, actual);
                }
            };
            static game::World world;
            scene::build(world);
            const auto play = [](const char* hero) {
                snprintf(world.local.hero, sizeof world.local.hero, "%s", hero);
                game::fake_frame(&world, nullptr);
                B.frames(20);
            };
            play("Nurse Harrow");
            go("Heroes", nullptr);
            expect("Heroes/Nurse Harrow/General");
            B.shot("hero-follow");
            open_hero("Grey Talon");
            expect("Heroes/Grey Talon/General");
            play("Haze");
            expect("Heroes/Haze/General");
            B.shot("hero-switched");
            play("Vindicta");
            expect("Heroes/Vindicta/General");
            // A hero with nothing to set has no page: the menu stays put.
            play("Silver");
            expect("Heroes/Vindicta/General");
            B.shot("hero-no-page");
            go("Settings", "Menu");
            play("Nurse Harrow");
            expect("Settings/Menu/General");
            go("Heroes", nullptr);
            expect("Heroes/Nurse Harrow/General");
            game::fake_frame(nullptr, nullptr);
        }},
        {"hero-haze", [] { open_hero("Haze"); B.shot("hero-haze"); }},
        {"hero-playing", [] {
            esp_scene(true, false, true);
            open_hero("Nurse Harrow");
            B.shot("hero-nurse");
            fits("Nurse Harrow");
            ui::prefs::scale.set(.75f);
            B.frames(20);
            B.shot("hero-nurse-small");
            fits("Nurse Harrow small");
            ui::prefs::scale.set(1);
            B.frames(20);
            ui::show_menu(false);
            B.frames(16);
            const auto loaded = B.shot("hud-needles", {0, 340, 460, 200});
            set("abilities.ability_nurse_healing_needles.status", "Off");
            B.frames(16);
            const auto hidden = B.shot("hud-needles-hidden", {0, 340, 460, 200});
            set("abilities.ability_nurse_healing_needles.status", "On");
            esp_scene(true);
            B.frames(16);
            const auto stowed = B.shot("hud-needles-cleared", {0, 340, 460, 200});
            if (loaded.empty() || stowed.empty() || loaded == stowed || hidden != stowed) {
                ++failures;
                fprintf(stderr, "  ! Healing Needles status did not clear on a hero change\n");
            }
            esp_scene(false);
        }},
        {"hero-owl", [] {
            open_hero("Grey Talon");
            B.shot("hero-owl");
            set("talon.owl_distance", "Off");
            B.frames(8);
            B.shot("hero-owl-no-distance");
            set("talon.owl_distance", "On");
        }},
        {"owl-alerts", [] {
            esp_scene(true);
            ui::show_menu(false);
            B.frames(20);
            const auto* owl = game::kit::ability("ability_guided_arrow");
            if (!owl) ++failures;
            for (bool distance : {true, false}) {
                abilities::MarksLive& live = abilities::marks_live.back();
                live = {};
                live.time = now();
                const auto& w = *game::frame().world;
                for (int i = 0; i < w.heroes; ++i) {
                    const auto& h = w.hero[i];
                    const bool lethal = !strcmp(h.name, "Abrams");
                    if (!lethal && strcmp(h.name, "Haze")) continue;
                    auto& m = live.hero[live.n++];
                    m.handle = h.handle;
                    abilities::owl_status(m, owl, h.name, lethal ? 2 : 1, lethal ? 0 : 75,
                                          lethal ? 21.f : 35.f, distance, true, true);
                    if (m.n != 1 || (m.tag[0].value[0] != 0) != distance) ++failures;
                }
                if (live.n != 2) ++failures;
                abilities::marks_live.publish();
                B.frames(16);
                B.shot(distance ? "owl-alerts" : "owl-alerts-no-distance");
                B.frames(60 * 5);
            }
            esp_scene(false);
            ui::show_menu(true); B.frames(20);
        }},
        {"hero-list", [] { open_hero("Vindicta"); B.shot("hero-vindicta"); }},
        {"hero-dodge", [] {
            // Combat / Dodge: the defenses in their order with arrows that
            // move them, the hero abilities' portraits, and a tab per defense
            // over the enemy attacks. Out of a match a line saying where the
            // icons come from, in one each enemy's abilities and the items
            // they hold; an ability's and an item's tooltip, and a click
            // flipping one. Hero pages carry no dodge card: Ivy's keeps its
            // Stone Form card, Mirage has none.
            set("ivy.dodge", "On");
            set("mirage.dodge", "On");
            set("dodge.dash", "On");
            set("parry.counterspell", "On");
            set("dodge.order", "dash,counterspell,hero");
            open_hero("Ivy");
            B.shot("Ivy-dodge");
            if (B.listed("Mirage")) { ++failures; fprintf(stderr, "  ! Mirage has a hero page with nothing to set\n"); }
            go("Combat", "Dodge", "General");
            B.shot("dodge");
            fits("Dodge");
            auto order_is = [](const char* want, const char* step) {
                const cfg::Var* v = cfg::Var::find("dodge.order");
                char s[64] = "";
                if (v) v->format(s, sizeof s);
                if (strcmp(s, want)) {
                    ++failures;
                    fprintf(stderr, "  ! %s: the order is [%s], not [%s]\n", step, s, want);
                }
            };
            {
                // Counterspell up: it answers first. Its own up arrow is
                // then dimmed; the dash's down puts it back.
                B.click(B.center("Counterspell up", 'u'));
                B.move({4, 4}); B.frames(20);
                order_is("counterspell,dash,hero", "Counterspell up");
                B.shot("dodge-order");
                B.click(B.center("Counterspell up", 'u'));
                B.frames(6);
                order_is("counterspell,dash,hero", "the first one up");
                B.click(B.center("Dash up", 'u'));
                B.move({4, 4}); B.frames(20);
                order_is("dash,counterspell,hero", "Dash up");
                // The arrow's tooltip.
                B.show_pointer = true;
                B.move(B.center("Hero ability up", 'u'));
                B.frames(60);
                B.shot("dodge-arrow-tooltip");
                pointer_clear("a defense's arrow");
                B.show_pointer = false;
                B.move({4, 4}); B.frames(10);
            }
            {
                // The Counterspell tab: its own grid.
                B.click(B.center("Counterspell", 'h'));
                B.move({4, 4}); B.frames(20);
                B.shot("dodge-spell");
                if (B.item("spell-grid", 'v').w <= 0) ++failures;
                // Apollo set ahead under Hero (Current enemies, Abrams,
                // Apollo): his whole kit is Counterspell's.
                const Rect r = B.item("Hero");
                B.click({r.r() - 40, r.center().y});
                B.frames(10);
                B.key(VK_DOWN); B.key(VK_DOWN);
                B.key(VK_RETURN);
                B.move({4, 4}); B.frames(20);
                B.shot("dodge-spell-apollo");
                B.click({r.r() - 40, r.center().y});
                B.frames(10);
                B.key(VK_UP); B.key(VK_UP);
                B.key(VK_RETURN);
                B.move({4, 4}); B.frames(20);
                B.click(B.center("Dash", 'h'));
                B.move({4, 4}); B.frames(20);
            }
            {
                // A hero's portrait switches their ability: Mirage, the second.
                const Rect strip = B.item("hero-strip", 'v');
                const Point mirage{strip.x + 36 + 15, strip.y + 18 + 15};
                B.show_pointer = true;
                B.move(mirage);
                B.frames(60);
                B.shot("dodge-heroes-tooltip");
                pointer_clear("a hero ability's portrait");
                B.show_pointer = false;
                B.click(mirage);
                B.move({4, 4}); B.frames(10);
                const cfg::Var* v = cfg::Var::find("mirage.dodge");
                char s[16] = "";
                if (v) v->format(s, sizeof s);
                if (strcmp(s, "Off")) { ++failures; fprintf(stderr, "  ! Mirage's portrait left it [%s]\n", s); }
                B.shot("dodge-heroes-off");
                B.click(mirage);
                B.move({4, 4}); B.frames(10);
            }
            {
                // Out of a match: any hero's abilities, picked to set ahead
                // (the first hero, by the keys), then back to none.
                const Rect r = B.item("Hero");
                B.click({r.r() - 40, r.center().y});
                B.frames(10);
                B.key(VK_DOWN);
                B.key(VK_RETURN);
                B.frames(20);
                B.move({4, 4}); B.frames(12);
                B.shot("dodge-hero");
                B.click({r.r() - 40, r.center().y});
                B.frames(10);
                B.key(VK_UP);
                B.key(VK_RETURN);
                B.frames(20);
            }
            esp_scene(true);
            go("Combat", "Dodge", "General");
            B.frames(10);
            B.shot("dodge-match");
            // The dash's grid first: only straight flights.
            const ui::detail::Item* dash_grid = nullptr;
            for (const auto& it : ui::detail::g.items)
                if (it.kind == 'v' && !strcmp(it.label, "dash-grid")) dash_grid = &it;
            if (!dash_grid) { ++failures; fprintf(stderr, "  ! no dash grid on the Dodge page\n"); }
            {
                // Playing Ivy: her Stone Form is the hero ability, with its
                // state. Then the Hero ability tab, Stone Form under Ability.
                esp_scene(true, false, false, "Ivy");
                // What each defense reports in a match: the dash ready,
                // Counterspell cooling down, Stone Form's last cast.
                dodge::Now dash_now, spell_now, stone_now;
                dash_now.in_match = spell_now.in_match = stone_now.in_match = true;
                dash_now.why = dodge::gate::Why::Ready;
                dash_now.stamina = 2;
                stone_now.ready = true;
                snprintf(stone_now.last, sizeof stone_now.last, "Haze's Sleep Dagger");
                stone_now.last_at = now();
                dodge::set_dash_now(dash_now);
                dodge::set_spell_now(spell_now);
                dodge::set_guard_now(0, stone_now);
                B.frames(12);
                B.shot("dodge-match-ivy");
                dash_now.why = dodge::gate::Why::NoStamina;
                dash_now.stamina = 0;
                spell_now.applies = false;
                dodge::set_dash_now(dash_now);
                dodge::set_spell_now(spell_now);
                B.frames(6);
                B.shot("dodge-match-ivy-spent");
                dodge::set_dash_now({});
                dodge::set_spell_now({});
                dodge::set_guard_now(0, {});
                esp_scene(true);
                B.frames(6);
                B.click(B.center("Hero ability", 'h'));
                B.move({4, 4}); B.frames(20);
                B.shot("dodge-match-stone");
                esp_scene(true, true);
                B.frames(12); B.shot("dodge-full");
                fits("Dodge full");
                ui::prefs::scale.set(.75f); B.frames(20);
                B.shot("dodge-match-small");
                fits("Dodge small");
                esp_scene(true);
                ui::prefs::scale.set(1); B.frames(20);
            }
            const ui::detail::Item* grid = nullptr;
            for (const auto& it : ui::detail::g.items)
                if (it.kind == 'v' && !strcmp(it.label, "stone-grid")) grid = &it;
            if (!grid) { ++failures; fprintf(stderr, "  ! no Stone Form grid on the Dodge page\n"); }
            else {
                // The first enemy's first ability: right of their portrait,
                // under the caption.
                const Point first{grid->rect.x + 112 + 11, grid->rect.y + 18 + 11};
                const Point reset{grid->rect.r() - 10, grid->rect.y + 8};
                B.show_pointer = true;
                B.move(first);
                B.frames(60);
                B.shot("dodge-tooltip");
                pointer_clear("an ability in the grid");
                // The first item, one Haze holds: the items' first line,
                // under the two enemies with supported attacks.
                const Point item{grid->rect.x + 13, grid->rect.y + 18 + 2 * 27 + 4 + 18 + 11};
                B.move(item);
                B.frames(60);
                B.shot("dodge-item");
                pointer_clear("an item in the grid");
                B.show_pointer = false;
                B.click(first);
                B.move({4, 4});
                B.frames(20);
                B.shot("dodge-picked");
                const cfg::Var* off = cfg::Var::find("ivy.dodge.off");
                const cfg::Var* on = cfg::Var::find("ivy.dodge.on");
                char a[160] = "", b[160] = "";
                if (off) off->format(a, sizeof a);
                if (on) on->format(b, sizeof b);
                fprintf(stderr, "  dodge picks: off [%s] on [%s]\n", a, b);
                if (!off || !on || (!a[0] && !b[0])) { ++failures; fprintf(stderr, "  ! selection lost\n"); }
                B.click(reset);
                B.frames(10);
                if (off) off->format(a, sizeof a);
                if (on) on->format(b, sizeof b);
                if (a[0] || b[0]) { ++failures; fprintf(stderr, "  ! reset failed\n"); }
                B.move({4, 4});
                B.shot("dodge-restored");

                // An older profile can include Majestic Leap. Opening the
                // grid drops it without discarding a valid item preference.
                if (on && off) {
                    char leap[16], strike[16];
                    snprintf(leap, sizeof leap, "%08x", game::properties::ability_id("upgrade_rocket_booster"));
                    snprintf(strike, sizeof strike, "%08x", game::properties::ability_id("upgrade_phantom_strike"));
                    char relic[16], smoke[16];
                    snprintf(relic, sizeof relic, "%08x", game::properties::ability_id("upgrade_glitch"));
                    snprintf(smoke, sizeof smoke, "%08x", game::properties::ability_id("ability_smoke_bomb"));
                    set("ivy.dodge.on", (std::string(leap) + "," + smoke).c_str());
                    set("ivy.dodge.off", (std::string(leap) + "," + strike + "," + relic).c_str());
                    on->format(a, sizeof a);
                    off->format(b, sizeof b);
                    if (a[0] || strcmp(b, relic)) {
                        ++failures;
                        fprintf(stderr, "  ! movement item picks: on [%s] off [%s]\n", a, b);
                    }
                    set("ivy.dodge.off", "");
                }
            }
            {
                // Dust Devil under Ability: one past Stone Form.
                const Rect r = B.item("Ability");
                B.click({r.r() - 40, r.center().y});
                B.frames(10);
                B.key(VK_DOWN);
                B.key(VK_RETURN);
                B.frames(20);
                B.move({4, 4}); B.frames(12);
                B.shot("dodge-match-devil");
                bool devil = false;
                for (const auto& it : ui::detail::g.items)
                    devil |= it.kind == 'v' && !strcmp(it.label, "devil-grid");
                if (!devil) { ++failures; fprintf(stderr, "  ! no Dust Devil grid on the Dodge page\n"); }
                for (const char* id : {"shadow-grid", "calico-grid", "pocket-grid", "dynamo-grid", "mina-grid"}) {
                    B.click({r.r() - 40, r.center().y});
                    B.frames(10); B.key(VK_DOWN); B.key(VK_RETURN);
                    B.move({4, 4}); B.frames(24);
                    B.shot(id);
                    fits(id);
                    if (B.item(id, 'v').w <= 0) ++failures;
                }
                // Back to Stone Form and the Dash tab, so later scenarios
                // start there.
                B.click({r.r() - 40, r.center().y});
                B.frames(10);
                for (int i = 0; i < 7; ++i) B.key(VK_UP);
                B.key(VK_RETURN); B.frames(20);
                B.click(B.center("Dash", 'h'));
                B.move({4, 4}); B.frames(10);
            }
            esp_scene(false);
            set("ivy.dodge", "Off");
            set("mirage.dodge", "Off");
            set("dodge.dash", "Off");
            set("parry.counterspell", "Off");
        }},
        {"hero-pages", [] {
            // Some abilities on, so both switch states and both of Assassinate's
            // modes show.
            set("abilities.citadel_ability_hornet_snipe.on", "On");
            set("abilities.citadel_ability_hornet_snipe.mode", "pSilent");
            set("abilities.citadel_ability_tengu_stone_form.on", "On");
            set("abilities.ability_sleep_dagger.on", "On");
            for (const char* hero : {"Vindicta", "Nurse Harrow", "Ivy", "Haze", "Grey Talon", "Shiv"}) {
                open_hero(hero);
                B.shot(hero);
                if (ui::content_overflow() > .5f) ++failures;
            }
            if (cfg::Var::find("abilities.ability_sleep_dagger.prediction") ||
                cfg::Var::find("aim.overlay.target") || cfg::Var::find("aim.overlay.line")) {
                ++failures;
                fprintf(stderr, "  ! aim point controls still registered\n");
            }
            // An aimed ability's secondary aiming, behind the gear on its switch.
            open_hero("Haze");
            if (cfg::Var::find("abilities.ability_sleep_dagger.ready") ||
                cfg::Var::find("abilities.ability_sleep_dagger.ready_kills")) {
                fprintf(stderr, "  ! retired Sleep Dagger marks are still registered\n");
                ++failures;
            }
            B.click(B.center("Sleep Dagger", 'g')); B.frames(20); B.shot("Haze-gear");
            B.key(VK_ESCAPE); B.frames(10);
            set("abilities.ability_sleep_dagger.sure", "On");
            open_hero("Haze");
            B.click(B.center("Sleep Dagger", 'g')); B.frames(20); B.shot("Haze-gear-sure");
            B.key(VK_ESCAPE); B.frames(10);
            set("abilities.ability_sleep_dagger.sure", "Off");
            set("abilities.ability_sleep_dagger.mode", "Steer camera");
            open_hero("Haze");
            B.click(B.center("Sleep Dagger", 'g')); B.frames(20); B.shot("Haze-gear-steer");
            B.key(VK_ESCAPE); B.frames(10);
            set("abilities.ability_sleep_dagger.mode", "pSilent");
            set("abilities.citadel_ability_hornet_snipe.mode", "Trigger");
            open_hero("Vindicta");
            B.shot("Vindicta-trigger");
            B.click(B.center("Mode", 'c')); B.frames(20); B.shot("Vindicta-mode-open");
            B.key(VK_ESCAPE); B.frames(10);
            set("abilities.citadel_ability_hornet_snipe.mode", "pSilent");
            set("abilities.citadel_ability_hornet_snipe.on", "Off");
            open_hero("Vindicta");
            B.shot("Vindicta-off");   // the indicator rows don't wait on the switch
            set("abilities.citadel_ability_hornet_snipe.on", "On");

            // Every hero page fits the default menu without scrolling, and
            // only heroes with something built get one.
            int pages = 0, over = 0;
            for (const ui::detail::CategoryInfo& cat : ui::detail::categories()) {
                if (strcmp(cat.name, "Heroes")) continue;
                for (const ui::detail::PageInfo& p : cat.pages) {
                    if (!strcmp(p.name, "Silver") || !strcmp(p.name, "Lady Geist")) {
                        ++failures;
                        fprintf(stderr, "  ! Heroes lists %s, who has nothing to set\n", p.name);
                    }
                    ui::open_page((std::string("Heroes/") + p.name + "/General").c_str());
                    B.frames(12);
                    ++pages;
                    if (const float o = ui::content_overflow(); o > .5f) {
                        ++over;
                        fprintf(stderr, "  ! Heroes / %s runs %.0f past the page\n", p.name, o);
                        char name[64];
                        snprintf(name, sizeof name, "overflow-%s", p.name);
                        B.shot(name);
                    }
                }
            }
            fprintf(stderr, "  %s %d hero pages, %d scroll\n", over ? "FAIL" : "PASS", pages, over);
            if (over || pages < 2 || pages >= (int)game::kit::heroes().size()) ++failures;

            open_hero("Haze");
            B.key('F', true); B.type("dagger"); B.frames(30); B.shot("search-dagger");
            B.key(VK_ESCAPE); B.frames(20);
        }},
        {"settings", [] { go("Settings", "Menu"); B.shot("settings-menu"); }},
        {"design", [] {
            // docs/menu.md's rules, on every setting and every page a player
            // can open. Each broken rule is a failure, named.
            int copy = 0, unhelped = 0;
            const auto lower_has = [](const char* s, const char* needle) {
                for (; *s; ++s) {
                    size_t i = 0;
                    while (needle[i] && s[i] && tolower((unsigned char)s[i]) == needle[i]) ++i;
                    if (!needle[i]) return true;
                }
                return false;
            };
            // Words a player should never read in the menu.
            static const char* const kBanned[] = {
                // Normal input never needs a held key to get past an assist:
                // a throw, cast or shot the assist can't use is the game's.
                "hold alt", "hold tab", "hold shift", "hold ctrl", "hold control",
                "to throw manually", "for a manual cast", "for a manual throw", "to cast manually",
                // Nothing depends on who hosts the match.
                "local server", "locally hosted", "local match", "sandbox", "insecure",
                // Internals go to the log and the Developer pages.
                "0x", ".dll", "m_", "vtable",
                // Plain words: say the thing or nothing.
                "should work", "might not work", "hopefully", "todo", "fixme",
            };
            const auto check = [&](const cfg::Var& v, const char* what, const char* s) {
                if (!s || !*s) return;
                if (strstr(s, "\xE2\x80\x94")) {
                    ++copy;
                    fprintf(stderr, "  ! design: %s's %s has an em dash\n", v.path(), what);
                }
                for (const char* b : kBanned)
                    if (lower_has(s, b)) {
                        ++copy;
                        fprintf(stderr, "  ! design: %s's %s says \"%s\"\n", v.path(), what, b);
                    }
            };
            for (cfg::Var* v = cfg::Var::first(); v; v = v->next()) {
                check(*v, "label", v->label());
                check(*v, "help", v->help());
                if (v->type() == cfg::Type::Choice) {
                    const auto& c = static_cast<const cfg::Choice&>(*v);
                    for (int i = 0; i < c.count; ++i) check(*v, "choice", c.names[i]);
                }
            }

            // Every page and tab outside Developer: it fits the default menu
            // without scrolling, and no row's label is cut short.
            int pages = 0, over = 0, cut = 0;
            ui::prefs::developer.set(false);
            for (const ui::detail::CategoryInfo& cat : ui::detail::categories()) {
                if (cat.developer) continue;
                for (const ui::detail::PageInfo& p : cat.pages)
                    for (const ui::detail::TabInfo& t : p.tabs) {
                        const std::string where = std::string(cat.name) + "/" + p.name + "/" + t.name;
                        ui::open_page(where.c_str());
                        B.move({4, 4});
                        B.frames(12);
                        ++pages;
                        if (const float o = ui::content_overflow(); o > .5f) {
                            ++over;
                            fprintf(stderr, "  ! design: %s runs %.0f past the page\n", where.c_str(), o);
                        }
                        for (const auto& it : ui::detail::g.items) {
                            if (it.cut && strchr("tlcksbxu", it.kind)) {
                                ++cut;
                                fprintf(stderr, "  ! design: %s cuts the label \"%s\"\n", where.c_str(), it.label);
                            }
                            // A slider or a list says what moving it changes.
                            const cfg::Var* v = it.var;
                            if (v && (v->type() == cfg::Type::Int || v->type() == cfg::Type::Float ||
                                      v->type() == cfg::Type::Choice) && (!v->help() || !*v->help())) {
                                ++unhelped;
                                fprintf(stderr, "  ! design: %s, \"%s\" (%s) has no help\n", where.c_str(), it.label,
                                        v->path());
                            }
                        }
                    }
            }
            fprintf(stderr, "  %s design: %d pages, %d scroll, %d cut labels, %d copy, %d sliders without help\n",
                    over + cut + copy + unhelped ? "FAIL" : "PASS", pages, over, cut, copy, unhelped);
            failures += over + cut + copy + unhelped;
            go("Combat", "Aim", "General");
            B.shot("design");
        }},
        {"menu-cost", [] {
            // Every page and tab opened, then what each costs to build, the
            // slowest first (Developer / Menu shows the same).
            ui::prefs::developer.set(true);
            B.frames(4);
            ui::profile::reset();
            for (const ui::detail::CategoryInfo& cat : ui::detail::categories())
                for (const ui::detail::PageInfo& p : cat.pages) {
                    if (!strcmp(cat.name, "Heroes")) {
                        open_hero(p.name);
                        continue;
                    }
                    for (const ui::detail::TabInfo& t : p.tabs) go(cat.name, p.name, t.name);
                }
            const ui::profile::Total t = ui::profile::menu();
            fprintf(stderr, "  menu cost: %.2f ms a frame, worst %.2f, over %llu frames\n", t.avg_us / 1000,
                    t.max_us / 1000, (unsigned long long)t.frames);
            int n = 0;
            for (const ui::profile::Row& r : ui::profile::rows()) {
                if (n++ == 12) break;
                fprintf(stderr, "    %6.3f ms (worst %6.3f)  %s%s%s\n", r.avg_us / 1000, r.max_us / 1000, r.page.c_str(),
                        r.card.empty() ? "" : ": ", r.card.c_str());
            }
            go("Developer", "Menu");
            B.shot("developer-menu");
        }},
        {"menu-size", [] {
            // Dragging Menu size: the menu keeps its size while the button is
            // held (only the number follows), and takes the new one on release.
            go("Settings", "Menu");
            const float before = ui::scale();
            const Rect r = B.item("Menu size");
            const Point from{r.x + r.w * .34f, r.b() - 10}, to{r.x + r.w * .67f, r.b() - 10};
            B.hold(from, to, 6);
            const float held = ui::scale();
            B.shot("menu-size-held");
            B.release(to);
            B.frames(6);
            const float after = ui::scale();
            B.shot("menu-size-released");
            fprintf(stderr, "  %s menu size: %.3f, %.3f while held, %.3f released\n",
                    held == before && after > before ? "PASS" : "FAIL", before, held, after);
            if (held != before || after <= before) ++failures;
            set("menu.scale", "1");
            B.frames(4);
        }},
        {"config", [] { go("Settings", "Config"); B.shot("settings-config"); }},
        {"value-bind", [] {
            // A key on a slider: right-click Kill margin, give it Mouse 4 and
            // a value, then hold the key. Assassinate's mode rows fold away
            // and slide back as the mode changes.
            cfg::Var* margin = cfg::Var::find("vindicta.margin_hp");
            set("abilities.citadel_ability_hornet_snipe.on", "On");
            set("abilities.citadel_ability_hornet_snipe.mode", "Trigger");
            open_hero("Vindicta");
            B.frames(30);
            B.shot("vbind-trigger");
            const Rect km = B.item("Kill margin", 'l');
            B.rclick({km.x + 60, km.y + 12}); B.frames(12); B.shot("vbind-menu");
            const Point kat = B.center("Key", 'm');
            B.click(kat); B.frames(6);
            B.in.feed(WM_XBUTTONDOWN, MAKEWPARAM(0, XBUTTON1), B.at(kat)); B.frames(10);
            const Rect vr = B.item("Value", 'l');
            B.drag({vr.x + vr.w * .15f, vr.b() - 10}, {vr.x + vr.w * .40f, vr.b() - 10}, 6); B.frames(10);
            B.shot("vbind-value");
            const auto made = binds::find(margin);
            if (!made || made->vk != VK_XBUTTON1 || std::lround(made->value) != 40) {
                ++failures;
                fprintf(stderr, "  ! the Kill margin bind wasn't made at Mouse 4, 40 HP\n");
            }
            B.key(VK_ESCAPE); B.frames(12);
            B.move({4, 4}, 10);
            B.shot("vbind-card");
            binds::tick(false, nullptr, [](int vk) { return vk == VK_XBUTTON1; });
            B.frames(20);
            if (std::lround(static_cast<cfg::Float*>(margin)->get()) != 40 ||
                std::lround(static_cast<cfg::Float*>(margin)->stored()) != 15) {
                ++failures;
                fprintf(stderr, "  ! holding the key didn't read 40 HP over a saved 15\n");
            }
            B.shot("vbind-held");
            binds::tick(false, nullptr, [](int) { return false; });
            B.frames(20);
            // Trigger to Dynamic: the cone rows slide open.
            B.click(B.center("Mode", 'c')); B.frames(12);
            const Rect list = ui::detail::g.pops[ui::detail::g.npop - 1].rect;
            const Point dyn{list.center().x, list.b() - ui::detail::M().item_h * .5f - 4};
            B.move(dyn, 40);
            B.shot("vbind-dynamic-tip");
            B.click(dyn); B.move({4, 4}, 3);
            B.shot("vbind-sliding");
            B.frames(40);
            B.shot("vbind-dynamic");
            B.click(B.center("Priority", 'c')); B.frames(12); B.shot("vbind-priority");
            B.key(VK_ESCAPE); B.frames(10);
            binds::set(margin, 0, binds::Mode::Hold);
            set("abilities.citadel_ability_hornet_snipe.mode", "pSilent");
            B.frames(30);
        }},
        {"binds", [] {
            go("Settings", "Binds");
            B.shot("settings-binds");
            // An unbound switch shows a faint key after its label on hover.
            go("Combat", "Aim", "General");
            const Rect r = B.item("Visible only", 't');
            B.move({r.x + 60, r.center().y});
            B.frames(12);
            B.shot("keybind-hint");
        }},
        {"scroll", [] {
            go("Visuals", "Players", "ESP");
            const Rect before = B.item("Hero name");
            B.wheel(before.center(), -3);
            B.frames(30);
            if (std::fabs(before.y - B.item("Hero name").y) > .5f) ++failures;
            fits("Players wheel", true);
            B.shot("scrolled");
        }},
        {"search", [] {
            go("Combat", "Aim", "General");
            B.key('F', true); B.type("fov"); B.frames(30); B.shot("search");
            B.key(VK_ESCAPE); B.frames(20);
        }},
        {"small", [] {
            go("Combat", "Aim", "General");
            const Rect w = ui::menu_rect();
            B.drag({w.r() - 1, w.b() - 1}, {w.x + 300, w.y + 200}, 12);
            B.frames(30); B.shot("small");
            B.drag({ui::menu_rect().r() - 1, ui::menu_rect().b() - 1}, {w.r(), w.b()}, 12);
            B.frames(10);
        }},
        {"comfortable", [] { ui::prefs::density.set(1); B.frames(2); go("Combat", "Aim", "General"); B.shot("comfortable"); ui::prefs::density.set(0); B.frames(2); }},
        {"accent", [] { ui::prefs::accent.set(4); go("Visuals", "Players", "ESP"); B.shot("accent-azure"); ui::prefs::accent.set(0); B.frames(2); }},
        {"1440p", [] { B.size(2560, 1440); B.frames(4); go("Combat", "Aim", "General"); B.shot("1440p"); B.size(1920, 1080); B.frames(4); }},
        {"hud", [] {
            // The keybinds panel in play (menu closed), then dragged with the menu open.
            ui::show_menu(false); B.frames(30);
            B.shot("hud-keybinds", {0, 340, 460, 200});
            ui::show_menu(true); B.frames(30);
            B.move({70, 425}); B.frames(12);
            B.shot("hud-hover", {0, 340, 460, 200});
            B.drag({70, 425}, {330, 250}, 12); B.frames(10);
            B.shot("hud-dragged", {0, 0, 1920, 1080});
            hud::keybinds_x.set(-1); hud::keybinds_y.set(-1); B.frames(2);
            // Only the binds that are on: the panel lists those, and with the
            // menu closed hides while none is.
            hud::keybinds_active_only.set(true);
            ui::show_menu(false); B.frames(30);
            B.shot("hud-keybinds-active-only", {0, 340, 460, 200});
            hud::keybinds_active_only.set(false); B.frames(2);
            ui::show_menu(true); B.frames(30);   // the scenarios after this one draw the menu
        }},
        {"interface", [] {
            go("Interface", "HUD");
            B.shot("interface-hud");
            B.click(B.center("Keybinds list", 'g')); B.frames(20);
            B.shot("interface-keybinds-gear");
            B.key(VK_ESCAPE); B.frames(10);
            B.click(B.center("Spectator list", 'g')); B.frames(20);
            B.shot("interface-spectators-gear");
            B.key(VK_ESCAPE); B.frames(10);
            // The Mid-Boss alert's gear ("Play the chime" is never clicked: it plays a sound).
            B.click(B.center("Mid-Boss alert", 'g')); B.frames(20);
            B.shot("interface-midboss-gear");
            B.key(VK_ESCAPE); B.frames(10);
            // What its two alerts look like on the HUD.
            ui::show_menu(false); B.frames(20);
            notice::post(notice::Kind::Warn, "Enemy team is on the Mid-Boss: 96%% health, it roars at 30%%.");
            notice::post(notice::Kind::Warn, "Mid-Boss at %d%%: it roars at %d%%.", 39, 30);
            B.frames(40);
            B.shot("notice-midboss", {1500, 160, 420, 200});
            B.frames(60 * 9);
            ui::show_menu(true); B.frames(30);
        }},
        {"scoreboard", [] {
            // Profile buttons are never clicked here: that would open a browser.
            static game::players::Snapshot s;
            scene::players(s);
            scene::avatars(s);
            game::players::fake(&s);
            go("Interface", "Scoreboard");
            B.frames(4);
            B.shot("scoreboard");
            const Rect t = B.item("scoreboard-team", 'v');
            B.move({t.r() - 25, t.y + 22 + 42 + 21}, 50);   // the second row's profile button, past the tooltip's wait
            B.shot("scoreboard-hover");
            B.size(2200, 1080); B.frames(4);
            B.drag({ui::menu_rect().r() - 1, ui::menu_rect().b() - 1}, {ui::menu_rect().r() + 260, ui::menu_rect().b() - 1}, 12);
            B.frames(20);
            B.shot("scoreboard-wide");
            B.drag({ui::menu_rect().r() - 1, ui::menu_rect().b() - 1}, {ui::menu_rect().r() - 260, ui::menu_rect().b() - 1}, 12);
            B.size(1920, 1080); B.frames(4);
            B.wheel(t.center(), -6); B.frames(30);
            B.shot("scoreboard-watching");
            B.wheel(t.center(), 12); B.frames(30);
            game::players::fake(nullptr);
            B.frames(10);
            B.shot("scoreboard-empty");
        }},
        {"spectators", [] {
            static game::players::Snapshot s;
            const Rect crop{0, 520, 520, 260};
            scene::players(s, 0);
            game::players::fake(&s);
            ui::show_menu(false); B.frames(10);
            B.shot("spectators-nobody", crop);   // nothing drawn
            hud::spectators_always.set(true); B.frames(6);
            B.shot("spectators-nobody-always", crop);
            hud::spectators_always.set(false); B.frames(2);
            scene::players(s, 1); B.frames(6);
            B.shot("spectators-arrived", crop);
            scene::players(s, 2); B.frames(4);
            B.shot("spectators-second", crop);
            B.frames(240);
            B.shot("spectators-settled", crop);
            ui::show_menu(true); B.frames(30);
            B.shot("spectators-menu-open", {0, 0, 1920, 1080});
            scene::players(s, 0); B.frames(10);
            B.shot("spectators-placeholder", crop);   // with the menu open, an empty panel can still be placed
            game::players::fake(nullptr);
            hud::spectators_x.set(-1); hud::spectators_y.set(-1); B.frames(2);
        }},
        {"developer", [] { dev("Status", "Overview"); B.shot("developer-status"); }},
        {"developer-probes", [] { dev("Status", "Probes"); B.shot("developer-probes"); }},
        {"developer-events", [] { dev("Events", "Render"); B.shot("developer-events"); }},
        {"developer-commands", [] { dev("Events", "Commands"); B.shot("developer-commands"); }},
        {"developer-combat", [] {
             dev("Combat");
             aim_live();   // after the clicks, which sleep: the page wants it under a second old
             B.frames(2);
             B.shot("developer-combat");
         }},
        {"developer-log", [] {
            // Exercise the saved-tab case even when this scenario runs alone.
            dev("Log", "Totals");
            dev("Log", "Recent");
            B.shot("developer-log");
            for (int i = 0; i < 40; ++i) GK_INFO("[preview] Sample %d", i);
            GK_WARN("[preview] Message after the burst");
            B.frames(15);
            B.shot("developer-log-burst");
            const Rect bar = B.item("Log scroll", 'w');
            B.wheel(bar.center(), -1);
            B.frames(3);
            if (B.item("Log scroll", 'w').y <= bar.y) ++failures;
            B.wheel(bar.center(), 1);
            B.frames(3);
            B.drag(bar.center(), bar.center() + Point{0, 110});
            if (B.item("Log scroll", 'w').y <= bar.y) ++failures;
            if (ui::content_overflow() > .5f) { ++failures; fprintf(stderr, "  ! log scrolls the page too\n"); }
            B.shot("developer-log-scrolled");
            B.click(B.center("Pop out", 'w'));
            B.frames(10);
            B.shot("developer-log-window");
            // Pinned, it stays up with the menu closed, without its buttons.
            B.click(B.center("Pin", 'w'));
            B.frames(3);
            B.shot("developer-log-window-pinned");
            const Point title = B.center("Unpin", 'w');
            ui::show_menu(false);
            B.frames(20);
            GK_INFO("[preview] Logged with the menu closed");
            B.frames(5);
            B.shot("developer-log-pinned-closed", {0, 0, 1920, 1080});
            if (ui::window_covers(title)) {
                ++failures;
                fprintf(stderr, "  ! a pinned window takes the mouse with the menu closed\n");
            }
            ui::show_menu(true);
            B.frames(30);
            B.click(B.center("Unpin", 'w'));
            B.frames(3);
            ui::show_menu(false);
            B.frames(20);
            B.shot("developer-log-unpinned-closed", {0, 0, 1920, 1080});
            ui::show_menu(true);
            B.frames(30);
            dev("Menu", "Draw calls");
            // The page reads the last frame drawn: draw two, so it reads its own.
            B.frame(); B.frame();
            B.shot("developer-draw-calls");
            B.click(B.center("Close", 'w'));
            dev("Log", "Totals");
            B.shot("developer-log-totals");
        }},
        {"notices", [] {
            using notice::Kind;
            ui::show_menu(false); B.frames(20);
            notice::post(Kind::Good, "Config saved");
            B.frames(5);
            B.shot("notice-arriving", {1500, 160, 420, 120});
            notice::post(Kind::Info, "Loaded profile ranked");
            notice::post(Kind::Bad, "Aim hit an error and was switched off. Details are in the log.");
            for (int i = 0; i < 3; ++i) notice::post(Kind::Good, "Config saved");
            B.frames(40);
            B.shot("notices-stack", {1500, 160, 420, 300});
            B.frames(60 * 5);   // past the normal ones' time; the problem stays twice as long
            B.shot("notices-problem-stays", {1500, 160, 420, 300});
            B.frames(60 * 5);

            // Placing, with the menu open: beside the keybinds panel, then the bottom-left corner.
            ui::show_menu(true); B.frames(30);
            B.shot("notices-placeholder", {1500, 160, 420, 120});
            B.hold({1754, 233}, {344, 429}, 16);
            B.shot("snap-beside", {0, 330, 760, 200});
            B.release({344, 429});
            notice::post(Kind::Info, "Loaded profile ranked");
            notice::post(Kind::Good, "Saved profile ranked");
            notice::post(Kind::Warn, "The game was updated: some offsets are being looked up again");
            B.frames(10);
            B.drag({344, 429}, {166, 1056}, 16); B.frames(40);
            B.shot("notices-bottom-left", {0, 760, 560, 320});
            B.hold({76, 424}, {935, 60}, 16);
            B.shot("snap-centre", {560, 0, 800, 240});
            B.release({935, 60});
            for (cfg::Int* v : {&hud::keybinds_x, &hud::keybinds_y, &hud::notices_x, &hud::notices_y}) v->set(-1);
            B.frames(60 * 9);
        }},
        // The Layout card: the hero name dragged from the top to the right,
        // mid-drag and dropped; then the health bar to the bottom.
        {"chams", [] {
            chams::enabled.set(true);
            go("Visuals", "Players", "Chams");
            settle_model();
            B.shot("chams-model");
            fits("Chams");
            ui::prefs::scale.set(.75f); B.frames(20);
            B.shot("chams-small");
            fits("Chams small");
            ui::prefs::scale.set(1); B.frames(20);
            chams::behind.set(false);
            chams::teammates.set(true);
            B.frames(12); B.shot("chams-visible");
            chams::style.set(1);
            chams::to_health.set(true);
            B.frames(12); B.shot("chams-fill");
            chams::style.reset(); chams::behind.reset(); chams::enabled.reset();
            chams::to_health.reset(); chams::teammates.reset();
        }},
        {"esp-layout", [] {
            esp::portrait.set(true);
            esp::player_name.set(true);
            go("Visuals", "Players", "ESP");
            // The mesh is read on a thread of its own.
            settle_model();
            B.shot("esp-layout");
            fits("Players", true);
            // At the smallest menu size the hero still stands in its box.
            ui::prefs::scale.set(.75f); B.frames(20);
            B.shot("esp-layout-small");
            fits("Players small", true);
            ui::prefs::scale.set(1); B.frames(20);
            esp::distance.set(true);
            esp::health_text.set(true);
            B.frames(10);
            B.shot("esp-labels");
            fits("Players with all labels", true);
            B.click(B.center("Player ESP", 'g')); B.frames(20);
            if (B.item("Enemies only").w <= 0) ++failures;
            B.shot("esp-filters");
            B.key(VK_ESCAPE); B.frames(10);
            esp::distance.reset();
            // The health number, then dragged on its own to the right of the box.
            esp::health_text.set(true); B.frames(4);
            B.shot("esp-layout-health-number");
            {
                const Rect box = esp::layout_box();
                // Its default spot: beside the top of the bar, a lane past it.
                const Point num{box.x - 4 - std::round(esp::health_width.get()) - 3 - 8, box.y + 6};
                B.drag(num, {box.r() + 30, box.center().y}, 12); B.frames(10);
                B.shot("esp-layout-health-number-moved");
                if (esp::spot[esp::layout::HealthNumber].side.get() != esp::layout::Right) ++failures;
            }
            esp::health_text.reset();
            for (auto& s : esp::spot) { s.side.reset(); s.order.reset(); }
            B.frames(4);
            const Rect box = esp::layout_box();
            const Point name{box.center().x, box.y - 10}, right{box.r() + 60, box.y + 30};
            B.hold(name, right, 12);
            B.shot("esp-layout-dragging");
            B.release(right);
            B.frames(10);
            B.shot("esp-layout-dropped");
            if (esp::spot[esp::layout::HeroName].side.get() != esp::layout::Right) ++failures;
            const Rect moved = esp::layout_box();
            B.drag({moved.x - 5, moved.center().y}, {moved.center().x, moved.b() + 34}, 12);
            B.frames(10);
            B.shot("esp-layout-health-bottom");
            if (esp::spot[esp::layout::Health].side.get() != esp::layout::Bottom) ++failures;
            fits("Players after drag", true);
            // The next hero, by the picker's arrow.
            B.click(esp::layout_next_arrow());
            settle_model();
            B.shot("esp-layout-next-hero");
            for (auto& s : esp::spot) { s.side.reset(); s.order.reset(); }
            esp::portrait.reset();
            esp::player_name.reset();
        }},
        {"esp-roster", [] {
            static game::World world;
            static game::Matrix matrix;
            scene::build(world);
            const char* names[] = {"Violet", "Nurse Harrow", "Baba"};
            for (int i = 0; i < 3; ++i) {
                auto& h = world.hero[i == 2 ? 3 : i];
                const auto* hero = game::kit::hero_named(names[i]);
                if (!hero) { ++failures; return; }
                snprintf(h.name, sizeof h.name, "%s", names[i]);
                for (int j = 0; j < 4; ++j) {
                    h.slot[j] = {};
                    h.slot[j].kit = game::kit::signature(*hero, j);
                    h.slot[j].known = true;
                    if (!h.slot[j].kit) ++failures;
                }
            }
            const auto c = scene::camera();
            matrix = game::look(c.eye, c.pitch, c.yaw, c.fov, {(float)B.W, (float)B.H});
            game::fake_frame(&world, &matrix);
            esp::enemies_only.set(false);
            esp::abilities.set(true);
            esp::portrait.set(true);
            ui::show_menu(false); B.frames(20);
            B.shot("esp-roster");
            esp::portrait.reset();
            esp::abilities.reset(); esp::enemies_only.reset();
            esp_scene(false);
        }},
        // ESP over the made-up match (tools/scene): what the game would show.
        {"esp", [] {
            esp_scene(true);
            for (cfg::Bool* b : {&esp::skeleton, &esp::player_name, &esp::health_text, &esp::unsecured, &esp::distance,
                                 &esp::troopers, &esp::orbs, &esp::ground_orbs, &esp::soul_drops, &esp::owl,
                                 &esp::portrait, &esp::abilities})
                b->set(true);
            esp::enemies_only.set(false);   // Dynamo too: an ally's cooldowns are all known
            ui::show_menu(false); B.frames(20);
            const auto own = B.shot("esp-world");
            // Both air orb colours are in use: the scene has one orb to secure
            // and the rest to deny.
            for (cfg::Color* c : {&esp::orb_color, &esp::orb_deny_color}) {
                c->set(rgb(0xffcd53));
                B.frames(2);
                if (B.shot(c == &esp::orb_color ? "esp-orbs-secure" : "esp-orbs-deny") == own) {
                    fprintf(stderr, "  ! %s did not change the air orbs\n", c->label());
                    ++failures;
                }
                c->reset();
            }
            B.frames(2);
            esp::soul_drops.set(false);
            B.frames(2);
            const auto no_bags = B.shot("esp-no-soul-bags");
            if (no_bags == own) {
                fprintf(stderr, "  ! soul bag switch did not change the scene\n");
                ++failures;
            }
            esp::drop_color.set(rgb(0xff4279));
            B.frames(2);
            if (B.shot("esp-label-no-bags") != no_bags) {
                fprintf(stderr, "  ! bag colour changed a player label\n");
                ++failures;
            }
            esp::drop_color.reset();
            esp::unsecured_color.set(rgb(0xffcd53));
            B.frames(2);
            if (B.shot("esp-label-colour") == no_bags) {
                fprintf(stderr, "  ! unsecured souls colour did not change the label\n");
                ++failures;
            }
            esp::unsecured_color.reset();
            esp::soul_drops.set(true);
            esp::own_ground.set(false);
            B.frames(2);
            const auto both = B.shot("esp-ground-both-teams");
            esp::own_ground.reset();
            B.frames(2);
            const auto restored = B.shot("esp-ground-own-team");
            if (own.empty() || both.empty() || own == both || own != restored) {
                ++failures;
                fprintf(stderr, "  ! ground orb filter did not change and restore the view\n");
            }
            esp::box_style.set(1); esp::box_fit.set(1); esp::skeleton.set(false);
            B.frames(2);
            B.shot("esp-full-bounds");
            esp::box_style.reset(); esp::box_fit.reset(); esp::skeleton.set(true);
            ui::show_menu(true); B.frames(30);
            go("Visuals", "Players", "ESP");
            B.shot("esp-menu");
            for (cfg::Bool* b : {&esp::skeleton, &esp::player_name, &esp::health_text, &esp::unsecured, &esp::distance, &esp::troopers,
                                 &esp::orbs, &esp::ground_orbs, &esp::soul_drops, &esp::owl, &esp::portrait,
                                 &esp::abilities, &esp::enemies_only})
                b->reset();
            esp_scene(false);
        }},
        {"aim-overlay", [] {
            esp_scene(true);
            for (cfg::Bool* b : {&aim::show_fov, &aim::show_correction})
                b->set(true);
            aim::fov.set(40);
            ui::show_menu(false);
            B.frames(20);    // the menu fades out
            aim_engaged();   // then the lock, stamped now
            B.frames(2);
            B.shot("aim-overlay");
            esp_scene(false);
        }},
        {"cast-feedback", [] {
            esp_scene(true);
            ui::show_menu(false);
            B.frames(20);
            auto& failed = abilities::cast_live.back();
            failed = {};
            failed.time = now();
            failed.feedback = "Trooper in the way";
            abilities::cast_live.publish();
            B.frames(1);
            B.shot("cast-blocked");
            esp_scene(false);
        }},
        // The hero cards' marks over enemies.
        {"hero-marks", [] {
            esp_scene(true);
            ui::show_menu(false);
            B.frames(20);
            marks_engaged();
            B.frames(2);
            B.shot("hero-marks");
            esp_scene(false);
        }},
        {"scripts-library", [] {
            // First run: every shipped script installed, none of them on.
            scripts_on(false);
            ui::show_menu(true);
            B.frames(30);
            go("Scripts", "Library");
            B.shot("scripts-library-off");
            // What a script may use, in full, over the short names at its row's right.
            const Rect row = B.item("Crypto prices", 'i');
            B.move({row.r() - 30, row.y + 12}, 50);
            B.shot("scripts-library-permissions-tip");
            // A switch: what it asks for shows under its row, nothing runs yet.
            B.click(B.center("Crypto prices", 't'));
            B.move({4, 4});
            B.frames(20);
            B.shot("scripts-library-ask");
            B.click(B.center("Allow", 'b'));
            B.move({4, 4});
            run_for(1.5);
            B.shot("scripts-library-one-on");
            // The chat presets: what sending chat is called when it asks.
            B.click(B.center("Chat presets", 't'));
            B.move({4, 4});
            B.frames(20);
            B.shot("scripts-library-chat-ask");
            B.click(B.center("Allow", 'b'));
            B.move({4, 4});
            run_for(1);
            go("Scripts", "Chat presets");
            B.shot("scripts-page-chat-running");
            // A row opens its details: cost, what it may do, what it printed;
            // Settings opens its page, which has only what the script declared.
            go("Scripts", "Library");
            B.click(B.center("Crypto prices", 'i'));
            B.move({4, 4});
            B.frames(20);
            B.shot("scripts-library-details");
            B.click(B.center("Settings", 'b'));
            B.move({4, 4});
            B.frames(20);
            B.shot("scripts-page-crypto-opened");
            // Its file now asks for more: it stops, its open row asks, and its
            // page leaves the page column.
            const std::filesystem::path dir = std::filesystem::path(B.out) / "scripts";
            std::string text, error;
            script::read_file(dir / "crypto.lua", text, 1 << 20);
            text.insert(text.find('\n') + 1, "--@permission store\n");
            script::write_atomic(dir / "crypto.lua", text, error);
            run_for(1.5);
            go("Scripts", "Library");
            B.shot("scripts-library-asking");
            if (B.listed("Crypto prices")) { ++failures; fprintf(stderr, "  ! a script that is off is still in the page column\n"); }
            // One that doesn't compile, switched on: it asks for nothing, so it
            // starts at once, and fails.
            script::write_atomic(dir / "broken.lua", "--@name Broken\n--@about Doesn't compile.\nlocal = 1\n", error);
            run_for(1.5);
            go("Scripts", "Library");
            B.click(B.center("Broken", 't'));
            B.move({4, 4});
            run_for(.5);
            B.click(B.center("Broken", 'i'));
            B.move({4, 4});
            B.frames(20);
            B.shot("scripts-library-trouble");
            if (B.listed("Broken")) { ++failures; fprintf(stderr, "  ! a script that didn't start is in the page column\n"); }
            if (!B.listed("Chat presets")) { ++failures; fprintf(stderr, "  ! a running script is missing from the page column\n"); }
            // Turn all off.
            go("Scripts", "Library");
            B.click(B.center("Turn all off", 'b'));
            B.move({4, 4});
            run_for(.5);
            B.shot("scripts-library-all-off");
            // An empty folder.
            std::error_code ec;
            for (const auto& e : std::filesystem::directory_iterator(dir, ec))
                if (e.path().extension() == ".lua") std::filesystem::remove(e.path(), ec);
            run_for(1.5);
            B.shot("scripts-library-empty");
            scripts_off();
        }},
        {"scripts-pages", [] {
            scripts_on(true);
            // First run, nothing placed yet: the panels find their own free spots.
            ui::show_menu(false);
            run_for(1);
            B.shot("scripts-hud-first-run", {0, 0, 1920, 1080});
            ui::show_menu(true);
            B.frames(30);
            go("Scripts", "Crypto prices");
            B.shot("scripts-page-crypto");
            go("Scripts", "World radar");
            B.shot("scripts-page-radar");
            go("Scripts", "Met before");
            B.shot("scripts-page-met");
            go("Scripts", "More Birds");
            B.shot("scripts-page-birds");
            const Rect style = B.item("Style", 'c');
            B.click({style.r() - 20, style.center().y});
            B.frames(20);
            B.shot("scripts-name-styles");
            B.wheel({style.r() - 40, style.b() + 54}, -6);
            B.frames(40);
            B.shot("scripts-name-styles-end");
            B.click({4, 4});
            B.frames(15);
            if (auto v = script_view("more-birds.lua"); v && v->box) {
                auto* w = v->box->find("style");
                if (w && w->var) {
                    w->var->parse("MD5 style");
                    run_for(.5);
                    B.shot("scripts-name-hash");
                    w->var->parse("Barcode");
                    run_for(.5);
                    B.shot("scripts-name-barcode");
                    w->var->reset();
                }
            }
            window_cost("History closed", false);
            B.click(B.center("Show history", 'u'));
            run_for(.5);
            B.move({4, 4}, 12);
            window_cost("History open", true);
            B.shot("scripts-name-history");
            const Rect filter = B.item("Filter", 'x');
            B.click({filter.r() - 32, filter.center().y});
            B.type("owl_two");
            B.frames(5);
            B.shot("scripts-name-history-filter");
            B.key('A', true);
            B.key(VK_BACK);
            const Point grip = B.center("Resize window", 'w');
            B.drag(grip, grip + Point{36, -52});
            B.frames(5);
            if (B.center("Resize window", 'w').y >= grip.y) ++failures;
            const Point title = B.center("Move window", 'w');
            B.drag(title, title - Point{240, 24});
            B.frames(5);
            B.shot("scripts-name-history-moved");
            if (B.center("Move window", 'w').x >= title.x) ++failures;
            B.click(B.center("Minimize", 'w'));
            B.frames(5);
            window_cost("History minimized", true);
            B.shot("scripts-name-history-minimized");
            B.click(B.center("Restore", 'w'));
            B.frames(5);
            B.click(B.center("Close", 'w'));
            B.frames(5);
            if (ui::window_covers(title)) ++failures;
            // A key on a script's button: right-click it, the Key chip, a key.
            go("Scripts", "Chat presets");
            {
                const Rect r = B.item("Send now", 'u');
                B.rclick(r.center());
                B.frames(10);
                B.shot("scripts-button-menu");
                B.click(B.item("Key", 'm').center());
                B.frames(6);
                B.key(VK_F8);
                B.frames(10);
                B.key(VK_ESCAPE);
                B.frames(10);
                B.shot("scripts-button-key");
                go("Settings", "Binds");
                B.shot("settings-binds-scripts");
            }
            scripts_off();
        }},
        {"scripts-hud", [] {
            scripts_on(true);
            // A layout a user might make: prices top right, the radar top left
            // with what's nearest under it, the rest down the left.
            put_panel("crypto.lua", 0, 1560, 90);
            put_panel("world-radar.lua", 0, 16, 90);
            put_panel("world-radar.lua", 1, 245, 90);
            put_panel("clock.lua", 0, 885, 16);
            put_panel("soul-lead.lua", 0, 1590, 330);
            put_panel("session.lua", 0, 16, 560);
            put_panel("met-before.lua", 0, 1560, 520);
            ui::show_menu(false);
            run_for(1);
            B.shot("scripts-hud", {0, 0, 1920, 1080});
            {
                // You are Haze here: Sleep Dagger's icon over the enemy Haze.
                std::vector<std::shared_ptr<const script::View>> list;
                script::views(list);
                for (const auto& v : list) {
                    if (v->file != "lethal-dagger.lua") continue;
                    size_t marks = 0;
                    std::string status;
                    if (v->box) {
                        std::lock_guard lk(v->box->mu);
                        marks = v->box->frame ? v->box->frame->markers.size() : 0;
                        for (const std::string& s : v->box->stats) if (!s.empty()) status = s;
                    }
                    fprintf(stderr, "  %s lethal-dagger: %zu marks, state %d, \"%s\" %s\n", marks == 1 ? "PASS" : "FAIL",
                            marks, (int)v->state, status.c_str(), v->error.c_str());
                }
            }

            // The menu open: a pointer, so the graphs answer it.
            ui::show_menu(true);
            B.frames(30);
            const Rect g = graph_on_screen("crypto.lua", 0);
            if (g.empty()) { ++failures; fprintf(stderr, "  ! no crypto graph on screen\n"); }
            const Rect body = scripts::panel_body_of("crypto.lua", 0);
            const Rect crop{body.x - 330, body.y - 60, body.w + 360, body.h + 260};
            B.move({g.x + g.w * .62f, g.y + g.h * .5f}, 12);
            B.shot("scripts-crypto-graph-hover", crop);
            // A coin's name: its full readout.
            B.move({body.x + 30, g.y + 6}, 12);
            B.shot("scripts-crypto-coin-hover", crop);

            // Resized by its grip: the graphs fill the new size.
            B.drag({body.r() + 2, body.b() + 2}, {body.r() + 2, body.b() + 140}, 16);
            B.move({4, 4});
            run_for(.5);
            const Rect bigger = scripts::panel_body_of("crypto.lua", 0);
            B.shot("scripts-crypto-resized", {bigger.x - 330, bigger.y - 60, bigger.w + 360, bigger.h + 120});

            // The radar's own readout, hovered.
            const Rect radar = scripts::panel_body_of("world-radar.lua", 0);
            B.move({radar.x + radar.w * .5f, radar.y + radar.h * .35f}, 12);
            B.shot("scripts-radar-hover", {0, 40, 560, 620});
            scripts_off();
        }},
        // The radar over a real map's crates and Sinner's Sacrifices: the
        // file tools/map_props.py writes, named by GK_MAP_PROPS.
        {"scripts-radar-map", [] {
            const char* path = getenv("GK_MAP_PROPS");
            scene::MapProps mp;
            if (!path || !scene::load_map_props(path, mp)) {
                printf("  skipped: GK_MAP_PROPS names no map props (python tools/map_props.py <out.json>)\n");
                return;
            }
            scripts_on(true);
            put_panel("world-radar.lua", 0, 16, 90);
            put_panel("world-radar.lua", 1, 245, 90);
            ui::show_menu(false);
            const float range = 60 * 39.37f;
            V3 sinner{};
            for (const game::Unit& u : mp.units)
                if (u.kind == game::UnitKind::Sinner) { sinner = u.origin; break; }
            const struct { const char* name; V3 at; } spots[] = {
                {"densest", scene::densest(mp, range)}, {"median", scene::median(mp, range)}, {"sinner", sinner}};
            for (const auto& s : spots) {
                // Beside it, not on it: the nearest is then a few metres off.
                scene::place(mp, g_script_world, {s.at.x + 90, s.at.y + 60, s.at.z}, 0);
                g_script_world.time = now();
                game::world::publish(g_script_world);
                run_for(.6);
                B.shot((std::string("scripts-radar-map-") + s.name).c_str(), {0, 70, 620, 260});
            }
            scripts_off();
        }},
    };
    for (const Scenario& s : list) {
        if (only && !strstr(s.name, only)) continue;
        printf("%s\n", s.name);
        fflush(stdout);
        reset();
        const double start = real_now();
        s.run();
        printf("  duration %.3f s\n", real_now() - start);
    }
    crash::uninstall();
    log::close();
    if (!B.shots) { fprintf(stderr, "No views captured\n"); ++failures; }
    fprintf(stderr, "%d views, %d failures\n", B.shots, failures);
    return failures ? 1 : 0;
}
