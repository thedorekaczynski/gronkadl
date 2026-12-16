// loader/paint.cpp - see paint.h.
#include "loader/paint.h"
#include "core/resource_ids.h"
#include <windows.h>
#include <d2d1_1helper.h>
#include <d2d1effects.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace gk::loader {

Color mix(Color a, Color b, float t) {
    t = std::clamp(t, 0.f, 1.f);
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}

namespace {

D2D1_RECT_F rf(const Rect& r) { return D2D1::RectF(r.x, r.y, r.x + r.w, r.y + r.h); }

// A small SVG path reader for the icons and the mark: M L H V A C Z, absolute
// and relative, with implicit repeats.
bool read_path(ID2D1Factory1* f, const char* d, ID2D1PathGeometry** out) {
    ComPtr<ID2D1PathGeometry> g;
    if (FAILED(f->CreatePathGeometry(&g))) return false;
    ComPtr<ID2D1GeometrySink> s;
    if (FAILED(g->Open(&s))) return false;
    s->SetFillMode(D2D1_FILL_MODE_WINDING);
    const char* p = d;
    char cmd = 0;
    float cx = 0, cy = 0, sx = 0, sy = 0;
    bool open = false;
    auto skip = [&] { while (*p == ' ' || *p == ',' || *p == '\n' || *p == '\t') ++p; };
    auto num = [&]() -> float { skip(); char* e = nullptr; const float v = strtof(p, &e); p = e; return v; };
    auto flag = [&]() -> int { skip(); const int v = *p == '1'; ++p; return v; };
    auto begin = [&](float x, float y) {
        if (open) s->EndFigure(D2D1_FIGURE_END_OPEN);
        s->BeginFigure(D2D1::Point2F(x, y), D2D1_FIGURE_BEGIN_FILLED);
        open = true;
        sx = x; sy = y;
    };
    auto ensure = [&] { if (!open) begin(cx, cy); };
    for (;;) {
        skip();
        if (!*p) break;
        if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) cmd = *p++;
        const bool rel = cmd >= 'a';
        switch (cmd) {
        case 'M': case 'm': {
            float x = num(), y = num();
            if (rel) { x += cx; y += cy; }
            begin(x, y);
            cx = x; cy = y;
            cmd = rel ? 'l' : 'L';
            break;
        }
        case 'L': case 'l': {
            float x = num(), y = num();
            if (rel) { x += cx; y += cy; }
            ensure();
            s->AddLine(D2D1::Point2F(x, y));
            cx = x; cy = y;
            break;
        }
        case 'H': case 'h': {
            float x = num();
            if (rel) x += cx;
            ensure();
            s->AddLine(D2D1::Point2F(x, cy));
            cx = x;
            break;
        }
        case 'V': case 'v': {
            float y = num();
            if (rel) y += cy;
            ensure();
            s->AddLine(D2D1::Point2F(cx, y));
            cy = y;
            break;
        }
        case 'C': case 'c': {
            float x1 = num(), y1 = num(), x2 = num(), y2 = num(), x = num(), y = num();
            if (rel) { x1 += cx; y1 += cy; x2 += cx; y2 += cy; x += cx; y += cy; }
            ensure();
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), D2D1::Point2F(x, y)));
            cx = x; cy = y;
            break;
        }
        case 'A': case 'a': {
            const float rx = num(), ry = num(), rot = num();
            const int large = flag(), sweep = flag();
            float x = num(), y = num();
            if (rel) { x += cx; y += cy; }
            ensure();
            s->AddArc(D2D1::ArcSegment(D2D1::Point2F(x, y), D2D1::SizeF(rx, ry), rot,
                                       sweep ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                                       large ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
            cx = x; cy = y;
            break;
        }
        case 'Z': case 'z':
            if (open) { s->EndFigure(D2D1_FIGURE_END_CLOSED); open = false; }
            cx = sx; cy = sy;
            break;
        default:
            ++p;
            break;
        }
    }
    if (open) s->EndFigure(D2D1_FIGURE_END_OPEN);
    if (FAILED(s->Close())) return false;
    *out = g.Detach();
    return true;
}

bool combine(ID2D1Factory1* f, ID2D1Geometry* a, ID2D1Geometry* b, D2D1_COMBINE_MODE mode, ComPtr<ID2D1PathGeometry>& out) {
    ComPtr<ID2D1PathGeometry> g;
    ComPtr<ID2D1GeometrySink> s;
    if (FAILED(f->CreatePathGeometry(&g)) || FAILED(g->Open(&s))) return false;
    if (FAILED(a->CombineWithGeometry(b, mode, nullptr, 0.01f, s.Get())) || FAILED(s->Close())) return false;
    out = g;
    return true;
}

