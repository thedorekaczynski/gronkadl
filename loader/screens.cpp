// loader/screens.cpp - see screens.h. One compact card: the title bar, the
// tabs, a page, and whatever the page keeps at its foot.
#include "loader/screens.h"
#include <algorithm>
#include <cmath>

namespace gk::loader {
using namespace launcher;

namespace {

constexpr float W = kCardW, H = kCardH;
constexpr float kHead = 44, kTabs = 36, kTop = kHead + kTabs;   // the page starts at y 80
constexpr float kFoot = 64;                                      // a page's button bar
// One scale for space and one for corners. Content lines up on kPad; a
// list row's hover fill reaches kBleed past it on both sides.
constexpr float kPad = 16, kGap = 12, kBleed = 8;
constexpr float kRCard = 12, kRBox = 10;

const Font kTitle{22, Weight::SemiBold};
const Font kBody{13};
const Font kLabel{12};
const Font kSmall{11.5f};
const Font kRowName{14, Weight::SemiBold};
const Font kRowLabel{13, Weight::Medium};
const Font kTab{12.5f, Weight::Medium};

struct Tab { Page page; const wchar_t* name; };
const Tab kTabsList[] = {{Page::Home, L"Home"}, {Page::Builds, L"Builds"}, {Page::Log, L"Log"}};

// Where the page wants its toasts to stand: just above whatever sits at its foot.
float g_toast_floor = H - kPad;

std::wstring w(const std::string& s) { return sys::widen(s); }

// ---- shared pieces ---------------------------------------------------------------------
void verify_label(Ui& ui, Verify v, float right, float cy, bool compact = false, float alpha = 1) {
    Paint& p = ui.p;
    std::wstring text;
    Color c = pal::dim;
    int icon = -1;
    switch (v) {
    case Verify::Ok: text = L"Verified"; icon = (int)Icon::Check; break;
    case Verify::Mismatch: text = compact ? L"Changed" : L"Doesn’t match"; c = ui.accent; icon = (int)Icon::Warning; break;
    case Verify::Checking: text = L"Checking…"; c = pal::faint; break;
    case Verify::Unlisted: text = L"Local"; c = pal::faint; break;
    case Verify::Missing: text = L"Missing"; c = ui.accent; break;
    }
    c = with_alpha(c, alpha);
    const float tw = p.measure(text, kLabel);
    p.text(text, {right - tw, cy - 9, tw + 1, 18}, kLabel, c);
    if (icon >= 0) p.icon((Icon)icon, right - tw - 9, cy, 12, c, 1.6f);
}

void radio(Ui& ui, float cx, float cy, float on, float hover) {
    ui.p.stroke_circle(cx, cy, 7, mix(white(0.22f + 0.14f * hover), pal::ink, on), 1.2f);
    ui.p.fill_circle(cx, cy, 3.5f * on, with_alpha(pal::ink, on));
}

// An empty list: what it's for, and what to do.
void empty_note(Ui& ui, const Rect& r, const wchar_t* title, const wchar_t* sub) {
    ui.p.text(title, {r.x, r.cy() - 24, r.w, 20}, {14, Weight::SemiBold}, pal::ink, Align::Center);
    ui.p.text(sub, {r.x + 40, r.cy() + 2, r.w - 80, 40}, kBody, pal::dim, Align::Center, true);
}

// A bar along a page's foot, above which the list scrolls.
Rect foot_bar(Ui& ui) {
    ui.p.line(0, H - kFoot + 0.5f, W, H - kFoot + 0.5f, pal::line);
    g_toast_floor = H - kFoot - kGap;
    return {kPad, H - kFoot + 14, W - 2 * kPad, 36};
}

// ---- title bar and tabs ---------------------------------------------------------------------
constexpr float kBtnW = 34, kBtnH = 30;

void header(App& app, Ui& ui, HWND owner) {
    Paint& p = ui.p;
    p.mark(kPad + 9, kHead / 2, 15, pal::ink);
    p.text(L"gronkadl", {kPad + 23, 0, 120, kHead}, {13.5f, Weight::SemiBold}, pal::ink);
    const float y = (kHead - kBtnH) / 2;
    if (ui.icon_button(ui.id("close"), {W - 6 - kBtnW, y, kBtnW, kBtnH}, Icon::Close, true, 16)) app.want_close = true;
    if (ui.icon_button(ui.id("min"), {W - 6 - 2 * kBtnW, y, kBtnW, kBtnH}, Icon::Minus, true, 16) && owner)
        PostMessageW(owner, WM_SYSCOMMAND, SC_MINIMIZE, 0);

    // Tabs, with a line under the open one that slides. Options is the gear
    // at the row's end, under the close button, and takes the line too.
    float x = kPad;
    float ux = -1, uw = 0;
    for (const Tab& t : kTabsList) {
        const float tw = p.measure(t.name, kTab);
        const Rect r{x - 8, kHead + 3, tw + 16, kTabs - 6};
        const bool on = app.page == t.page;
        const uint32_t id = ui.id("tab", (size_t)t.page);
        if (ui.press(id, r)) { app.page = t.page; ui.blur(); }
        const float h = ui.hover(id, r);
        const float lit = ui.ease(ui.id("tablit", (size_t)t.page), on ? 1.f : 0.f, 18);
        p.fill_round(r, 6, white(0.045f * h * (1 - lit)));
        p.text(t.name, {x, kHead, tw + 2, kTabs}, kTab, mix(mix(pal::dim, pal::ink, h * 0.7f), pal::ink, lit));
        // A dot on Home while a load runs and another page is open.
        if (t.page == Page::Home && app.load.busy() && !on) p.fill_circle(x + tw + 4, kHead + 12, 2, ui.accent);
        if (on) { ux = x; uw = tw; }
        x += tw + 22;
    }
    const Rect gear{W - 6 - kBtnW, kHead + (kTabs - kBtnH) / 2, kBtnW, kBtnH};
    const bool opt = app.page == Page::Options;
    const uint32_t gid = ui.id("options");
    if (ui.icon_button(gid, gear, Icon::Sliders, true, 16, opt ? pal::ink : pal::dim)) {
        app.page = opt ? Page::Home : Page::Options;
        ui.blur();
    }
    ui.tip(gid, gear, opt ? L"Close options" : L"Options");
    if (opt) { ux = gear.cx() - 9; uw = 18; }

    const float lx = ui.ease(ui.id("tab-x"), ux, 20), lw = ui.ease(ui.id("tab-w"), uw, 20);
    const float show = ui.ease(ui.id("tab-on"), ux >= 0 ? 1.f : 0.f, 18);
    p.line(0, kTop + 0.5f, W, kTop + 0.5f, pal::line);
    if (ux >= 0 || show > 0) p.line(lx, kTop + 0.5f, lx + lw, kTop + 0.5f, with_alpha(pal::ink, show), 1);
}

// ---- Home -------------------------------------------------------------------------------------
struct Words { std::wstring key, title, sub; };

Words home_words(const App& app) {
    const BuildItem* b = app.build();
    const std::wstring v = b ? b->title : L"";
    const Phase ph = app.load.phase();
    if (app.load.busy()) {
        std::wstring what;
        switch (ph) {
        case Phase::Launching: what = L"Starting Deadlock"; break;
        case Phase::Waiting: what = L"Deadlock is starting"; break;
        case Phase::Replacing: what = L"Unloading the build in the game"; break;
        default: what = L"Loading " + v; break;
        }
        // The wait can take a while: its seconds show it hasn't stalled.
        if (ph == Phase::Launching || ph == Phase::Waiting) {
            wchar_t s[24];
            swprintf(s, 24, L" · %d s", (int)std::max(0.0, app.load.waited(app.now)));
            what += s;
        }
        return {L"busy", L"Loading…", what};
    }
    if (ph == Phase::Loaded)
        return {L"loaded", L"Loaded", app.load.already() ? v + L" was already in the game." : v + L" is running in Deadlock."};
    if (ph == Phase::Failed) return {L"failed", L"Load failed", w(app.load.why())};
    if (ph == Phase::Cancelled) return {L"cancelled", L"Stopped", L"Nothing was loaded. Deadlock stays open."};
    if (app.held()) return {L"held", L"Loaded", app.loaded_title() + L" is running in Deadlock."};
    if (!b) return {L"nobuild", L"No build", L""};
    if (b->verify == Verify::Mismatch)
        return {L"mismatch", L"Build doesn’t match", v + L" changed after it was released."};
    if (b->verify == Verify::Missing) return {L"missing", L"Build file missing", sys::file_name(b->path) + L" isn’t there any more."};
    if (!app.watch.game && app.opts.attach_only) return {L"attach", L"Ready to load", L"Start Deadlock, then load."};
    if (!app.watch.game && app.install.game_exe.empty())
        return {L"nogame", L"Ready to load", L"Deadlock wasn’t found in Steam. Start it, then load."};
    return {L"ready", L"Ready to load", L""};
}

// ---- the mark: the G, a check once loaded, an X when it fails ---------------------------------
enum class Glyph : uint8_t { G, Check, Cross };
struct MarkState { Glyph now = Glyph::G, was = Glyph::G; double at = -100; bool seen = false; };
MarkState g_mark;

float clamp01(float v) { return std::clamp(v, 0.f, 1.f); }
float ease_out(float v) { v = clamp01(v); const float u = 1 - v; return 1 - u * u * u; }
float ease_in(float v) { v = clamp01(v); return v * v; }

// One glyph at its point in the animation: `t` seconds after it came in, or
// `out` (0..1) of its way out. `k` scales it with its ring.
void glyph(Paint& p, Glyph g, float cx, float cy, float t, float out, float k) {
    const float fade = 1 - ease_in(out);
    const float shrink = 1 - 0.22f * ease_in(out);
    if (fade <= 0) return;
    const float wgt = 8.5f * k;   // close to the G's own band at this size
    switch (g) {
    case Glyph::G: {
        const float in = ease_out((t - 0.06f) / 0.32f);
        p.mark(cx, cy, 44 * k * (0.84f + 0.16f * in) * shrink, with_alpha(pal::ink, in * fade));
        break;
    }
    case Glyph::Check: {
        // Drawn from its short arm, then a small bounce once it lands.
        const float draw = ease_out((t - 0.16f) / 0.4f);
        const float pop = 1 + 0.07f * std::sin(3.14159f * clamp01((t - 0.5f) / 0.26f));
        const float s = pop * shrink * k;
        const float pts[] = {cx - 15.5f * s, cy + 0.5f * s, cx - 4.5f * s, cy + 11.5f * s, cx + 16.5f * s, cy - 10.5f * s};
        p.polyline(pts, 3, draw, with_alpha(pal::ok, fade), wgt * pop * shrink);
        break;
    }
    case Glyph::Cross: {
        // One stroke, then the other.
        const float a = ease_out((t - 0.16f) / 0.22f), b = ease_out((t - 0.32f) / 0.22f);
        const float s = 12.5f * shrink * k;
        const float one[] = {cx - s, cy - s, cx + s, cy + s};
        const float two[] = {cx + s, cy - s, cx - s, cy + s};
        p.polyline(one, 2, a, with_alpha(pal::bad, fade), wgt * shrink);
        p.polyline(two, 2, b, with_alpha(pal::bad, fade), wgt * shrink);
        break;
    }
    }
}

void mark_ring(App& app, Ui& ui, float cx, float cy, float R) {
    Paint& p = ui.p;
    const Phase ph = app.load.phase();
    const bool busy = app.load.busy();
    const Glyph want = ph == Phase::Loaded || (ph == Phase::Ready && app.held()) ? Glyph::Check
                       : ph == Phase::Failed                                    ? Glyph::Cross
                                                                                : Glyph::G;
    if (!g_mark.seen) { g_mark = {want, want, ui.time - 100, true}; }
    if (want != g_mark.now) { g_mark.was = g_mark.now; g_mark.now = want; g_mark.at = ui.time; }
    const float t = ui.reduced ? 100.f : (float)(ui.time - g_mark.at);
    if (t < 1.4f) ui.keep_animating();
    const float k = R / 46;

    // A failure shakes the ring and its X, once.
    const float st = t - 0.4f;
    const float dx = g_mark.now == Glyph::Cross && st > 0 && st < 0.7f ? 5.f * std::sin(st * 40) * std::exp(-st * 7) : 0.f;
    cx += dx;

    p.stroke_circle(cx, cy, R, white(0.1f), 1);
    const float spin = ui.ease(ui.id("ring-busy"), busy ? 1.f : 0.f, busy ? 10.f : 22.f);
    if (spin > 0.01f) {
        const float a = (float)std::fmod(ui.time * 4.4, 6.2831853);
        p.arc(cx, cy, R, a, a + 1.5f, with_alpha(ui.accent, spin), 1.8f);
        ui.keep_animating();
    }
    // The ring closes around the check in green, around the X in red, with a
    // faint wash of the same colour inside.
    const float ok = ui.ease(ui.id("ring-ok"), g_mark.now == Glyph::Check ? 1.f : 0.f, 12);
    const float bad = ui.ease(ui.id("ring-bad"), g_mark.now == Glyph::Cross ? 1.f : 0.f, 12);
    const float sweep = ease_out(t / 0.55f);
    if (ok > 0.01f) {
        p.fill_circle(cx, cy, R - 1, with_alpha(pal::ok, 0.07f * ok * sweep));
        p.arc(cx, cy, R, 0, 6.2832f * (g_mark.now == Glyph::Check ? sweep : 1.f), with_alpha(pal::ok, ok), 1.8f);
    }
    if (bad > 0.01f) {
        p.fill_circle(cx, cy, R - 1, with_alpha(pal::bad, 0.07f * bad * sweep));
        p.arc(cx, cy, R, 0, 6.2832f * (g_mark.now == Glyph::Cross ? sweep : 1.f), with_alpha(pal::bad, bad), 1.8f);
    }

    if (g_mark.was != g_mark.now) glyph(p, g_mark.was, cx, cy, 100, t / 0.16f, k);
    glyph(p, g_mark.now, cx, cy, t, 0, k);
}

// The title and line under it cross-fade when the state changes.
struct Fade { std::wstring key, title, sub, old_title, old_sub; uint32_t seq = 0; };
Fade g_fade;

// What Load loads, docked above the button: the build, what it holds, and
// whether it matches its release. It opens the Builds tab; with no build it
// picks a DLL.
Rect build_card(App& app, Ui& ui, HWND owner, float bottom) {
    Paint& p = ui.p;
    const BuildItem* b = app.build();
    const bool busy = app.load.busy();
    const size_t notes = b ? std::min<size_t>(2, b->b.changes.size()) : 0;
    const float want = 64 + (notes ? 8 + notes * 20.f + 8 : 0.f);
    const float ch = ui.ease(ui.id("card-h"), want, 16);
    const Rect card{kPad, bottom - ch, W - 2 * kPad, ch};

    const uint32_t id = ui.id("home-build");
    if (ui.press(id, card, !busy)) {
        if (b) app.page = Page::Builds;
        else app.pick_build(owner);
    }
    const float h = ui.hover(id, card, !busy);
    const bool down = ui.is_active(id) && ui.over(card);
    const float live = ui.ease(ui.id("card-live"), busy ? 0.45f : 1.f, 10);
    const float x = card.x + 14;

    if (!b) {
        // Nothing to load yet: a place for one, picked or dropped.
        p.fill_round(card, kRBox, white(0.03f * h + (down ? 0.02f : 0)));
        p.dashed_round(card, kRBox, white(0.2f + 0.14f * h), 1);
        p.icon(Icon::Plus, x + 9, card.cy(), 16, mix(pal::dim, pal::ink, h), 1.5f);
        p.text(L"Add a build", {x + 28, card.y + 12, 200, 22}, kRowName, pal::ink);
        p.text(L"Pick a DLL, or drop one on this window", {x + 28, card.y + 34, card.w - 56, 18}, kLabel, pal::dim);
        return card;
    }

    p.fill_round(card, kRBox, white((0.02f + 0.025f * h + (down ? 0.02f : 0)) * live));
    p.stroke_round(card, kRBox, white((0.08f + 0.07f * h) * live), 1);
    p.push_clip(card);
    p.text(b->title, {x, card.y + 12, card.w - 140, 22}, kRowName, with_alpha(pal::ink, live));
    p.text(b->meta, {x, card.y + 34, card.w - 60, 18}, kLabel, with_alpha(pal::dim, live));
    // The chevron leans forward under the pointer.
    p.icon(Icon::ChevronRight, card.r() - 18 + 2 * h, card.y + 32, 14, with_alpha(mix(pal::faint, pal::ink, h), live), 1.5f);
    verify_label(ui, b->verify, card.r() - 36, card.y + 23, true, live);
    if (notes) {
        const float ly = card.y + 64;
        p.line(x, ly + 0.5f, card.r() - 14, ly + 0.5f, with_alpha(pal::line, live));
        for (size_t i = 0; i < notes; ++i) {
            const float y = ly + 8 + i * 20.f;
            p.fill_circle(x + 2, y + 10, 1.5f, with_alpha(pal::faint, live));
            p.text(w(b->b.changes[i]), {x + 12, y, card.w - 40, 20}, kLabel, with_alpha(pal::dim, live));
        }
    }
    p.pop_clip();
    ui.tip(id, card, L"Choose a build");
    return card;
}

void home(App& app, Ui& ui, HWND owner) {
    Paint& p = ui.p;
    const Words words = home_words(app);
    if (words.key != g_fade.key || words.title != g_fade.title || words.sub != g_fade.sub) {
        if (!g_fade.key.empty() && words.key != g_fade.key) {
            g_fade.old_title = g_fade.title;
            g_fade.old_sub = g_fade.sub;
            ++g_fade.seq;
        }
        g_fade.key = words.key;
        g_fade.title = words.title;
        g_fade.sub = words.sub;
    }
    const float t = g_fade.seq ? ui.ease_from(ui.id("fade", g_fade.seq), 0, 1, 12) : 1.f;

    const Phase ph = app.load.phase();
    const bool busy = app.load.busy();
    const bool loaded = ph == Phase::Loaded || (ph == Phase::Ready && app.held());

    // From the foot up: the button, then the build it loads.
    const Rect btn{kPad, H - kPad - 44, W - 2 * kPad, 44};
    const Rect card = build_card(app, ui, owner, btn.y - kGap);
    g_toast_floor = card.y - kGap;

    // The mark in its ring, with the title and a line under it, centred in
    // what's left. The ring says what is happening: an arc that turns while
    // loading; then the G becomes a check (loaded) or an X (failed).
    const float R = 50;
    const float group = 2 * R + 20 + 28 + 6 + 20;   // ring, gap, title, gap, a line
    const float cx = W / 2, cy = kTop + std::max(0.f, (card.y - kTop - group) / 2) + R;
    mark_ring(app, ui, cx, cy, R);

    const float ty = cy + R + 20;
    const Rect sub{32, ty + 34, W - 64, 40};
    if (t < 1 && !g_fade.old_title.empty()) {
        const float o = 1 - t;
        p.text(g_fade.old_title, {0, ty - 6 * t, W, 28}, kTitle, with_alpha(pal::ink, o * o), Align::Center);
        p.text(g_fade.old_sub, {sub.x, sub.y - 6 * t, sub.w, sub.h}, kBody, with_alpha(pal::dim, o * o), Align::Center, true);
    }
    p.text(g_fade.title, {0, ty + 6 * (1 - t), W, 28}, kTitle, with_alpha(pal::ink, t), Align::Center);
    p.text(g_fade.sub, {sub.x, sub.y + 6 * (1 - t), sub.w, sub.h}, kBody, with_alpha(ph == Phase::Failed ? pal::ink : pal::dim, t),
           Align::Center, true);

    const std::wstring why = app.blocked();
    if (busy) {
        if (ui.button(ui.id("primary"), btn, L"Cancel", Style::Outline, app.load.can_cancel())) app.primary();
    } else if (loaded) {
        if (ui.button(ui.id("primary"), btn, L"Unload", Style::Outline, app.watch.game)) app.primary();
    } else {
        const wchar_t* label = ph == Phase::Failed ? L"Try again" : L"Load";
        if (ui.button(ui.id("primary"), btn, label, Style::Primary, why.empty())) app.primary();
    }
}

// ---- Builds -------------------------------------------------------------------------------------
void builds(App& app, Ui& ui, HWND owner) {
    Paint& p = ui.p;
    const Rect view{0, kTop + 1, W, H - kFoot - kTop - 1};
    const float left = kPad, right = W - kPad;        // the content's edges
    const float text_x = left + 26;                   // after the radio
    if (app.builds.empty()) {
        empty_note(ui, view, L"No builds yet", L"Add a build, or drop a DLL anywhere on this window.");
    } else {
        // Heights first: the open row shows its details.
        std::vector<float> heights;
        float content = kBleed;
        for (size_t i = 0; i < app.builds.size(); ++i) {
            const BuildItem& b = app.builds[i];
            float extra = 0;
            if ((int)i == app.selected) {
                extra = 18 + 18 + 8;
                for (const std::string& c : b.b.changes) extra += p.measure_height(w(c), kLabel, right - text_x - 12) + 4;
                extra += 10;
            }
            const float open = ui.ease(ui.id("build-open", i), (int)i == app.selected ? 1.f : 0.f, 14);
            heights.push_back(58 + extra * open);
            content += heights.back() + 4;
        }
        content += kBleed;
        const uint32_t sid = ui.id("builds-scroll");
        const float off = ui.scroll(sid, view, content);
        p.push_clip(view);
        float y = view.y + kBleed - off;
        for (size_t i = 0; i < app.builds.size(); ++i) {
            const BuildItem& b = app.builds[i];
            const Rect r{left - kBleed, y, right - left + 2 * kBleed, heights[i]};
            const Rect head{r.x, y, r.w, 58};
            const uint32_t id = ui.id("build", i);
            const bool sel = (int)i == app.selected;
            if (ui.press(id, head)) app.select_build(i);
            const float h = ui.hover(id, head);
            const float on = ui.ease(ui.id("build-on", i), sel ? 1.f : 0.f, 18);
            p.fill_round(r, kRBox, white(0.03f * h + 0.03f * on));
            radio(ui, left + 7, y + 29, on, h);
            p.text(b.title, {text_x, y + 10, 200, 20}, kRowName, pal::ink);
            p.text(b.meta, {text_x, y + 30, 230, 18}, kLabel, pal::dim);
            // A file picked or dropped can be taken off the list.
            if (!b.b.packaged && h > 0.01f) {
                const Rect x_btn{right - 28 + 4, y + 15, 28, 28};
                if (ui.icon_button(ui.id("forget", i), x_btn, Icon::Close, true, 14)) app.forget_build(i);
                ui.tip(ui.id("forget", i), x_btn, L"Take off the list");
            } else {
                verify_label(ui, b.verify, right, y + 29);
            }
            // Details.
            if (heights[i] > 60) {
                p.push_clip({r.x, y + 58, r.w, heights[i] - 58});
                float dy = y + 56;
                const std::wstring hash =
                    b.hash.empty() ? L"Not read yet" : w(b.hash.substr(0, 16)) + L"…" + w(b.hash.substr(b.hash.size() - 8));
                p.text(L"SHA-256", {text_x, dy, 70, 18}, kSmall, pal::faint);
                p.text(hash, {text_x + 64, dy, right - text_x - 64, 18}, {11.5f, Weight::Regular, true}, pal::dim);
                dy += 18;
                std::wstring from = b.b.packaged ? L"Release" : L"Picked by hand";
                if (!b.b.commit.empty()) from += L" · " + w(describe_commit(b.b.commit));
                if (!b.b.game_build.empty()) from += L" · game build " + w(b.b.game_build);
                p.text(L"From", {text_x, dy, 70, 18}, kSmall, pal::faint);
                p.text(from, {text_x + 64, dy, right - text_x - 64, 18}, kSmall, pal::dim);
                dy += 26;
                for (const std::string& c : b.b.changes) {
                    const std::wstring cw = w(c);
                    const float ch = p.measure_height(cw, kLabel, right - text_x - 12);
                    p.fill_circle(text_x + 2, dy + 8, 1.5f, pal::faint);
                    p.text(cw, {text_x + 12, dy, right - text_x - 12, ch}, kLabel, pal::dim, Align::Left, true);
                    dy += ch + 4;
                }
                p.pop_clip();
            }
            y += heights[i] + 4;
        }
        p.pop_clip();
        ui.scrollbar(sid, view, content);
    }
    const Rect bar = foot_bar(ui);
    if (ui.button(ui.id("add-build"), {bar.x, bar.y, 124, bar.h}, L"Add build", Style::Outline, true, (int)Icon::Plus))
        app.pick_build(owner);
    p.text(L"or drop a DLL on the window", {bar.x + 124 + kGap, bar.y, 200, bar.h}, kLabel, pal::faint);
}

// ---- Options ------------------------------------------------------------------------------------
void options(App& app, Ui& ui) {
    Paint& p = ui.p;
    const Rect view{0, kTop + 1, W, H - kTop - 1};
    const uint32_t sid = ui.id("options-scroll");
    const float content = 448;
    const float off = ui.scroll(sid, view, content);
    p.push_clip(view);
    float y = view.y + kPad - off;
    bool changed = false;

    auto section = [&](const wchar_t* name) {
        p.text(name, {kPad + 2, y, 200, 18}, {12, Weight::Medium}, pal::faint);
        y += 24;
    };
    // A box of rows; each row draws its own control at the right, 12 in.
    auto rows = [&](int count, float row_h, auto&& each) {
        const Rect box{kPad, y, W - 2 * kPad, count * row_h};
        p.stroke_round(box, kRBox, pal::line, 1);
        for (int i = 0; i < count; ++i) {
            const Rect r{box.x, box.y + i * row_h, box.w, row_h};
            if (i) p.line(r.x + 1, r.y + 0.5f, r.r() - 1, r.y + 0.5f, pal::line);
            each(i, r);
        }
        y += box.h + 20;
    };
    auto label = [&](const Rect& r, const wchar_t* name, const wchar_t* sub) {
        if (sub) {
            p.text(name, {r.x + 14, r.cy() - 18, 190, 19}, kRowLabel, pal::ink);
            p.text(sub, {r.x + 14, r.cy() + 1, 200, 17}, kSmall, pal::faint);
        } else {
            p.text(name, {r.x + 14, r.y, 190, r.h}, kRowLabel, pal::ink);
        }
    };
    auto control = [](const Rect& r, float w, float h) { return Rect{r.r() - 12 - w, r.cy() - h / 2, w, h}; };

    section(L"Game");
    rows(3, 52, [&](int i, const Rect& r) {
        switch (i) {
        case 0: {
            label(r, L"Start Deadlock", L"When it isn’t running, through Steam");
            bool start = !app.opts.attach_only;
            if (ui.toggle(ui.id("start-game"), r.inset(2, 0), start)) { app.opts.attach_only = !start; changed = true; }
            break;
        }
        case 1: {
            label(r, L"Launch options", L"Passed to Deadlock as it starts");
            static std::wstring args;
            const uint32_t fid = ui.id("args");
            if (!ui.focused(fid)) args = w(app.opts.args);
            const Edit e = ui.field(fid, control(r, 132, 30), args, L"None", 200, {12.5f});
            if (e == Edit::Changed || e == Edit::Commit) { app.opts.args = sys::narrow(args); changed = true; }
            break;
        }
        case 2:
            label(r, L"Give up after", L"If Deadlock doesn’t come up");
            if (ui.stepper(ui.id("timeout"), control(r, 112, 30), app.opts.timeout, 10, 600, 10, L" s")) changed = true;
            break;
        }
    });

    section(L"Loader");
    rows(4, 44, [&](int i, const Rect& r) {
        switch (i) {
        case 0:
            label(r, L"Close after loading", nullptr);
            if (ui.toggle(ui.id("close-after"), r.inset(2, 0), app.opts.close_after)) changed = true;
            break;
        case 1:
            label(r, L"Start minimised", nullptr);
            if (ui.toggle(ui.id("start-min"), r.inset(2, 0), app.opts.start_minimised)) changed = true;
            break;
        case 2:
            label(r, L"Reduce motion", nullptr);
            if (ui.toggle(ui.id("reduced"), r.inset(2, 0), app.opts.reduced_motion)) changed = true;
            break;
        case 3: {
            label(r, L"Accent", nullptr);
            for (int k = launcher::kAccentCount - 1, n = 0; k >= 0; --k, ++n) {
                const float cx = r.r() - 12 - 10 - n * 24;
                const Rect hit{cx - 12, r.cy() - 12, 24, 24};
                const uint32_t id = ui.id("accent", (size_t)k);
                if (ui.press(id, hit)) { app.opts.accent = k; changed = true; }
                const float on = ui.ease(ui.id("accent-on", (size_t)k), app.opts.accent == k ? 1.f : 0.f, 18);
                const float h = ui.hover(id, hit);
                p.fill_circle(cx, r.cy(), 6 + h * 0.8f, rgb(kAccents[k]));
                p.stroke_circle(cx, r.cy(), 9.5f, with_alpha(pal::ink, std::max(on, 0.25f * h)), 1.2f);
            }
            break;
        }
        }
    });

    const std::wstring about = app.install.build_id.empty() ? std::wstring(L"Deadlock isn’t installed")
                                                            : L"Deadlock build " + w(app.install.build_id);
    p.text(about, {kPad + 2, y - 4, W - 2 * kPad, 18}, kSmall, pal::faint);
    p.pop_clip();
    ui.scrollbar(sid, view, content);
    g_toast_floor = H - kPad;
    if (changed) app.save_options();
}

// ---- Log ----------------------------------------------------------------------------------------
void log_page(App& app, Ui& ui, HWND owner) {
    Paint& p = ui.p;
    const Rect view{0, kTop + 1, W, H - kFoot - kTop - 1};
    const float tx = kPad + 62, tw = W - tx - kPad;
    std::vector<float> hs;
    float content = 2 * kGap;
    for (const LogLine& l : app.log) { hs.push_back(std::max(18.f, p.measure_height(l.text, kLabel, tw)) + 8); content += hs.back(); }
    const uint32_t sid = ui.id("log-scroll");
    static size_t seen = 0;
    if (app.log.size() != seen) { ui.scroll_to_end(sid); seen = app.log.size(); }
    const float off = ui.scroll(sid, view, content);
    p.push_clip(view);
    float y = view.y + kGap - off;
    for (size_t i = 0; i < app.log.size(); ++i) {
        const LogLine& l = app.log[i];
        const time_t t = (time_t)(l.at / 1000);
        tm lt{};
        localtime_s(&lt, &t);
        wchar_t stamp[16];
        wcsftime(stamp, 16, L"%H:%M:%S", &lt);
        p.text(stamp, {kPad, y, 60, 18}, kSmall, pal::faint);
        const Color c = l.level == 2 ? ui.accent : l.level == 1 ? pal::warn : pal::dim;
        p.text(l.text, {tx, y + 0.5f, tw, hs[i]}, kLabel, c, Align::Left, true);
        y += hs[i];
    }
    p.pop_clip();
    ui.scrollbar(sid, view, content);
    if (app.log.empty()) empty_note(ui, view, L"Nothing yet", L"What the loader does is written here as it happens.");

    const Rect bar = foot_bar(ui);
    if (ui.button(ui.id("log-copy"), {bar.x, bar.y, 92, bar.h}, L"Copy", Style::Outline, !app.log.empty(), (int)Icon::Copy))
        app.copy_log(owner);
    if (ui.button(ui.id("log-clear"), {bar.x + 92 + 8, bar.y, 76, bar.h}, L"Clear", Style::Quiet, !app.log.empty())) app.clear_log();
    if (ui.button(ui.id("log-file"), {bar.r() - 112, bar.y, 112, bar.h}, L"Open file", Style::Quiet, app.live(), (int)Icon::Folder))
        app.open_log();
}

// ---- toasts and the drop overlay ---------------------------------------------------------------------
// The same toast on every page, standing just above what the page keeps at its foot.
void toasts(App& app, Ui& ui) {
    Paint& p = ui.p;
    float base = g_toast_floor;
    for (auto it = app.toasts.rbegin(); it != app.toasts.rend(); ++it) {
        const Toast& t = *it;
        const float in = ui.ease_from(ui.id("toast", t.id), 0, 1, 16);
        const float age = (float)(app.now - t.born);
        const float out = std::clamp((2.8f - age) / 0.3f, 0.f, 1.f);
        const float a = in * out;
        const Font f{12.5f, Weight::Medium};
        const float tw = std::min(p.measure(t.text, f), W - 2 * kPad - 46);
        const float bw = tw + 46, bh = 34;
        const Rect r{W / 2 - bw / 2, base - bh + 8 * (1 - in), bw, bh};
        p.fill_round({r.x, r.y + 2, r.w, r.h}, kRBox, {0, 0, 0, 0.3f * a});
        p.fill_round(r, kRBox, with_alpha(rgb(0x1b1c20), a));
        p.stroke_round(r, kRBox, white(0.12f * a), 1);
        const Color ic = t.level ? ui.accent : pal::ok;
        p.icon(t.level ? Icon::Warning : Icon::Check, r.x + 17, r.cy(), 13, with_alpha(ic, a), 1.6f);
        p.text(t.text, {r.x + 30, r.y, tw + 2, r.h}, f, with_alpha(pal::ink, a));
        base -= (bh + 8) * a;
        if (in < 1 || out < 1) ui.keep_animating();
    }
}

void drop_overlay(App& app, Ui& ui) {
    const float t = ui.ease(ui.id("drop"), app.drag_over ? 1.f : 0.f, 18);
    if (t < 0.01f) return;
    Paint& p = ui.p;
    const Rect area{0, kTop + 1, W, H - kTop - 1};
    p.fill({area.x, area.y, area.w, area.h - kRCard}, with_alpha(pal::bg, t));
    p.fill_round({area.x, area.b() - 2 * kRCard, area.w, 2 * kRCard}, kRCard, with_alpha(pal::bg, t));
    const Rect box = area.inset(kPad, kPad);
    const Color c = app.drag_ok ? pal::ink : ui.accent;
    p.dashed_round(box, kRBox + 2, with_alpha(c, 0.45f * t), 1.2f);
    const float cy = box.cy() - 18 + 6 * (1 - t);
    p.icon(app.drag_ok ? Icon::Download : Icon::Warning, box.cx(), cy - 16, 26, with_alpha(c, t), 1.5f);
    p.text(app.drag_ok ? L"Drop to add this build" : L"Only DLL files can be added", {box.x, cy + 10, box.w, 22},
           {14, Weight::SemiBold}, with_alpha(pal::ink, t), Align::Center);
    p.text(app.drag_ok ? L"It’s checked before it’s added." : L"Drop a 64-bit DLL.", {box.x, cy + 32, box.w, 20}, kBody,
           with_alpha(pal::dim, t), Align::Center);
}

} // namespace

void reset_screens() {
    g_mark = {};
    g_fade = {};
    g_toast_floor = H - kPad;
}

// The title bar drags the window, away from its two buttons.
bool is_caption(float x, float y) { return y >= 0 && y < kHead && x >= 0 && x < W - 6 - 2 * kBtnW; }

void draw(App& app, Ui& ui, HWND owner) {
    Paint& p = ui.p;
    ui.accent = rgb(kAccents[std::clamp(app.opts.accent, 0, launcher::kAccentCount - 1)]);
    ui.reduced = app.opts.reduced_motion;
    ui.blocked = app.drag_over;

    // The card.
    p.fill_round({0, 0, W, H}, kRCard, pal::bg);
    header(app, ui, owner);

    // Keys: Enter loads from Home, Esc stops a load.
    if (!ui.focused(ui.id("args"))) {
        for (uint32_t k : ui.in.keys) {
            if (k == VK_RETURN && app.page == Page::Home && !app.load.busy() && app.blocked().empty()) app.primary();
            if (k == VK_ESCAPE && app.load.busy()) app.cancel();
        }
    }

    // Pages slide a little as they swap.
    static Page shown = app.page;
    static uint32_t swap = 0;
    if (shown != app.page) { shown = app.page; ++swap; }
    const float in = ui.ease_from(ui.id("page", swap), swap ? 0.f : 1.f, 1, 16);
    D2D1_MATRIX_3X2_F old;
    p.dc()->GetTransform(&old);
    p.dc()->SetTransform(D2D1::Matrix3x2F::Translation(0, 8 * (1 - in)) * old);
    p.dc()->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                             D2D1::IdentityMatrix(), in),
                      nullptr);
    switch (app.page) {
    case Page::Home: home(app, ui, owner); break;
    case Page::Builds: builds(app, ui, owner); break;
    case Page::Log: log_page(app, ui, owner); break;
    case Page::Options: options(app, ui); break;
    }
    p.dc()->PopLayer();
    p.dc()->SetTransform(old);

    toasts(app, ui);
    if (!app.drag_over) ui.tips();
    drop_overlay(app, ui);

    // The card's edge: a dark line outside, a faint light one inside.
    p.stroke_round({-0.5f, -0.5f, W + 1, H + 1}, kRCard + 0.5f, {0, 0, 0, 0.6f}, 1);
    p.stroke_round({0, 0, W, H}, kRCard, white(0.075f), 1);
}

} // namespace gk::loader
