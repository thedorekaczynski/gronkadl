// game/enums.h - the game's enum values, resolved by name in the running
// client, the way game/schema.h resolves field offsets.
//
// A modifier state, a modifier value, a button: each is a number the game can
// renumber in any update (a new state inserted in the middle shifts every one
// after it). Compiled in from a dump, they read the wrong bit after such an
// update until someone regenerates. Here:
//
//   inline enums::Value scoped{"MODIFIER_STATE_", "SCOPED", 127};
//   if (states.has(scoped)) ...
//
// The number is the value in the build we last checked against; gk_tests
// fails when the installed client disagrees, and in the game the value is
// read from the client's own enumerator records:
//   - same       nothing to say;
//   - moved      the game's number is used, and the log says from what to what;
//   - missing    the name is gone: the log names it, and has() is false for it.
// If the records can't be found at all, every value keeps its checked number
// and the log says so once.
//
// The records: the schema registers an enum as an array of enumerators,
// stride 0x20, a pointer to the name at +0x00 and the int64 value at +0x08.
// They're found from the names: every string with the prefix, then every
// pointer to one of them, then the one contiguous run of records.
//
// Enumerators with no prefix of their own ("Connected") are named through
// their enum instead: a prefix ending in "::" is the enum's name,
//
//   inline enums::Value connected{"PlayerConnectedState::", "Connected", 0};
//
// and the enum's own record (its name at +0x00, the count at +0x14, the
// enumerators at +0x18) says where they are.
#pragma once
#include "core/mem.h"
#include "game/schema.h"
#include <cstdint>
#include <vector>

namespace gk::game::enums {

using schema::State;
using schema::Status;

class Value {
public:
    // `prefix` + `name` is the enumerator: "MODIFIER_STATE_" + "SCOPED".
    // A `checked` value past 32 bits (a button, IN_ABILITY_HELD = 1 << 42)
    // makes it a wide one: read it with wide().
    Value(const char* prefix, const char* name, int64_t checked);
    Value(const Value&) = delete;
    Value& operator=(const Value&) = delete;

    int get() const { return (int)value_; }
    operator int() const { return (int)value_; }
    int64_t wide() const { return value_; }
    const char* prefix() const { return prefix_; }
    const char* name() const { return name_; }
    int64_t checked() const { return checked_; }
    State state() const { return state_; }
    bool usable() const { return state_ != State::Missing; }

    Value* next() const { return next_; }
    static Value* first();

private:
    friend struct Resolver;
    const char* prefix_;
    const char* name_;
    int64_t checked_;
    int64_t value_;
    State state_ = State::Dumped;
    Value* next_ = nullptr;
};

// Every enumerator with one prefix, as an image holds them.
struct Entry {
    char name[64];       // without the prefix: "SCOPED"
    int64_t value;
};
struct Table {
    std::vector<Entry> entries;
    bool ok = false;
    const char* why = "";
    const Entry* find(const char* name) const;
};
// Reads the table from an image: the running client, or the installed one
// mapped as data (its pointers then hold the preferred base; both work).
// Pure over memory; any thread.
Table read(mem::Module image, const char* prefix);

// Worker: resolves every Value from client.dll. NotYet until it's loaded;
// Done once every Value has a verdict; Unavailable when no table was found.
Status resolve();
void reset();

// The game's name for `value` in a table resolve() read (every enumerator
// of a prefix some Value uses, not only the declared ones); null when
// unknown. For people reading: the Developer page. Any thread after Done.
const char* name(const char* prefix, int64_t value);

struct Summary { int total, resolved, moved, missing; Status status; };
Summary summary();

} // namespace gk::game::enums
