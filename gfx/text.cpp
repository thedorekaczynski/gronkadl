// Fonts: loading (embedded Figtree or a system family), kerning, baking, drawing.
#include "gfx/renderer_impl.h"
#include "core/resource_ids.h"
#include "core/resources.h"
#include "core/log.h"
#include <cstring>
#include <string>
#include <vector>

namespace gk::gfx {

// ---- code points ----------------------------------------------------------------------
namespace {
constexpr uint32_t kExtra[] = {0, 0x2026, 0x2022, 0x2192, 0x2190, 0x2191, 0x2193, 0x2014, 0x2013, 0x2212,
                               0x203A, 0x2248, 0x2264, 0x2265, 0x2713, 0x21B5, 0x2318, 0x00B7, 0x20AC};
static_assert(std::size(kExtra) <= 32, "extra glyphs take the slots of the control characters, 1 to 31");
} // namespace
int glyph_slot(uint32_t cp) {
    if (cp >= 32 && cp < 256) return (int)cp;
    for (int i = 1; i < (int)std::size(kExtra); ++i) if (kExtra[i] == cp) return i;
    return '?';
}
uint32_t slot_codepoint(int slot) { return slot > 0 && slot < (int)std::size(kExtra) ? kExtra[slot] : 0; }

uint32_t next_codepoint(const char*& p, const char* end) {
    const auto* s = (const unsigned char*)p;
    uint32_t c = *s++;
    if (c >= 0x80) {
        const int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (extra && (const char*)s + extra <= end) {
            uint32_t cp = c & (0x3F >> extra);
            bool ok = true;
            for (int i = 0; i < extra; ++i) { if ((s[i] & 0xC0) != 0x80) { ok = false; break; } cp = cp << 6 | (s[i] & 0x3F); }
            if (ok) { s += extra; c = cp; } else c = '?';
        } else if (extra) c = '?';
    }
    p = (const char*)s;
    return c;
}

// ---- shaping, for kerning only ---------------------------------------------------------------
// Modern faces keep their kerning in GPOS (no legacy 'kern' table), so the pairs come
// from DirectWrite's shaper. One string that contains every ordered pair of
// printable ASCII (a de Bruijn sequence, 9026 characters) is shaped once per
// face; each glyph's shaped advance minus its nominal advance is the kerning
// of it and the next. Design units, so it holds at every size.
namespace {
struct Source final : IDWriteTextAnalysisSource {
    const wchar_t* text; UINT32 len;
    Source(const wchar_t* t, UINT32 n) : text(t), len(n) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IDWriteTextAnalysisSource)) { *out = this; return S_OK; }
        *out = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE GetTextAtPosition(UINT32 pos, const WCHAR** t, UINT32* n) override {
        if (pos >= len) { *t = nullptr; *n = 0; } else { *t = text + pos; *n = len - pos; }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTextBeforePosition(UINT32 pos, const WCHAR** t, UINT32* n) override {
        if (pos == 0 || pos > len) { *t = nullptr; *n = 0; } else { *t = text; *n = pos; }
        return S_OK;
    }
    DWRITE_READING_DIRECTION STDMETHODCALLTYPE GetParagraphReadingDirection() override { return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT; }
    HRESULT STDMETHODCALLTYPE GetLocaleName(UINT32 pos, UINT32* n, const WCHAR** locale) override { *locale = L"en-us"; *n = len - pos; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetNumberSubstitution(UINT32 pos, UINT32* n, IDWriteNumberSubstitution** sub) override { *sub = nullptr; *n = len - pos; return S_OK; }
};
struct Sink final : IDWriteTextAnalysisSink {
    DWRITE_SCRIPT_ANALYSIS script{};
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IDWriteTextAnalysisSink)) { *out = this; return S_OK; }
        *out = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE SetScriptAnalysis(UINT32, UINT32, const DWRITE_SCRIPT_ANALYSIS* a) override { script = *a; return S_OK; }
    HRESULT STDMETHODCALLTYPE SetLineBreakpoints(UINT32, UINT32, const DWRITE_LINE_BREAKPOINT*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetBidiLevel(UINT32, UINT32, UINT8, UINT8) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetNumberSubstitution(UINT32, UINT32, IDWriteNumberSubstitution*) override { return S_OK; }
};

// De Bruijn sequence B(k, 2): every ordered pair of k symbols exactly once.
void de_bruijn(int k, std::vector<int>& out) {
    std::vector<int> a(k * 2 + 1, 0);
    auto rec = [&](auto&& self, int t, int p) -> void {
        if (t > 2) { if (2 % p == 0) for (int i = 1; i <= p; ++i) out.push_back(a[i]); return; }
        a[t] = a[t - p]; self(self, t + 1, p);
        for (int j = a[t - p] + 1; j < k; ++j) { a[t] = j; self(self, t + 1, t); }
    };
    rec(rec, 1, 1);
    out.push_back(out.front());   // close the cycle: the last pair wraps around
}
} // namespace

