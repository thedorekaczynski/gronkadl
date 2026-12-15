#include "ui/art.h"
#include "ui/internal.h"
#include "core/resource_ids.h"
#include "core/resources.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace gk::ui::art {
namespace {

struct Entry { uint16_t x, y, w, h; Look look; };
constexpr uint32_t kBase = 0x40000000u;   // above every font codepoint
constexpr uint32_t kMax = 4096;

std::vector<Entry>& entries() { static std::vector<Entry> e; return e; }

// One upload per renderer: the menu and the world are drawn by different ones.
struct Upload { const gfx::Renderer* r; gfx::ImageId id; int w, h; };
std::vector<Upload>& uploads() { static std::vector<Upload> u; return u; }

const Upload* atlas_for(gfx::Renderer& r) {
    for (const Upload& u : uploads()) if (u.r == &r) return u.id ? &u : nullptr;
    Upload u{&r, 0, 0, 0};
    const auto bytes = gk::resource(GK_RES_ART_ATLAS);
    if (!bytes.empty()) {
        u.id = r.add_png(bytes);
        const auto info = r.image_info(u.id);
        u.w = info.w; u.h = info.h;
        if (u.w <= 0 || u.h <= 0) u.id = 0;
    }
    uploads().push_back(u);
    return u.id ? &uploads().back() : nullptr;
}
const Upload* atlas() { return atlas_for(detail::R()); }

const Entry* entry(Icon i) {
    const uint32_t v = (uint32_t)i;
    if (v < kBase || v - kBase >= entries().size()) return nullptr;
    return &entries()[v - kBase];
}

Rect uv_of(const Entry& e, const Upload& a) {
    return {e.x / (float)a.w, e.y / (float)a.h, e.w / (float)a.w, e.h / (float)a.h};
}

} // namespace

Icon icon(int x, int y, int w, int h, Look look) {
    auto& t = entries();
    for (size_t k = 0; k < t.size(); ++k)
        if (t[k].x == x && t[k].y == y && t[k].w == w && t[k].h == h && t[k].look == look) return (Icon)(kBase + (uint32_t)k);
    if (t.size() >= kMax || w <= 0 || h <= 0) return Icon::None;
    t.push_back({(uint16_t)x, (uint16_t)y, (uint16_t)w, (uint16_t)h, look});
    return (Icon)(kBase + (uint32_t)(t.size() - 1));
}

bool is_art(Icon i) { return (uint32_t)i >= kBase; }

bool draw(gfx::Renderer& r, Rect at, Icon i, Color tint, float radius) {
    const Entry* e = entry(i);
    const Upload* a = e ? atlas_for(r) : nullptr;
    if (!a) return false;
    const Color c = e->look == Look::Glyph ? tint : Color{1, 1, 1, tint.a};
    r.image(at, a->id, c, radius, uv_of(*e, *a));
    return true;
}

} // namespace gk::ui::art

namespace gk::ui::detail {

bool draw_art(Point center, Icon i, Color c, int f) {
    if (!art::is_art(i)) return false;
    const art::Entry* e = art::entry(i);
    const art::Upload* a = e ? art::atlas() : nullptr;
    if (!a) return true;
    // Pictures fill their square; a glyph's art has its own margin, so it
    // sits a little larger than a font icon of the same font.
    const float size = f == F_IconSmall ? 15.f : f == F_IconLarge ? 24.f : f == F_Icon ? 19.f : std::round(font_h(f) * 1.3f);
    const Rect r{std::round(center.x - size * .5f), std::round(center.y - size * .5f), size, size};
    const bool glyph = e->look == art::Look::Glyph;
    const Color tint = glyph ? c : Color{1, 1, 1, c.a};
    R().image(r, a->id, A(tint), glyph ? 0.f : std::round(size * .24f), art::uv_of(*e, *a));
    return true;
}

} // namespace gk::ui::detail
