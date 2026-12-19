// ui/profile.cpp - the menu's build cost (profile.h).
#include "ui/profile.h"
#include "ui/internal.h"
#include "core/clock.h"
#include <algorithm>
#include <cstdio>
#include <unordered_map>

namespace gk::ui::profile {
namespace {

// A recent average: about the last 30 frames it was built in.
constexpr double kKeep = 29.0 / 30.0;

struct Slot {
    Row row;
    void add(double us) {
        row.avg_us = row.frames ? row.avg_us * kKeep + us * (1 - kKeep) : us;
        row.max_us = std::max(row.max_us, us);
        ++row.frames;
    }
};

std::unordered_map<std::string, Slot> g_rows;
Total g_menu;
Draws g_draws;
std::string g_layers[gfx::kLayers];
double g_menu_at = 0, g_page_at = 0, g_card_at = 0;
std::string g_page;          // "Combat / Aim / General" while a page is built
std::string g_card;          // the open card's title
bool g_in_card = false;

// The key is built in one buffer kept between calls, so a row already seen
// costs no allocation.
Slot& slot(const std::string& page, const std::string& card) {
    static std::string key;
    key.assign(page).push_back('\x1f');
    key.append(card);
    auto it = g_rows.find(key);
    if (it == g_rows.end()) {
        it = g_rows.emplace(key, Slot{}).first;
        it->second.row.page = page;
        it->second.row.card = card;
    }
    return it->second;
}

double us_since(double at) { return (now() - at) * 1e6; }

} // namespace

std::vector<Row> rows() {
    std::vector<Row> out;
    out.reserve(g_rows.size());
    for (const auto& [k, s] : g_rows) out.push_back(s.row);
    std::sort(out.begin(), out.end(), [](const Row& a, const Row& b) { return a.avg_us > b.avg_us; });
    return out;
}

Total menu() { return g_menu; }

void window_layer(int layer, const std::string& owner, const std::string& title) {
    g_layers[layer].assign(owner).append(" / ").append(title);
}

void rendered(const gfx::Renderer::Stats& stats, size_t world) {
    using namespace detail;
    auto& d = g_draws;
    d.world = world;
    d.hud = stats.draws[kLayerHud];
    d.menu = stats.draws[kLayerMenu];
    d.total = stats.batches + world;
    d.overlays = 0;
    size_t count = 0;
    for (int i = kLayerMenu + 1; i < kLayerPopover; ++i) {
        if (!stats.draws[i]) continue;
        if (count == d.windows.size()) d.windows.emplace_back();
        d.windows[count].name = g_layers[i];
        d.windows[count++].calls = stats.draws[i];
    }
    d.windows.resize(count);
    for (int i = kLayerPopover; i < gfx::kLayers; ++i) d.overlays += stats.draws[i];
}

const Draws& draws() { return g_draws; }

void reset() {
    g_rows.clear();
    g_menu = {};
}

void begin_menu() { g_menu_at = now(); }

void end_menu() {
    const double us = us_since(g_menu_at);
    g_menu.avg_us = g_menu.frames ? g_menu.avg_us * kKeep + us * (1 - kKeep) : us;
    g_menu.max_us = std::max(g_menu.max_us, us);
    ++g_menu.frames;
}

void begin_page(const char* category, const char* page, const char* tab) {
    g_page.assign(category ? category : "").append(" / ").append(page ? page : "").append(" / ").append(tab ? tab : "");
    g_page_at = now();
}

void end_page() {
    if (g_in_card) end_card();
    if (g_page.empty()) return;
    slot(g_page, {}).add(us_since(g_page_at));
    g_page.clear();
}

void begin_card(const char* title) {
    if (g_in_card) end_card();
    if (g_page.empty()) return;   // a card outside a page (a popover's own)
    g_card.assign(title ? title : "");
    g_card_at = now();
    g_in_card = true;
}

void end_card() {
    if (!g_in_card) return;
    g_in_card = false;
    slot(g_page, g_card).add(us_since(g_card_at));
}

} // namespace gk::ui::profile
