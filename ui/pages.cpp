#include "ui/pages.h"
#include "ui/internal.h"
#include "ui/profile.h"
#include <algorithm>
#include <cstring>

namespace gk::ui {

namespace {
constinit Page* g_first = nullptr;
constinit int g_count = 0;
constinit uint64_t g_changes = 0;   // pages added or removed
}
constinit const char* g_drawing = nullptr;   // draw_pages: the page being drawn
const char* page_name() { return g_drawing ? g_drawing : ""; }

Page::Page(const char* c, const char* p, const char* t, void (*d)(), Icon i, int f, int o)
    : category(c), page(p), tab(t), draw(d), icon(i), flags(f), order(o) {
    // Appended, so registration order breaks ties in `order`.
    Page** at = &g_first;
    while (*at) at = &(*at)->next;
    *at = this;
    ++g_count;
    ++g_changes;
}
Page::~Page() {
    for (Page** at = &g_first; *at; at = &(*at)->next)
        if (*at == this) {
            *at = next;
            --g_count;
            ++g_changes;
            break;
        }
}
Page* Page::first() { return g_first; }
uint64_t page_changes() { return g_changes; }

} // namespace gk::ui

namespace gk::ui::detail {

namespace {
struct Known { const char* name; Icon icon; bool bottom, developer; };
constexpr Known kKnown[] = {
    {"Combat", Icon::aim, false, false},
    {"Visuals", Icon::eye, false, false},
    {"Heroes", Icon::user, false, false},
    {"Interface", Icon::display, false, false},
    {"Scripts", Icon::terminal, false, false},
    {"Developer", Icon::code, false, true},
    {"Settings", Icon::gear, true, false},
};

std::vector<CategoryInfo> build() {
    std::vector<CategoryInfo> out;
    for (const Known& k : kKnown) out.push_back({k.name, k.icon, k.bottom, k.developer, {}});
    std::vector<Page*> all;
    for (Page* p = Page::first(); p; p = p->next) all.push_back(p);
    std::stable_sort(all.begin(), all.end(), [](Page* a, Page* b) { return a->order < b->order; });
    for (Page* p : all) {
        auto cat = std::find_if(out.begin(), out.end(), [&](const CategoryInfo& c) { return !strcmp(c.name, p->category); });
        if (cat == out.end()) { out.push_back({p->category, Icon::circle, false, false, {}}); cat = out.end() - 1; }
        auto page = std::find_if(cat->pages.begin(), cat->pages.end(), [&](const PageInfo& i) { return !strcmp(i.name, p->page); });
        if (page == cat->pages.end()) { cat->pages.push_back({p->page, p->icon, p->order, {}}); page = cat->pages.end() - 1; }
        if (page->icon == Icon::None) page->icon = p->icon;
        if (!page->section) page->section = p->section;
        if (!page->pinned) page->pinned = p->pinned;
        auto tab = std::find_if(page->tabs.begin(), page->tabs.end(), [&](const TabInfo& t) { return !strcmp(t.name, p->tab); });
        if (tab == page->tabs.end()) page->tabs.push_back({p->tab, p->flags});
        else tab->flags |= p->flags;
    }
    std::erase_if(out, [](const CategoryInfo& c) { return c.pages.empty(); });
    return out;
}
} // namespace

namespace {
std::vector<CategoryInfo> g_tree;
uint64_t g_built_at = ~0ull;   // page_changes() when g_tree was built
uint64_t g_version = 0;
} // namespace

const std::vector<CategoryInfo>& categories() {
    if (g_built_at != page_changes()) {
        g_tree = build();
        g_built_at = page_changes();
        ++g_version;
    }
    return g_tree;
}

uint64_t tree_version() {
    categories();
    return g_version;
}

void draw_pages(const char* category, const char* page, const char* tab) {
    std::vector<Page*> list;
    for (Page* p = Page::first(); p; p = p->next)
        if (!strcmp(p->category, category) && !strcmp(p->page, page) && !strcmp(p->tab, tab)) list.push_back(p);
    std::stable_sort(list.begin(), list.end(), [](Page* a, Page* b) { return a->order < b->order; });
    profile::begin_page(category, page, tab);
    for (Page* p : list) {
        push_id(p->page);
        push_id(p->tab);
        g_drawing = p->page;
        p->draw();
        g_drawing = nullptr;
        flush_label();
        g.force_col = -1;   // a page's column choice ends with it
        pop_id();
        pop_id();
    }
    profile::end_page();
}

} // namespace gk::ui::detail
