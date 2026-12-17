#include "app/app.h"
#include "app/hooks.h"
#include "features/chams/model.h"
#include "platform/probe.h"

namespace gk::app {
namespace {
namespace model = chams::model;
namespace scene = game::scene;
using Draw = void(__fastcall*)(void*, void*, scene::Mesh*, int, void*, void*, void*);
Draw original = nullptr;
thread_local chams::Batch batch;
thread_local bool drawing = false;
Probe probe{"Game", "Scene draw"};

void hidden(void* self, void* ctx, void* view, void* layer, void* stats) {
    __try {
        original(self, ctx, batch.behind, batch.count, view, layer, stats);
        ++model::hidden_calls;
    } __except (1) { ++model::failures; }
}

void __fastcall draw(void* self, void* ctx, scene::Mesh* meshes, int n, void* view, void* layer, void* stats) {
    hooks::InFlight in;
    if (drawing || !model::requested.load() || !layer || n <= 0 || n > scene::kLimit ||
        mem::rv<uint32_t>((uintptr_t)layer + scene::kLayerMode) != scene::kForward)
        return original(self, ctx, meshes, n, view, layer, stats);
    drawing = true;
    if (model::prepare(batch, meshes, n)) {
        if (batch.count) hidden(self, ctx, view, layer, stats);
        meshes = batch.full;
        ++model::visible_calls;
    }
    original(self, ctx, meshes, n, view, layer, stats);
    drawing = false;
}
} // namespace

void scene_install() {
    static bool tried = false;
    if (tried || !model::requested.load()) return;
    const auto image = mem::module("scenesystem.dll");
    if (!image) return;
    tried = true;
    const auto fn = scene::locate(image);
    if (!fn) return probe.set("model layout unknown");
    model::bound = hooks::create((void*)fn, (void*)&draw, (void**)&original, "scene draw");
    probe.set("%s", model::bound.load() ? "model drawing connected" : "model drawing unavailable");
}
} // namespace gk::app
