// game/schema.h - field offsets, resolved at runtime from the game's own
// schema system, by class and field name.
//
// Offsets compiled in from a dump go stale with every game update. Here the
// offset is looked up by name in the running game:
//
//   inline schema::Offset health{"C_BaseEntity", "m_iHealth", 0x354};
//   int hp = mem::rv<int>(pawn + health);
//
// The number is the offset in the dump we built against. It is the value until
// the lookup finishes, and the lookup is compared with it:
//   - same       nothing to say;
//   - moved      the runtime offset is used, and the log says from where to where;
//   - missing    the field was renamed or removed: the log names it, and the
//                part of the game layer that needs it stays off (state() says).
// If the schema system can't be walked at all (its layout changed), every
// offset keeps its dumped value and the log says so once: no worse than a
// compiled-in dump.
//
// Inherited fields are found through the base classes, so a field can be
// declared on the class the code reads it from.
#pragma once

namespace gk::game::schema {

enum class State : unsigned char { Dumped, Resolved, Moved, Missing };

class Offset {
public:
    // A field, `cls::field`, in `module`'s type scope; with `field` null, the
    // class's size (see Size below).
    Offset(const char* cls, const char* field, int dumped, const char* module = "client.dll");
    Offset(const Offset&) = delete;
    Offset& operator=(const Offset&) = delete;

    int get() const { return value_; }
    operator int() const { return value_; }
    const char* cls() const { return cls_; }
    const char* field() const { return field_; }   // null: the class's size
    const char* module() const { return module_; }
    int dumped() const { return dumped_; }
    State state() const { return state_; }
    bool usable() const { return state_ != State::Missing; }

    Offset* next() const { return next_; }
    static Offset* first();

private:
    friend struct Resolver;
    const char* cls_;
    const char* field_;
    const char* module_;
    int dumped_;
    int value_;
    State state_ = State::Dumped;
    Offset* next_ = nullptr;
};

// The size of a class, resolved the same way.
struct Size : Offset {
    Size(const char* cls, int dumped, const char* module = "client.dll") : Offset(cls, nullptr, dumped, module) {}
};

enum class Status { NotYet, Done, Unavailable };
// Resolves every client.dll Offset, on the worker. NotYet while the schema
// system or the client's type scope isn't there (keep calling); Done once
// every offset has a verdict; Unavailable when the schema system can't be
// walked (dumped values stay). Cheap after Done.
Status resolve();
// The same for the Offsets of another module, which may load late or never
// (server.dll is there only while this process hosts the match): NotYet
// until its type scope is, then Done or Unavailable. Until Done its offsets
// hold their dumped values: code reading that module waits for Done.
Status resolve_module(const char* module);
// Forget the verdicts: the next resolve() looks everything up again.
void reset();

struct Summary { int total, resolved, moved, missing; Status status; };
Summary summary();
Summary summary(const char* module);

} // namespace gk::game::schema
