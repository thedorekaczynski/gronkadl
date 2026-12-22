#pragma once
// game/protobuf - the protobuf wire format, and the game's own .proto files
// as its DLLs embed them.
//
// The game's network messages are protobuf messages (the library's 3.21.8,
// linked into each DLL). On the wire a message is its fields in turn: a tag
// (the field's number and wire type), then a varint, 8 or 4 fixed bytes, or
// a length and that many bytes (a string, bytes, a nested message, a packed
// repeat). Reader walks them in place; nothing is allocated.
//
// Field numbers and message ids come from the game's own descriptors:
// generated code keeps each .proto file as its serialized
// FileDescriptorProto, with its size, in a DescriptorTable that also points
// at the file's name ({bool, bool, int size, const char* descriptor,
// const char* filename, ...}). Each is looked up at runtime by name, so a
// field the game renumbers is followed.
#include "core/base.h"
#include "core/mem.h"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace gk::game::pb {

enum class Wire : uint8_t { Varint = 0, I64 = 1, Len = 2, I32 = 5 };

struct Field {
    uint32_t number = 0;
    Wire wire = Wire::Varint;
    uint64_t value = 0;              // a varint, or the fixed bytes as an integer
    const uint8_t* data = nullptr;   // Len: its bytes
    uint32_t size = 0;
    float f32() const;               // I32 read as a float
    double f64() const;              // I64 read as a double
    int32_t i32() const { return (int32_t)(uint32_t)value; }   // int32: negatives are sign-extended varints
    int64_t i64() const { return (int64_t)value; }
    uint32_t u32() const { return (uint32_t)value; }
    bool on() const { return value != 0; }
    int64_t zigzag() const { return (int64_t)(value >> 1) ^ -(int64_t)(value & 1); }   // sint32, sint64
};

// A message's fields in order.
class Reader {
public:
    Reader(const uint8_t* data, size_t size) : p_(data), end_(data ? data + size : nullptr), bad_(!data && size != 0) {}
    // The next field; false at the end, or at a malformed one (then bad()).
    bool next(Field& f);
    bool bad() const { return bad_; }
    bool done() const { return p_ == end_; }

private:
    const uint8_t* p_;
    const uint8_t* end_;
    bool bad_ = false;
};

// Whether the whole message reads as well-formed fields.
bool valid(const uint8_t* data, size_t size);
// The last field `number` (as protobuf parses, a later value of a scalar
// wins); false when the message has none or is malformed.
bool find(const uint8_t* data, size_t size, uint32_t number, Field& out);
// A CMsgVector or CMsgQAngle (x, y, z as fields 1, 2, 3, floats; an absent
// one is 0). False unless `f` is a well-formed nested message.
bool vec(const Field& f, V3& out);
// A string field's text, cut to fit `out` (always terminated).
void text(const Field& f, char* out, size_t n);

// ---- the game's .proto files ----

struct File {
    const uint8_t* data = nullptr;
    uint32_t size = 0;
    explicit operator bool() const { return data != nullptr; }
};
// File is a borrowed view. Keep a private copy for readers that can still
// run during client shutdown, when the image containing the table is gone.
class StoredFile {
public:
    void assign(File f) {
        bytes_.clear();
        if (!f || !f.size) return;
        bytes_.resize(f.size);
        if (!mem::read((uintptr_t)f.data, bytes_.data(), f.size)) bytes_.clear();
    }
    File view() const {
        return bytes_.empty() ? File{} : File{bytes_.data(), (uint32_t)bytes_.size()};
    }
private:
    std::vector<uint8_t> bytes_;
};
// The file `name` ("citadel_gameevents.proto") as `image` embeds it; empty
// with `why` set when it isn't found. Also on an image mapped as data (the
// tests).
File file(mem::Module image, const char* name, const char** why = nullptr);
// The number of `field` in the message `message` (a top-level message's
// name, or "Outer.Inner" for one nested in it); 0 when there is no such
// field.
uint32_t field(const File& f, const char* message, const char* field);
// The value of `value` in the top-level enum `enum_name`; false when there
// is none.
bool enum_value(const File& f, const char* enum_name, const char* value, int& out);
// A message of the file in words: "name value" for each field, by the
// descriptor's names and types (a vector as three numbers, a nested
// message as its size); a field the descriptor doesn't name by number.
// For the Developer page.
void describe(const File& f, const char* message, const uint8_t* data, size_t size, char* out, size_t n);

} // namespace gk::game::pb