// The icons, in a 24-unit box, stroked.
const char* icon_svg(Icon i) {
    switch (i) {
    case Icon::Sliders: return "M4 7h9 M19 7h1 M4 17h3 M13 17h7 M18 7a2 2 0 1 1-4 0a2 2 0 1 1 4 0 M12 17a2 2 0 1 1-4 0a2 2 0 1 1 4 0";
    case Icon::Minus: return "M6 12h12";
    case Icon::Close: return "M7 7l10 10 M17 7L7 17";
    case Icon::ChevronRight: return "M10 7l5 5-5 5";
    case Icon::Check: return "M5.5 12.5l4 4L18.5 7.5";
    case Icon::Plus: return "M12 5.5v13 M5.5 12h13";
    case Icon::Folder: return "M3.5 6.5h6l2 2.5h9v9.5h-17z";
    case Icon::Copy: return "M9 9h11v11H9z M15 9V4H4v11h5";
    case Icon::Download: return "M12 4v11 M7 10.5l5 5 5-5 M5 20h14";
    case Icon::Warning: return "M12 4L21 19.5H3z M12 10v4.5 M12 17.2v.1";
    }
    return "";
}

} // namespace

bool Paint::init(ID2D1Factory1* d2d, IDWriteFactory5* dw) {
    d2d_ = d2d;
    dw_ = dw;

    // Geist, from the exe's resources, as a private collection.
    if (FAILED(dw_->CreateInMemoryFontFileLoader(&loader_)) || FAILED(dw_->RegisterFontFileLoader(loader_.Get()))) return false;
    ComPtr<IDWriteFontSetBuilder1> builder;
    if (FAILED(dw_->CreateFontSetBuilder(&builder))) return false;
    for (int id : {GK_RES_GEIST_REGULAR, GK_RES_GEIST_MEDIUM, GK_RES_GEIST_SEMIBOLD}) {
        HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), (LPCWSTR)RT_RCDATA);
        HGLOBAL h = r ? LoadResource(nullptr, r) : nullptr;
        const void* data = h ? LockResource(h) : nullptr;
        if (!data) return false;
        ComPtr<IDWriteFontFile> file;
        if (FAILED(loader_->CreateInMemoryFontFileReference(dw_, data, SizeofResource(nullptr, r), nullptr, &file))) return false;
        builder->AddFontFile(file.Get());
    }
    ComPtr<IDWriteFontSet> set;
    if (FAILED(builder->CreateFontSet(&set)) || FAILED(dw_->CreateFontCollectionFromFontSet(set.Get(), &geist_))) return false;

    if (SUCCEEDED(dw_->CreateTypography(&tabular_))) {
        tabular_->AddFontFeature({DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1});
    }

    D2D1_STROKE_STYLE_PROPERTIES1 sp = D2D1::StrokeStyleProperties1(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                                    D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    d2d_->CreateStrokeStyle(sp, nullptr, 0, &round_);
    D2D1_STROKE_STYLE_PROPERTIES1 dp = D2D1::StrokeStyleProperties1(D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
                                                                    D2D1_LINE_JOIN_MITER, 10, D2D1_DASH_STYLE_CUSTOM);
    const float dashes[] = {4, 4};
    d2d_->CreateStrokeStyle(dp, dashes, 2, &dash_);

    // The G, built from its SVG (viewBox 0 0 200 200): an arc r 47 stroked
    // 34 wide (a ring r 30..64 with square ends on the radii at -33.99 and
    // 28.07 degrees), a crossbar and a stem, all clipped to the r 64 disc.
    // The ring's centre is where the arc's two end points put it.
    ComPtr<ID2D1PathGeometry> band, bar, stem, disc, u1, u2;
    const float ax = 100.0321f, ay = 99.9774f;
    const float a0 = -33.99f * 0.01745329f, a1 = 28.07f * 0.01745329f;
    char d[512];
    snprintf(d, sizeof d, "M %.4f %.4f A 64 64 0 1 0 %.4f %.4f L %.4f %.4f A 30 30 0 1 1 %.4f %.4f Z",
             ax + 64 * cosf(a0), ay + 64 * sinf(a0), ax + 64 * cosf(a1), ay + 64 * sinf(a1),
             ax + 30 * cosf(a1), ay + 30 * sinf(a1), ax + 30 * cosf(a0), ay + 30 * sinf(a0));
    if (!read_path(d2d_, d, &band) || !read_path(d2d_, "M98 92h66v24H98z", &bar) ||
        !read_path(d2d_, "M130 92h34v60h-34z", &stem) ||
        !read_path(d2d_, "M164 100A64 64 0 1 1 36 100A64 64 0 1 1 164 100z", &disc))
        return false;
    if (!combine(d2d_, band.Get(), bar.Get(), D2D1_COMBINE_MODE_UNION, u1) ||
        !combine(d2d_, u1.Get(), stem.Get(), D2D1_COMBINE_MODE_UNION, u2) ||
        !combine(d2d_, u2.Get(), disc.Get(), D2D1_COMBINE_MODE_INTERSECT, mark_))
        return false;
    return true;
}