void Renderer::Impl::compute_kerning(Face& f) {
    f.kern_done = true;
    ComPtr<IDWriteTextAnalyzer> analyzer;
    if (FAILED(dwrite->CreateTextAnalyzer(&analyzer))) return;
    constexpr int kFirst = 32, kCount = 95;
    std::vector<int> seq; de_bruijn(kCount, seq);
    std::wstring text; text.reserve(seq.size());
    for (int s : seq) text.push_back((wchar_t)(kFirst + s));
    const UINT32 n = (UINT32)text.size();
    Source src(text.c_str(), n); Sink sink;
    if (FAILED(analyzer->AnalyzeScript(&src, 0, n, &sink))) return;
    DWRITE_FONT_FEATURE feats[] = {{DWRITE_FONT_FEATURE_TAG_KERNING, 1}, {DWRITE_FONT_FEATURE_TAG_STANDARD_LIGATURES, 0},
                                   {DWRITE_FONT_FEATURE_TAG_CONTEXTUAL_ALTERNATES, 0}, {DWRITE_FONT_FEATURE_TAG_CONTEXTUAL_LIGATURES, 0}};
    DWRITE_TYPOGRAPHIC_FEATURES tf{feats, (UINT32)std::size(feats)};
    const DWRITE_TYPOGRAPHIC_FEATURES* tfp = &tf;
    const UINT32 range = n;
    const UINT32 cap = n * 3 / 2 + 16;
    std::vector<UINT16> cluster(n), glyphs(cap);
    std::vector<DWRITE_SHAPING_TEXT_PROPERTIES> tprops(n);
    std::vector<DWRITE_SHAPING_GLYPH_PROPERTIES> gprops(cap);
    UINT32 count = 0;
    if (FAILED(analyzer->GetGlyphs(text.c_str(), n, f.face.Get(), FALSE, FALSE, &sink.script, L"en-us", nullptr, &tfp, &range, 1,
                                   cap, cluster.data(), tprops.data(), glyphs.data(), gprops.data(), &count)) || count != n) {
        GK_WARN("[text] kerning: shaping did not map 1:1 (%u glyphs for %u chars)", count, n);
        return;
    }
    DWRITE_FONT_METRICS fm{}; f.face->GetMetrics(&fm);
    std::vector<FLOAT> adv(count); std::vector<DWRITE_GLYPH_OFFSET> off(count);
    if (FAILED(analyzer->GetGlyphPlacements(text.c_str(), cluster.data(), tprops.data(), n, glyphs.data(), gprops.data(), count,
                                            f.face.Get(), (FLOAT)fm.designUnitsPerEm, FALSE, FALSE, &sink.script, L"en-us",
                                            &tfp, &range, 1, adv.data(), off.data()))) return;
    std::vector<DWRITE_GLYPH_METRICS> gm(count);
    f.face->GetDesignGlyphMetrics(glyphs.data(), count, gm.data(), FALSE);
    for (UINT32 i = 0; i + 1 < count; ++i) {
        const int delta = (int)std::lround(adv[i] - (float)gm[i].advanceWidth);
        if (delta) f.kern[(uint16_t)(text[i] << 8 | text[i + 1])] = (int16_t)delta;
    }
}

