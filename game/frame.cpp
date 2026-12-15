#include "game/frame.h"
#include "game/view.h"
#include "platform/events.h"

namespace gk::game {
namespace {
Frame g_frame;
World g_empty;
const World* g_fake_world = nullptr;
Matrix g_fake_matrix{};

void on_frame(const ev::Frame& e) {
    g_frame.screen = {e.width, e.height};
    g_frame.time = e.time;
    view::set_screen(g_frame.screen);
    if (g_fake_world) {
        g_frame.world = g_fake_world;
        g_frame.matrix = g_fake_matrix;
        g_frame.view = true;
        return;
    }
    g_frame.world = &world::for_render();
    g_frame.view = view::matrix(g_frame.matrix);
}
GK_SUBSCRIBE(ev::frame, on_frame, ev::order::first);
} // namespace

const Frame& frame() {
    if (!g_frame.world) g_frame.world = &g_empty;
    return g_frame;
}

void fake_frame(const World* world, const Matrix* matrix) {
    g_fake_world = world;
    if (matrix) g_fake_matrix = *matrix;
}

} // namespace gk::game
