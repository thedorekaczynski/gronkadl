// gfx/mesh.h - a hero's mesh (a .ghm from tools/hero_models.py) drawn with
// its idle loop into a texture of its own, for the menu to show.
//
// The file (up to ~35 MB) is read and checked on a thread of its own, then
// uploaded on the render thread at the next render(). Posed space: Y up, feet
// at 0, height 1, centred on the axis in the first frame. The idle loop is
// baked per joint per frame and skinned in the vertex shader.
//
// Render thread, except wait(): call that before the module goes away (the
// app's shutdown), so no reading thread outlives it.
#pragma once
#include "core/base.h"
#include <memory>

struct ID3D11ShaderResourceView;

namespace gk::gfx {

class Renderer;

struct MeshShot {
    float yaw = 0;                    // radians; 0 faces the viewer
    float height = 1;                 // the hero's height on the target, px
    Point foot{};                     // its feet on the target, px from the top-left
    Color color{1, 1, 1, 1};          // lit: a tint on the mesh's own colours; flat: the colour
    bool flat = false;                // one colour (a chams look) instead of lit
    float wall = -1;                  // optional flat preview split in target pixels
    Color covered{};
    Color clear{};                    // the target where nothing is drawn (alpha 0)
    double time = 0;                  // seconds, for the idle loop
};

class Mesh {
public:
    Mesh();
    ~Mesh();
    Mesh(const Mesh&) = delete;

    enum class State { Empty, Loading, Ready, Failed };
    // Starts reading `path` (UTF-8). The path already loaded or loading is kept.
    void load(const char* path);
    State state() const;
    const char* status() const;       // its size, or why it failed
    float reach() const;              // the farthest vertex from the axis, first frame, of height 1
    // Draws into the mesh's own w x h px target and returns its view, or null
    // (not loaded yet, failed, or no device).
    ID3D11ShaderResourceView* render(Renderer& r, int w, int h, const MeshShot& s);
    void wait();                      // joins a read in progress

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

} // namespace gk::gfx