Face* Renderer::Impl::face_for(const FontSpec& spec) {
    if (!dwrite) {
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5), (IUnknown**)dwrite.GetAddressOf()))) {
            error = "DirectWrite 5 unavailable"; return nullptr;
        }
        if (FAILED(dwrite->CreateInMemoryFontFileLoader(&memory_loader)) || FAILED(dwrite->RegisterFontFileLoader(memory_loader.Get()))) {
            error = "in-memory font loader"; return nullptr;
        }
    }
    const std::string key = std::string(spec.family) + "/" + std::to_string((int)spec.weight);
    if (auto it = faces.find(key); it != faces.end()) return &it->second;
    Face f;
    if (!strcmp(spec.family, "Figtree")) {
        // The variable font: one resource, the instance at the spec's weight
        // taken from its wght axis.
        const auto bytes = resource(GK_RES_FIGTREE);
        ComPtr<IDWriteFontFile> file;
        ComPtr<IDWriteFactory6> f6;
        ComPtr<IDWriteFontResource> res;
        ComPtr<IDWriteFontFace5> face5;
        const DWRITE_FONT_AXIS_VALUE axis{DWRITE_FONT_AXIS_TAG_WEIGHT, (FLOAT)spec.weight};
        if (!bytes.empty() &&
            SUCCEEDED(memory_loader->CreateInMemoryFontFileReference(dwrite.Get(), bytes.data(), (UINT32)bytes.size(), nullptr, &file)) &&
            SUCCEEDED(dwrite.As(&f6)) && SUCCEEDED(f6->CreateFontResource(file.Get(), 0, &res)) &&
            SUCCEEDED(res->CreateFontFace(DWRITE_FONT_SIMULATIONS_NONE, &axis, 1, &face5)))
            f.face = face5;
        else GK_WARN("[text] embedded Figtree unavailable; using a system font");
    } else if (!strcmp(spec.family, "Icons")) {
        const auto bytes = resource(GK_RES_FA_SOLID);
        ComPtr<IDWriteFontFile> file;
        if (bytes.empty() || FAILED(memory_loader->CreateInMemoryFontFileReference(dwrite.Get(), bytes.data(), (UINT32)bytes.size(), nullptr, &file)) ||
            FAILED(dwrite->CreateFontFace(DWRITE_FONT_FACE_TYPE_CFF, 1, file.GetAddressOf(), 0, DWRITE_FONT_SIMULATIONS_NONE, &f.face)))
            GK_WARN("[text] embedded icon font unavailable");
    }
    if (!f.face) {
        ComPtr<IDWriteFontCollection> sys; dwrite->GetSystemFontCollection(&sys);
        std::wstring family(spec.family, spec.family + strlen(spec.family));
        UINT32 index = 0; BOOL exists = FALSE;
        if (sys) sys->FindFamilyName(family.c_str(), &index, &exists);
        if (!exists && sys) sys->FindFamilyName(L"Consolas", &index, &exists);
        if (!exists && sys) sys->FindFamilyName(L"Segoe UI", &index, &exists);
        ComPtr<IDWriteFontFamily> fam; ComPtr<IDWriteFont> font;
        if (!exists || FAILED(sys->GetFontFamily(index, &fam)) ||
            FAILED(fam->GetFirstMatchingFont((DWRITE_FONT_WEIGHT)spec.weight, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &font)) ||
            FAILED(font->CreateFontFace(&f.face))) return nullptr;
    }
    return &faces.emplace(key, std::move(f)).first->second;
}

