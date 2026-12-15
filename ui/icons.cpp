// Brand art drawn by code: the G mark, rasterised at the exact pixel size it is
// shown at (4x4 supersampled), so it is as crisp as the text beside it.
#include "ui/internal.h"
#include <cmath>
#include <unordered_map>
#include <vector>

namespace gk::ui::detail {

namespace {
// The gromo G in its SVG's units (viewBox 0 0 200 200): an annulus sector
// (r 30..64, the opening between -33.99 and 28.07 degrees, y down), a crossbar
// and a stem, all inside the r = 64 disc.
bool in_mark(float x, float y) {
    const float dx = x - 100, dy = y - 100;
    if (dx * dx + dy * dy > 64 * 64) return false;
    if (x >= 98 && x <= 164 && y >= 92 && y <= 116) return true;
    if (x >= 130 && x <= 164 && y >= 92 && y <= 152) return true;
    const float ax = x - 100.0321f, ay = y - 99.9774f;
    const float d2 = ax * ax + ay * ay;
    if (d2 < 30 * 30 || d2 > 64 * 64) return false;
    const float deg = std::atan2(ay, ax) * 57.2957795f;
    return !(deg > -33.99f && deg < 28.07f);
}
std::unordered_map<int, gfx::ImageId> g_marks;
} // namespace

// The mark, `size` logical units tall, centred on `c`, in `col`.
void brand_mark(Point c, float size, Color col) {
    const float scale = R().scale();
    const int px = std::max(8, (int)std::lround(size * scale));
    auto it = g_marks.find(px);
    if (it == g_marks.end()) {
        std::vector<uint8_t> rgba((size_t)px * px * 4);
        // Ink box x 36.045..163.985, y 36.011..163.964.
        const float x0 = 36.045f, y0 = 36.011f, span = 163.964f - 36.011f;
        constexpr int ss = 4;
        for (int y = 0; y < px; ++y)
            for (int x = 0; x < px; ++x) {
                int hits = 0;
                for (int sy = 0; sy < ss; ++sy)
                    for (int sx = 0; sx < ss; ++sx)
                        hits += in_mark(x0 + (x + (sx + .5f) / ss) / px * span, y0 + (y + (sy + .5f) / ss) / px * span);
                uint8_t* p = &rgba[((size_t)y * px + x) * 4];
                p[0] = p[1] = p[2] = 255;
                p[3] = (uint8_t)std::lround(255.f * hits / (ss * ss));
            }
        it = g_marks.emplace(px, R().add_image(rgba.data(), px, px)).first;
    }
    const float s = px / scale;
    // Whole physical pixels, so the bitmap maps 1:1.
    const float x = std::round((c.x - s * .5f) * scale) / scale, y = std::round((c.y - s * .5f) * scale) / scale;
    R().image({x, y, s, s}, it->second, A(col));
}

} // namespace gk::ui::detail
