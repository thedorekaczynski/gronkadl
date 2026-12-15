// ui/pages.h - the menu's tree, built from the Page registrations.
#pragma once
#include "ui/ui.h"
#include <vector>

namespace gk::ui::detail {

struct TabInfo { const char* name; int flags; };
struct PageInfo {
    const char* name;
    Icon icon;
    int order;
    std::vector<TabInfo> tabs;
    const char* section = nullptr;
    bool (*pinned)(const char* page) = nullptr;
    bool is_pinned() const { return pinned && pinned(name); }
};
struct CategoryInfo {
    const char* name;
    Icon icon;
    bool bottom;          // drawn at the foot of the rail (Settings)
    bool developer;       // hidden unless menu.developer
    std::vector<PageInfo> pages;
};

// The tree, rebuilt after a page comes or goes (pages made at run time: a
// script's). Hold no reference to it across a frame.
const std::vector<CategoryInfo>& categories();
// Grows whenever the tree was rebuilt: the shell re-finds where it is by name.
uint64_t tree_version();
// Draws every Page registered at (category, page, tab), in order.
void draw_pages(const char* category, const char* page, const char* tab);

} // namespace gk::ui::detail