bool Renderer::set_fonts(std::span<const FontSpec> specs, float bake) {
    Impl& m = *d_;
    constexpr int AW = 2048;
    struct Pending { GlyphImage* image; int x, y, w, h; std::vector<BYTE> alpha; };
    std::vector<Pending> glyphs;
    std::vector<Font> out(specs.size());
    int ax = 1, ay = 1, row = 0;
    IDWriteFactory2* f2 = nullptr;
    // Rasterises one glyph at every sub-pixel phase into the pending list.
    auto bake_glyph = [&](Face& face, Font& dst, uint32_t code, Glyph& g) -> bool {
        UINT16 gi = 0; DWRITE_GLYPH_METRICS gm{};
        if (FAILED(face.face->GetGlyphIndices(&code, 1, &gi)) || !gi) return false;
        face.face->GetDesignGlyphMetrics(&gi, 1, &gm, FALSE);
        g.advance = gm.advanceWidth * dst.design_to_px;
        for (int ph = 0; ph < kPhases; ++ph) {
            FLOAT advance = g.advance;
            DWRITE_GLYPH_RUN run{}; run.fontFace = face.face.Get(); run.fontEmSize = dst.em;
            run.glyphCount = 1; run.glyphIndices = &gi; run.glyphAdvances = &advance;
            ComPtr<IDWriteGlyphRunAnalysis> analysis;
            if (FAILED(f2->CreateGlyphRunAnalysis(&run, nullptr, DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC, DWRITE_MEASURING_MODE_NATURAL,
                                                  DWRITE_GRID_FIT_MODE_ENABLED, DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE,
                                                  (FLOAT)ph / kPhases, 0, &analysis))) continue;
            RECT b{}; analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_ALIASED_1x1, &b);
            const int w = b.right - b.left, h = b.bottom - b.top;
            GlyphImage& im = g.ph[ph];
            im.left = (float)b.left; im.top = (float)b.top; im.w = (float)w; im.h = (float)h;
            if (w <= 0 || h <= 0) continue;
            Pending pg{&im, 0, 0, w, h, std::vector<BYTE>(size_t(w) * h)};
            if (FAILED(analysis->CreateAlphaTexture(DWRITE_TEXTURE_ALIASED_1x1, &b, pg.alpha.data(), (UINT32)pg.alpha.size()))) continue;
            if (ax + w + 1 > AW) { ax = 1; ay += row + 1; row = 0; }
            pg.x = ax; pg.y = ay; ax += w + 1; row = std::max(row, h);
            glyphs.push_back(std::move(pg));
        }
        return true;
    };
    for (size_t fi = 0; fi < specs.size(); ++fi) {
        Face* face = m.face_for(specs[fi]);
        if (!face) return false;
        if (!face->kern_done && strcmp(specs[fi].family, "Icons")) m.compute_kerning(*face);
        if (!f2) f2 = m.dwrite.Get();
        DWRITE_FONT_METRICS fm{}; face->face->GetMetrics(&fm);
        Font& dst = out[fi];
        dst.spec = specs[fi]; dst.bake = bake;
        dst.em = specs[fi].size * bake;
        dst.design_to_px = dst.em / fm.designUnitsPerEm;
        dst.baseline = std::round(fm.ascent * dst.design_to_px) / bake;
        dst.height = std::round((fm.ascent + fm.descent) * dst.design_to_px) / bake;
        dst.kern = face->kern.empty() ? nullptr : &face->kern;
        // An icon font bakes only the code points asked for.
        if (strcmp(specs[fi].family, "Icons")) {
            for (int slot = 1; slot < 256; ++slot) {
                const uint32_t code = slot < 32 ? slot_codepoint(slot) : (uint32_t)slot;
                if (!code) continue;
                bake_glyph(*face, dst, code, dst.glyph[slot]);
                if (slot >= '0' && slot <= '9') dst.tab_advance = std::max(dst.tab_advance, dst.glyph[slot].advance);
            }
        }
        for (uint32_t cp : specs[fi].extra) {
            // Baked in place: the pending list keeps pointers into the glyph.
            if (!bake_glyph(*face, dst, cp, dst.extra[cp])) dst.extra.erase(cp);
        }
        if (!dst.tab_advance) dst.tab_advance = dst.glyph['0'].advance;
    }
    int AH = 256;
    while (AH < ay + row + 1) AH *= 2;
    if (AH > 8192) { m.error = "font atlas overflow"; return false; }
    std::vector<BYTE> atlas(size_t(AW) * AH, 0);
    // The GlyphImage pointers stay valid: `out` and its maps are not resized
    // after baking (unordered_map nodes never move).
    for (const Pending& pg : glyphs) {
        for (int y = 0; y < pg.h; ++y) memcpy(&atlas[size_t(pg.y + y) * AW + pg.x], &pg.alpha[size_t(y) * pg.w], pg.w);
        pg.image->uv = {pg.x / (float)AW, pg.y / (float)AH, pg.w / (float)AW, pg.h / (float)AH};
    }
    ComPtr<ID3D11Texture2D> tex; ComPtr<ID3D11ShaderResourceView> view;
    D3D11_TEXTURE2D_DESC d{}; d.Width = AW; d.Height = AH; d.MipLevels = d.ArraySize = 1; d.Format = DXGI_FORMAT_R8_UNORM;
    d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_IMMUTABLE; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA s{atlas.data(), (UINT)AW, 0};
    if (FAILED(m.dev->CreateTexture2D(&d, &s, &tex)) || FAILED(m.dev->CreateShaderResourceView(tex.Get(), nullptr, &view))) {
        m.error = "font atlas texture"; return false;
    }
    m.font_view = view;
    m.fonts = std::move(out);
    ++m.fonts_version;
    return true;
}

