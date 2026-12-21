#pragma once
#include "core/base.h"
#include <atomic>
#include <functional>
#include <memory>
#include <string_view>
#include <string>
#include <vector>

namespace gk::ui {

// Requests may come from a worker. Geometry and stacking belong to the render thread.
// A pinnable window gets a pin button; pinned, it stays on screen with the
// menu closed, drawn as it is and ignoring the mouse, until unpinned or
// closed.
struct Window {
    std::atomic<bool> open{false}, raise{false}, pinned{false};
    bool pinnable = false;
    void show(bool visible = true) {
        open = visible;
        raise = visible;
        if (!visible) pinned = false;
    }
    Rect bounds{};
    Point grab{}, preferred{460, 340}, resize_from{};
    float scroll = 0, overflow = 0;
    bool minimized = false;
    uint64_t order = 0;
};

// Submit each frame before draw_menu. The owner keeps the state alive through end().
void window(Window& state, const char* owner, const char* title, std::function<void()> body);
bool window_covers(Point p);
void draw_windows();

using LogLines = std::shared_ptr<const std::vector<std::string>>;
struct LogView {
    // Row slices borrow from this immutable snapshot, never from the producer.
    struct Row { std::string_view text; float top; Color ink; bool first; };
    LogLines source;
    std::vector<Row> rows;
    float width = -1, line_height = 0, height = 0, scale = 0;
    int font = -1;
    Color ink{};
    char filter[80]{};
    float offset = 0, grab = 0;
    std::string newest;
};
void log_view(LogView& state, const LogLines& lines, const char* empty, Window* pop_out = nullptr);

} // namespace gk::ui
