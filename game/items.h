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
    uint16_t prop_first, prop_count;   // its numbers in properties()
    uint16_t part_first;               // the items it builds from in parts()
    uint8_t part_count;
    uint8_t broker_tier = 0;  // zero outside the Broker's offers
};

// One of an item's own numbers, as its VData gives it before anything scales
// it: a property that isn't 0.
struct Property {
    const char* name;      // "BonusBulletSpeedPercent"
    float value;           // 45
    const char* provides;  // the stat it adds to ("MODIFIER_VALUE_BONUS_BULLET_SPEED_PERCENT"); "" for none
    bool metres = false;   // VData's m suffix, also used for speeds in m/s
};

std::span<const Item> all();
// What an item's modifier does to a spirit hit that the stats don't say:
// a temporary resist change (the stat has it; a measured hit may not) or an
// immunity. Damage multipliers and reductions are read as the game sums
// them (game/modifier_values), never from this table.
enum class SpiritEffect { Resist, Immune };
struct SpiritRule {
    uint32_t item;
    // The modifier's client class; null: any of the item's modifiers but
    // its owner's own passive (a timed one, or one someone else applied).
    const char* modifier;
    SpiritEffect effect;
};
std::span<const SpiritRule> spirit_rules();
const Item* by_name(std::string_view name);
const Item* by_id(uint32_t id);

// Its numbers, in its VData's order.
std::span<const Property> properties(const Item& it);
// One of them by name; false when it has none of that name (or it is 0).
bool property(const Item& it, std::string_view name, float& out);
// The items it is built from (m_vecComponentItems), by id.
std::span<const uint32_t> parts(const Item& it);
// What buying `it` costs while holding `held`: its price less the price of
// each item it is built from that is held (the shop takes the part in).
int cost_with(const Item& it, const Item* const* held, int n);

// Whether `name` could be an item's internal name: lowercase letters, digits
// and '_', 1 to 63 of them. What goes into a console command passes this. Pure.
bool plausible_name(std::string_view name);

// The items `pawn` holds now, up to `max`: an item is an ability on the
// pawn, its entity a generic "citadel_item" whose subclass id is the item's
// id. Only those the client has an entity for (an enemy's may be missing). -1 when the pawn's abilities can't be read. Any
// thread that may read the game.
int held(uintptr_t pawn, const Item** out, int max);

} // namespace gk::game::items
