#pragma once
// game/orders - whether an ability can be cast now, by client.dll's own
// check of it.
//
// One function in the client answers it for any ability: it returns an
// ECitadelAbilityOrder, Success or the reason the cast would be refused. In
// its order it checks:
//   - trained (m_nUpgradeInfo), hidden, passive;
//   - the ability resource its cost needs, a charge, a place to put it when
//     the ability targets a position;
//   - its owner's states: stunned, asleep, disarmed, silenced, holding the
//     idol, muted, movement abilities silenced, rooted, chained; and busy
//     while another of its abilities that blocks the others channels or is
//     in its cast or post-cast delay;
//   - its own cast delay (m_bInCastDelay), then its cooldown and charges.
// A toggle that is on (m_bToggleState) passes, to be turned off. Each class
// answers its own parts (charges, the resource, passive) through its own
// virtual functions.
//
// It is the base of a virtual function, and about 150 classes put their own
// rules in front of it: Djinn's Mark isn't active until its marks are on
// someone (m_bHasVictims), Refresher has nothing to refresh, a melee or a
// zipline has its own. So the check is called through the ability's own
// vtable, at the slot whose base entry is this function or one jump to it,
// and each class's rules come with it.
//
// Not checked there: a target (range, line of sight, a hero under the
// crosshair) and stamina. Callers check those.
//
// Found by shape from the schema's offsets: the one function that reads
// m_flPostCastDelayEndTime, m_bInCastDelay, m_bToggleState, m_eAbilitySlot
// and the trained bits of m_nUpgradeInfo, and returns NotLearned and
// NoCharges. The reasons' numbers and names come from the game's enum
// (game/enums).
#include "core/mem.h"
#include <cstddef>
#include <cstdint>

namespace gk::game::orders {

constexpr int kUnknown = -1;   // not asked: the check isn't found, the ability is unreadable, or the call failed
constexpr int kSuccess = 0;

// Where the check reads its fields, and the two reasons it is matched by.
struct Shape {
    int upgrade_info = 0, in_cast_delay = 0, toggle = 0, slot = 0, post_cast_end = 0;
    int not_learned = 0, no_charges = 0;
};
struct Found {
    uintptr_t fn = 0;
    int slot = -1;   // its virtual in C_CitadelBaseAbility's vtable; -1 when not found
    char why[192] = "";
    explicit operator bool() const { return fn != 0; }
};
// Over any image (the tests run it on the installed client.dll mapped as
// data).
Found locate(mem::Module image, const Shape& shape);
// The shape from the schema and the enum, as the running client has them.
Shape shape();

// Worker, once client.dll, the schema and the enums are in.
void find(mem::Module client);
bool searched();
bool usable();
const char* status();   // where it was found, or why not; stable text

// The game's answer for `ability` (a C_CitadelBaseAbility): kSuccess when
// it can be cast now, else the reason; kUnknown when it can't be asked.
// Game thread, guarded.
int check(uintptr_t ability);

// The reason's name in the game's enum, without "ECitadelAbilityOrder_" and
// "Invalid_" ("InCooldown", "Silenced"); "Success"; null when unknown.
const char* name(int code);
// In plain words for the menu, lowercase: "in cooldown", "silenced",
// "ready"; "unknown" when it can't be said. Written into `out`.
const char* words(int code, char* out, size_t n);
// The same from the enumerator's name ("Invalid_InCooldown"). Pure.
const char* words_of(const char* name, char* out, size_t n);

// Your own four slots as the check answers them, for the scripts' thread:
// asked on the game thread four times a second while scripts want them
// (want() within the last second).
struct Yours {
    uint32_t handle[4]{};   // the ability each answer is for
    int code[4] = {kUnknown, kUnknown, kUnknown, kUnknown};
    double time = 0;        // when asked (core/clock); 0 never
};
void want();
const Yours& for_scripts();   // its one reader: the scripts' thread

} // namespace gk::game::orders