uint64_t Renderer::fonts_version() const { return d_->fonts_version; }
int Renderer::font_count() const { return (int)d_->fonts.size(); }
float Renderer::font_height(FontId f) const { return f >= 0 && f < (int)d_->fonts.size() ? d_->fonts[f].height : 0; }
float Renderer::font_baseline(FontId f) const { return f >= 0 && f < (int)d_->fonts.size() ? d_->fonts[f].baseline : 0; }
float Renderer::font_size(FontId f) const { return f >= 0 && f < (int)d_->fonts.size() ? d_->fonts[f].spec.size : 0; }

// ---- layout of a run: the one loop drawing, measuring and hit-testing share -------------
namespace {
struct Run {
    const Font& F; const char* p; const char* end; float x; int prev = -1;
    // Advances to the next glyph: the glyph, the x it is drawn at, its advance.
    bool next(const Glyph*& glyph, float& at, float& adv) {
        if (p >= end) return false;
        const uint32_t cp = next_codepoint(p, end);
        glyph = F.find(cp);
        const int pair = cp >= 32 && cp < 127 ? (int)cp : -1;   // kerning covers printable ASCII
        if (prev >= 0 && pair >= 0 && F.kern) {
            if (auto it = F.kern->find((uint16_t)(prev << 8 | pair)); it != F.kern->end()) x += it->second * F.design_to_px;
        }
        const bool digit = F.spec.tabular && cp >= '0' && cp <= '9';
        adv = digit ? F.tab_advance : glyph->advance;
        at = digit ? x + (F.tab_advance - glyph->advance) * .5f : x;
        prev = pair;
        return true;
    }
};
} // namespace

float Renderer::text(Point pos, std::string_view s, Color color, FontId f, float maxw) {
    Impl& m = *d_;
    if (f < 0 || f >= (int)m.fonts.size() || s.empty() || color.a <= .001f) return 0;
    const Font& F = m.fonts[f];
    const float k = scale_ / F.bake;   // 1 unless drawn at a scale it was not baked for
    const float x0 = pos.x * scale_, base = std::round((pos.y + F.baseline) * scale_), limit = maxw * F.bake + .5f;
    Run run{F, s.data(), s.data() + s.size(), 0};
    const Glyph* g; float at, adv;
    float end = 0;
    while (run.next(g, at, adv)) {
        if (run.x + adv > limit) break;
        m.glyph(*g, x0 + at * k, base, k, color);
        run.x += adv;
        end = run.x;
    }
    return end / F.bake;
}

// One baked glyph with its pen at physical (x, baseline): the nearest sub-pixel
// phase, the quad snapped to whole pixels.
void Renderer::Impl::glyph(const Glyph& g, float x, float baseline, float k, Color color) {
    float px = std::floor(x);
    int ph = (int)((x - px) * kPhases + .5f);
    if (ph == kPhases) { ph = 0; px += 1; }
    const GlyphImage& gi = g.ph[ph];
    if (gi.w <= 0) return;
    const Rect q{px + gi.left * k, baseline + gi.top * k, gi.w * k, gi.h * k};
    if (culled(q)) return;
    auto v = [&](float u, float w) {
        return Vertex{{q.x + q.w * u, q.y + q.h * w}, {gi.uv.x + gi.uv.w * u, gi.uv.y + gi.uv.h * w}, color, {0, 0}, {1e5f, 1e5f}, 0, ModeText, 0};
    };
    const Vertex six[6] = {v(0, 0), v(1, 0), v(1, 1), v(0, 0), v(1, 1), v(0, 1)};
    emit(six, font_view.Get());
}