void Paint::begin(ID2D1DeviceContext* dc) {
    dc_ = dc;
    // A brush belongs to the device it was made on (the window's GPU, or the
    // software target the icons are drawn on): make one per device.
    ComPtr<ID2D1Device> device;
    dc_->GetDevice(&device);
    if (!brush_ || device.Get() != brush_device_) {
        brush_.Reset();
        dc_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &brush_);
        brush_device_ = device.Get();
    }
    dc_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    dc_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    if (layouts_.size() > 600) layouts_.clear();
}

void Paint::end() { dc_ = nullptr; }

ID2D1SolidColorBrush* Paint::brush(Color c) {
    brush_->SetColor(D2D1::ColorF(c.r, c.g, c.b, c.a));
    return brush_.Get();
}

void Paint::fill(const Rect& r, Color c) {
    if (c.a <= 0) return;
    dc_->FillRectangle(rf(r), brush(c));
}

void Paint::fill_round(const Rect& r, float radius, Color c) {
    if (c.a <= 0) return;
    dc_->FillRoundedRectangle(D2D1::RoundedRect(rf(r), radius, radius), brush(c));
}

void Paint::stroke_round(const Rect& r, float radius, Color c, float width) {
    if (c.a <= 0) return;
    const float h = width / 2;
    dc_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.x + h, r.y + h, r.r() - h, r.b() - h), radius - h, radius - h),
                              brush(c), width);
}

void Paint::dashed_round(const Rect& r, float radius, Color c, float width) {
    if (c.a <= 0) return;
    const float h = width / 2;
    dc_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.x + h, r.y + h, r.r() - h, r.b() - h), radius - h, radius - h),
                              brush(c), width, dash_.Get());
}

void Paint::line(float x0, float y0, float x1, float y1, Color c, float width) {
    if (c.a <= 0) return;
    dc_->DrawLine(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1), brush(c), width);
}

void Paint::fill_circle(float cx, float cy, float radius, Color c) {
    if (c.a <= 0) return;
    dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), brush(c));
}

void Paint::stroke_circle(float cx, float cy, float radius, Color c, float width) {
    if (c.a <= 0) return;
    dc_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), brush(c), width);
}

void Paint::polyline(const float* xy, int n, float progress, Color c, float width) {
    if (c.a <= 0 || n < 2 || progress <= 0) return;
    float total = 0;
    for (int i = 1; i < n; ++i) total += hypotf(xy[2 * i] - xy[2 * i - 2], xy[2 * i + 1] - xy[2 * i - 1]);
    float left = total * std::min(progress, 1.f);
    ComPtr<ID2D1PathGeometry> g;
    ComPtr<ID2D1GeometrySink> s;
    if (FAILED(d2d_->CreatePathGeometry(&g)) || FAILED(g->Open(&s))) return;
    s->BeginFigure(D2D1::Point2F(xy[0], xy[1]), D2D1_FIGURE_BEGIN_HOLLOW);
    for (int i = 1; i < n && left > 0; ++i) {
        const float x0 = xy[2 * i - 2], y0 = xy[2 * i - 1], x1 = xy[2 * i], y1 = xy[2 * i + 1];
        const float len = hypotf(x1 - x0, y1 - y0);
        const float k = len > left ? left / len : 1.f;
        s->AddLine(D2D1::Point2F(x0 + (x1 - x0) * k, y0 + (y1 - y0) * k));
        left -= len;
    }
    s->EndFigure(D2D1_FIGURE_END_OPEN);
    s->Close();
    dc_->DrawGeometry(g.Get(), brush(c), width, round_.Get());
}

