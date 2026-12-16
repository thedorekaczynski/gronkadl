// game/items.h - the shop's items (game/items.generated.h, written by
// tools/items.py from the game's own data) and the items a player holds.
//
// A held item is an ability on the pawn: its entity is a generic
// "citadel_item", and its subclass id (the engine's token of the item's
// name) is the item's id in the table.
#pragma once
#include <cstdint>
#include <span>
#include <string_view>

namespace gk::game::items {

enum class Slot : uint8_t { None, Weapon, Vitality, Spirit };
const char* slot_name(Slot s);   // "weapon", "vitality", "spirit", "none"

struct Item {
    const char* name;      // "upgrade_high_velocity_mag": what the shop's buyitem takes
    const char* display;   // "High-Velocity Rounds"; empty when the shop has no name for it
    uint32_t id;           // the engine's token for the name (properties::ability_id)
    uint8_t tier;          // 1..5; 0 for a template
    Slot slot;
    uint16_t cost;         // souls, the tier's price (an item built from one you hold costs the difference)
    bool active;           // pressed (or toggled), not passive
    bool sold;             // in the shop
    bool street_brawl;     // sold only in Street Brawl
};

std::span<const Item> all();
const Item* by_name(std::string_view name);
const Item* by_id(uint32_t id);

// Whether `name` could be an item's internal name: lowercase letters, digits
// and '_', 1 to 63 of them. What goes into a console command passes this. Pure.
bool plausible_name(std::string_view name);

// The items `pawn` holds now, up to `max`: an item is an ability on the
// pawn, its entity a generic "citadel_item" whose subclass id is the item's
// id. Only those the client has an entity for (an enemy's may be missing). -1 when the pawn's abilities can't be read. Any
// thread that may read the game.
int held(uintptr_t pawn, const Item** out, int max);

} // namespace gk::game::items
