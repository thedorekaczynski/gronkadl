#include "features/chams/logic.h"
#include <cstdio>
#include <cstring>

namespace gk::chams {

bool Batch::prepare(const game::scene::Mesh* meshes, int n, Paint (*select)(uintptr_t, const void*), const void* ctx) {
    count = 0;
    if (!meshes || n <= 0 || n > game::scene::kLimit || !mem::read((uintptr_t)meshes, full, n * sizeof(*meshes)))
        return false;
    bool changed = false;
    Paint paint;
    uintptr_t prior = 0;
    for (int i = 0; i < n; ++i) {
        auto& entry = full[i];
        if (!entry.object) continue;
        if (entry.object != prior) {
            prior = entry.object;
            paint = select(prior, ctx);
        }
        if (!paint.visible) continue;
        if (paint.hidden) {
            behind[count] = entry;
            behind[count++].material = paint.hidden;
        }
        entry.material = paint.visible;
        changed = true;
    }
    return changed;
}

constexpr const char* header =
    "<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d} "
    "format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->\n";

void model_text(Color color, bool hidden, char* out, size_t size) {
    if (hidden) {
        // Current core shader DATA: Forward + skinned/morph inputs, Always
        // depth, no depth/stencil writes.
        snprintf(out, size,
            "%s{ shader = \"solidcolor.vfx\" F_MORPH_SUPPORTED = 1 F_IGNOREZ = 1 "
            "F_DISABLE_Z_WRITE = 1 F_DISABLE_STENCIL_WRITE = 1 "
            "g_vColorTint = [%.6f, %.6f, %.6f] }",
            header, color.r, color.g, color.b);
    } else {
        // Five resources checked in the current citadel VPK. Normal Forward depth.
        snprintf(out, size,
            "%s{ shader = \"pbr.vfx\" F_UNLIT = 1 "
            "g_nTextureColorTintMode1 = 1 g_bMaskColorTint1 = 1 g_vColorTint1 = [%.6f, %.6f, %.6f] "
            "g_tColor = resource:\"materials/default/default_color_tga_22e6f7.vtex\" "
            "g_tNormalRoughness = resource:\"materials/default/default_normal_tga_7be61377.vtex\" "
            "g_tTintMask = resource:\"materials/default/default_mask_tga_344101f8.vtex\" "
            "g_tSelfIllumMask = resource:\"materials/default/default_mask_tga_344101f8.vtex\" "
            "g_tAmbientOcclusion = resource:\"materials/default/default_ao_tga_559f1ac6.vtex\" }",
            header, color.r, color.g, color.b);
    }
}

bool choose(const Wants& w, const Seen& s, game::outline::Look& look) {
    if (!s.found || !s.alive || s.dormant) return false;
    if (s.enemy ? !w.enemies : !w.teammates) return false;
    look.mode = game::outline::Through;
    look.rgba = game::outline::pack(!s.enemy ? w.team : w.behind && s.covered ? w.hidden : w.enemy);
    look.fill = w.to_health ? -1.f : 1.f;
    return true;
}

} // namespace gk::chams