void Paint::arc(float cx, float cy, float radius, float a0, float a1, Color c, float width) {
    if (c.a <= 0 || a1 <= a0) return;
    if (a1 - a0 >= 6.2831f) { stroke_circle(cx, cy, radius, c, width); return; }
    ComPtr<ID2D1PathGeometry> g;
    ComPtr<ID2D1GeometrySink> s;
    if (FAILED(d2d_->CreatePathGeometry(&g)) || FAILED(g->Open(&s))) return;
    auto pt = [&](float a) { return D2D1::Point2F(cx + radius * sinf(a), cy - radius * cosf(a)); };
    s->BeginFigure(pt(a0), D2D1_FIGURE_BEGIN_HOLLOW);
    s->AddArc(D2D1::ArcSegment(pt(a1), D2D1::SizeF(radius, radius), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE,
                               a1 - a0 > 3.14159265f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    s->EndFigure(D2D1_FIGURE_END_OPEN);
    s->Close();
    dc_->DrawGeometry(g.Get(), brush(c), width, round_.Get());
}

void Paint::mark(float cx, float cy, float size, Color c) {
    if (!mark_ || c.a <= 0) return;
    // Ink box x 36.045..163.985, y 36.011..163.964: centre (100.015, 99.99).
    const float k = size / 127.94f;
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    dc_->SetTransform(D2D1::Matrix3x2F::Translation(-100.015f, -99.99f) * D2D1::Matrix3x2F::Scale(k, k) *
                      D2D1::Matrix3x2F::Translation(cx, cy) * old);
    dc_->FillGeometry(mark_.Get(), brush(c));
    dc_->SetTransform(old);
}

ID2D1PathGeometry* Paint::icon_path(Icon i) {
    auto& slot = icons_[(int)i];
    if (!slot) read_path(d2d_, icon_svg(i), &slot);
    return slot.Get();
}

void Paint::icon(Icon i, float cx, float cy, float size, Color c, float width) {
    ID2D1PathGeometry* g = icon_path(i);
    if (!g || c.a <= 0) return;
    const float k = size / 24.f;
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    dc_->SetTransform(D2D1::Matrix3x2F::Translation(-12, -12) * D2D1::Matrix3x2F::Scale(k, k) *
                      D2D1::Matrix3x2F::Translation(cx, cy) * old);
    dc_->DrawGeometry(g, brush(c), width / k, round_.Get());
    dc_->SetTransform(old);
}

IDWriteTextFormat* Paint::format(const Font& f) {
    const uint32_t key = (uint32_t)(f.size * 8) | ((uint32_t)f.weight << 12) | ((uint32_t)f.mono << 24);
    auto& slot = formats_[key];
    if (!slot) {
        if (f.mono)
            dw_->CreateTextFormat(L"Consolas", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                  DWRITE_FONT_STRETCH_NORMAL, f.size, L"en-us", &slot);
        else
            dw_->CreateTextFormat(L"Geist", geist_.Get(), (DWRITE_FONT_WEIGHT)f.weight, DWRITE_FONT_STYLE_NORMAL,
                                  DWRITE_FONT_STRETCH_NORMAL, f.size, L"en-us", &slot);
    }
    return slot.Get();
}

IDWriteTextLayout* Paint::layout(std::wstring_view s, const Font& f, float width, Align a, bool wrap) {
    std::wstring key(s);
    wchar_t tag[64];
    swprintf(tag, 64, L"\x1f%.2f|%d|%d|%.1f|%d|%d", f.size, (int)f.weight, (int)f.mono, width, (int)a, (int)wrap);
    key += tag;
    auto it = layouts_.find(key);
    if (it != layouts_.end()) return it->second.Get();
    IDWriteTextFormat* fmt = format(f);
    if (!fmt) return nullptr;
    ComPtr<IDWriteTextLayout> l;
    if (FAILED(dw_->CreateTextLayout(s.data(), (UINT32)s.size(), fmt, std::max(1.f, width), 1000, &l))) return nullptr;
    const DWRITE_TEXT_RANGE all{0, (UINT32)s.size()};
    if (tabular_) l->SetTypography(tabular_.Get(), all);
    l->SetTextAlignment(a == Align::Left ? DWRITE_TEXT_ALIGNMENT_LEADING
                        : a == Align::Center ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_TRAILING);
    if (!wrap) {
        l->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        ComPtr<IDWriteInlineObject> sign;
        if (SUCCEEDED(dw_->CreateEllipsisTrimmingSign(fmt, &sign))) l->SetTrimming(&trim, sign.Get());
    } else {
        l->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    }
    // Headings set a little tighter.
    if (f.size >= 18) {
        ComPtr<IDWriteTextLayout1> l1;
        if (SUCCEEDED(l.As(&l1))) l1->SetCharacterSpacing(-f.size * 0.02f, 0, 0, all);
    }
    IDWriteTextLayout* raw = l.Get();
    layouts_.emplace(std::move(key), std::move(l));
    return raw;
}

void Paint::text(std::wstring_view s, const Rect& r, const Font& f, Color c, Align a, bool wrap) {
    if (s.empty() || c.a <= 0) return;
    IDWriteTextLayout* l = layout(s, f, r.w, a, wrap);
    if (!l) return;
    DWRITE_TEXT_METRICS m{};
    l->GetMetrics(&m);
    const float y = wrap ? r.y : r.y + (r.h - m.height) / 2;
    dc_->DrawTextLayout(D2D1::Point2F(r.x, std::round(y * 2) / 2), l, brush(c), D2D1_DRAW_TEXT_OPTIONS_NONE);
}

float Paint::measure(std::wstring_view s, const Font& f) {
    if (s.empty()) return 0;
    IDWriteTextLayout* l = layout(s, f, 4000, Align::Left, false);
    if (!l) return 0;
    DWRITE_TEXT_METRICS m{};
    l->GetMetrics(&m);
    return m.widthIncludingTrailingWhitespace;
}

float Paint::measure_height(std::wstring_view s, const Font& f, float width) {
    if (s.empty()) return 0;
    IDWriteTextLayout* l = layout(s, f, width, Align::Left, true);
    if (!l) return 0;
    DWRITE_TEXT_METRICS m{};
    l->GetMetrics(&m);
    return m.height;
}

float Paint::caret_x(std::wstring_view s, const Font& f, size_t i) {
    if (s.empty() || i == 0) return 0;
    IDWriteTextLayout* l = layout(s, f, 4000, Align::Left, false);
    if (!l) return 0;
    float x = 0, y = 0;
    DWRITE_HIT_TEST_METRICS m{};
    l->HitTestTextPosition((UINT32)std::min(i, s.size()), FALSE, &x, &y, &m);
    return x;
}

size_t Paint::hit_index(std::wstring_view s, const Font& f, float x) {
    if (s.empty()) return 0;
    IDWriteTextLayout* l = layout(s, f, 4000, Align::Left, false);
    if (!l) return 0;
    BOOL trailing = FALSE, inside = FALSE;
    DWRITE_HIT_TEST_METRICS m{};
    l->HitTestPoint(x, 1, &trailing, &inside, &m);
    return std::min(s.size(), (size_t)m.textPosition + (trailing ? m.length : 0));
}

void Paint::shadow(const Rect& r, float radius, float blur, float dy, float opacity) {
    const float pad = blur * 3;
    float dpi_x = 96, dpi_y = 96;
    dc_->GetDpi(&dpi_x, &dpi_y);
    ComPtr<ID2D1Device> device;
    dc_->GetDevice(&device);
    if (!shadow_fx_ || shadow_rect_.w != r.w || shadow_rect_.h != r.h || shadow_dpi_ != dpi_x || shadow_device_ != device.Get()) {
        shadow_fx_.Reset();
        shadow_src_.Reset();
        const D2D1_SIZE_U px{(UINT32)std::ceil((r.w + 2 * pad) * dpi_x / 96), (UINT32)std::ceil((r.h + 2 * pad) * dpi_y / 96)};
        const D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), dpi_x, dpi_y);
        if (FAILED(dc_->CreateBitmap(px, nullptr, 0, bp, &shadow_src_))) return;
        ComPtr<ID2D1Image> old;
        dc_->GetTarget(&old);
        D2D1_MATRIX_3X2_F t;
        dc_->GetTransform(&t);
        dc_->SetTarget(shadow_src_.Get());
        dc_->SetTransform(D2D1::Matrix3x2F::Identity());
        dc_->Clear(D2D1::ColorF(0, 0, 0, 0));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(pad, pad, pad + r.w, pad + r.h), radius, radius), brush({0, 0, 0, 1}));
        dc_->SetTarget(old.Get());
        dc_->SetTransform(t);
        if (FAILED(dc_->CreateEffect(CLSID_D2D1Shadow, &shadow_fx_))) return;
        shadow_fx_->SetInput(0, shadow_src_.Get());
        shadow_rect_ = r;
        shadow_dpi_ = dpi_x;
        shadow_device_ = device.Get();
    }
    shadow_fx_->SetValue(D2D1_SHADOW_PROP_BLUR_STANDARD_DEVIATION, blur);
    shadow_fx_->SetValue(D2D1_SHADOW_PROP_COLOR, D2D1::Vector4F(0, 0, 0, opacity));
    dc_->DrawImage(shadow_fx_.Get(), D2D1::Point2F(r.x - pad, r.y - pad + dy));
}

void Paint::push_clip(const Rect& r) { dc_->PushAxisAlignedClip(rf(r), D2D1_ANTIALIAS_MODE_ALIASED); }
void Paint::pop_clip() { dc_->PopAxisAlignedClip(); }

} // namespace gk::loader
