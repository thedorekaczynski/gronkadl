#include "game/items.h"
#include "core/mem.h"
#include "game/abilities.h"
#include "game/fields.h"
#include "game/items.generated.h"
#include <algorithm>
#include <cstring>

namespace gk::game::items {

const char* slot_name(Slot s) {
    switch (s) {
    case Slot::Weapon: return "weapon";
    case Slot::Vitality: return "vitality";
    case Slot::Spirit: return "spirit";
    default: return "none";
    }
}

std::span<const Item> all() { return kItems; }
std::span<const SpiritRule> spirit_rules() { return {kSpiritRules, (size_t)kSpiritRuleCount}; }

const Item* by_name(std::string_view name) {
    for (const Item& i : kItems)
        if (name == i.name) return &i;
    return nullptr;
}

const Item* by_id(uint32_t id) {
    if (!id) return nullptr;
    for (const Item& i : kItems)
        if (i.id == id) return &i;
    return nullptr;
}

std::span<const Property> properties(const Item& it) {
    return std::span<const Property>(kProperties).subspan(it.prop_first, it.prop_count);
}

bool property(const Item& it, std::string_view name, float& out) {
    for (const Property& p : properties(it))
        if (name == p.name) {
            out = p.value;
            return true;
        }
    return false;
}

std::span<const uint32_t> parts(const Item& it) {
    return std::span<const uint32_t>(kParts).subspan(it.part_first, it.part_count);
}

int cost_with(const Item& it, const Item* const* held, int n) {
    int cost = it.cost;
    for (const uint32_t part : parts(it))
        for (int i = 0; i < n; ++i)
            if (held[i] && held[i]->id == part) {
                cost -= held[i]->cost;
                break;
            }
    return std::max(cost, 0);
}

bool plausible_name(std::string_view name) {
    if (name.empty() || name.size() > 63) return false;
    return std::all_of(name.begin(), name.end(),
                       [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

int held(uintptr_t pawn, const Item** out, int max) {
    abilities::Held all[abilities::kMax];
    const int count = pawn ? abilities::list(pawn, all, abilities::kMax) : 0;
    if (count <= 0) return -1;   // a hero always holds its own abilities: none means unreadable
    const bool by_subclass = fields::weapon::subclass.usable();
    int n = 0;
    for (int i = 0; i < count; ++i) {
        // An item's entity is a generic "citadel_item"; which item it is, is
        // its subclass: the token of the item's name, the table's id.
        const Item* it = by_subclass ? by_id(mem::rv<uint32_t>(all[i].entity + fields::weapon::subclass)) : nullptr;
        if (!it) it = by_name(all[i].name);
        if (it && out && n < max) out[n++] = it;
    }
    return n;
}

} // namespace gk::game::items