void Renderer::icon(Point center, uint32_t cp, Color color, FontId f) {
    Impl& m = *d_;
    if (f < 0 || f >= (int)m.fonts.size() || !cp || color.a <= .001f) return;
    const Font& F = m.fonts[f];
    const Glyph* g = F.find(cp);
    const GlyphImage& gi = g->ph[0];
    const float k = scale_ / F.bake;
    // Pen position that puts the ink box's centre on `center`, rounded to the
    // pixel grid vertically (hinting is vertical), phased horizontally.
    const float pen_x = center.x * scale_ - (gi.left + gi.w * .5f) * k;
    const float base = std::round(center.y * scale_ - (gi.top + gi.h * .5f) * k);
    m.glyph(*g, pen_x, base, k, color);
}

Point Renderer::icon_size(uint32_t cp, FontId f) const {
    if (f < 0 || f >= (int)d_->fonts.size()) return {};
    const Font& F = d_->fonts[f];
    const GlyphImage& gi = F.find(cp)->ph[0];
    return {gi.w / F.bake, gi.h / F.bake};
}

float Renderer::text_width(std::string_view s, FontId f) const {
    if (f < 0 || f >= (int)d_->fonts.size() || s.empty()) return 0;
    const Font& F = d_->fonts[f];
    Run run{F, s.data(), s.data() + s.size(), 0};
    const Glyph* g; float at, adv;
    while (run.next(g, at, adv)) run.x += adv;
    return run.x / F.bake;
}

// The font, its kerning owned rather than pointing into the face.
struct TextMeasure::Data {
    Font font;
    std::unordered_map<uint16_t, int16_t> kern;
};
TextMeasure::TextMeasure() : d_(std::make_unique<Data>()) {}
TextMeasure::~TextMeasure() = default;

float TextMeasure::width(std::string_view s) const {
    const Font& F = d_->font;
    if (s.empty() || F.bake <= 0) return 0;
    Run run{F, s.data(), s.data() + s.size(), 0};
    const Glyph* g; float at, adv;
    while (run.next(g, at, adv)) run.x += adv;
    return run.x / F.bake;
}
float TextMeasure::height() const { return d_->font.height; }

std::shared_ptr<const TextMeasure> Renderer::measure(FontId f) const {
    if (f < 0 || f >= (int)d_->fonts.size()) return nullptr;
    std::shared_ptr<TextMeasure> m(new TextMeasure());
    m->d_->font = d_->fonts[f];
    if (const auto* kern = d_->fonts[f].kern) {
        m->d_->kern = *kern;
        m->d_->font.kern = &m->d_->kern;
    }
    return m;
}

bool Renderer::text_fit(Point p, std::string_view s, Color c, FontId f, float maxw) {
    if (text_width(s, f) <= maxw + .5f) { text(p, s, c, f); return false; }
    const float dots = text_width("\xE2\x80\xA6", f);
    const float w = text(p, s, c, f, std::max(0.f, maxw - dots));
    text({p.x + w, p.y}, "\xE2\x80\xA6", c, f);
    return true;
}

void Renderer::text_centered(Rect r, std::string_view s, Color c, FontId f) {
    if (f < 0 || f >= (int)d_->fonts.size()) return;
    text({r.x + (r.w - text_width(s, f)) * .5f, r.y + (r.h - d_->fonts[f].height) * .5f}, s, c, f);
}

size_t Renderer::text_fit_count(std::string_view s, FontId f, float w) const {
    if (f < 0 || f >= (int)d_->fonts.size()) return 0;
    const Font& F = d_->fonts[f];
    Run run{F, s.data(), s.data() + s.size(), 0};
    const Glyph* g; float at, adv;
    const char* last = s.data();
    // The byte offset nearest to x = w: the caret position a click lands on.
    while (run.next(g, at, adv)) {
        if ((run.x + adv * .5f) / F.bake > w) break;
        run.x += adv;
        last = run.p;
    }
    return (size_t)(last - s.data());
}

float Renderer::text_x(std::string_view s, size_t offset, FontId f) const {
    return text_width(s.substr(0, std::min(offset, s.size())), f);
}

} // namespace gk::gfx
