#include "game/protobuf.h"
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <cstring>

namespace gk::game::pb {
namespace {

// A varint at p (at most 10 bytes, inside [p, end)); null when malformed.
const uint8_t* varint(const uint8_t* p, const uint8_t* end, uint64_t& out) {
    uint64_t v = 0;
    for (int shift = 0; shift < 70 && p < end; shift += 7) {
        const uint8_t b = *p++;
        if (shift == 63 && b > 1) return nullptr;   // only one bit fits in byte ten
        v |= (uint64_t)(b & 0x7F) << shift;
        if (!(b & 0x80)) {
            out = v;
            return p;
        }
    }
    return nullptr;
}

bool is(const Field& f, const char* s) {
    const size_t n = strlen(s);
    return f.wire == Wire::Len && f.size == n && memcmp(f.data, s, n) == 0;
}

// The name (field 1) of a nested descriptor message.
bool named(const Field& f, const char* name) {
    Field n;
    return f.wire == Wire::Len && find(f.data, f.size, 1, n) && is(n, name);
}

// The descriptor of message `path`: a top-level message's name, or
// "Outer.Inner" for one nested inside it, any depth.
bool message_descriptor(const File& f, const char* path, Field& out) {
    if (!f || !path) return false;
    const uint8_t* data = f.data;
    size_t size = f.size;
    uint32_t number = 4;   // FileDescriptorProto.message_type, then DescriptorProto.nested_type (3)
    for (const char* part = path;;) {
        const char* dot = strchr(part, '.');
        const size_t n = dot ? (size_t)(dot - part) : strlen(part);
        char name[128];
        if (n == 0 || n >= sizeof name) return false;
        memcpy(name, part, n);
        name[n] = 0;
        Reader r(data, size);
        Field m;
        bool got = false;
        while (r.next(m))
            if (m.number == number && named(m, name)) {
                got = true;
                break;
            }
        if (!got) return false;
        if (!dot) {
            out = m;
            return true;
        }
        data = m.data;
        size = m.size;
        number = 3;
        part = dot + 1;
    }
}

} // namespace

bool Writer::raw(uint64_t v) {
    uint8_t buf[10];
    int n = 0;
    do {
        buf[n] = (uint8_t)(v & 0x7F);
        v >>= 7;
        if (v) buf[n] |= 0x80;
        ++n;
    } while (v);
    if (!ok_ || !p_ || end_ - p_ < n) return ok_ = false;
    memcpy(p_, buf, n);
    p_ += n;
    return true;
}

bool Writer::tag(uint32_t number, Wire w) {
    if (number == 0 || number > 0x1FFFFFFF) return ok_ = false;
    return raw((uint64_t)number << 3 | (uint64_t)w);
}

bool Writer::varint(uint32_t number, uint64_t v) {
    uint8_t* at = p_;
    if (tag(number, Wire::Varint) && raw(v)) return true;
    p_ = at;   // no half-written field
    return ok_ = false;
}

bool Writer::f32(uint32_t number, float v) {
    uint8_t* at = p_;
    if (tag(number, Wire::I32) && end_ - p_ >= 4) {
        memcpy(p_, &v, 4);
        p_ += 4;
        return true;
    }
    p_ = at;
    return ok_ = false;
}

bool Writer::bytes(uint32_t number, const uint8_t* data, size_t size) {
    uint8_t* at = p_;
    if ((data || !size) && size <= 0x7FFFFFFF && tag(number, Wire::Len) && raw(size) && (size_t)(end_ - p_) >= size) {
        if (size) memcpy(p_, data, size);
        p_ += size;
        return true;
    }
    p_ = at;
    return ok_ = false;
}

bool Writer::vec(uint32_t number, V3 v) {
    uint8_t buf[16];
    Writer w(buf, sizeof buf);
    w.f32(1, v.x);
    w.f32(2, v.y);
    w.f32(3, v.z);
    if (!w.ok()) return ok_ = false;
    return bytes(number, w.data(), w.size());
}

float Field::f32() const {
    const uint32_t u = (uint32_t)value;
    float v;
    memcpy(&v, &u, 4);
    return v;
}

double Field::f64() const {
    double v;
    memcpy(&v, &value, 8);
    return v;
}

bool Reader::next(Field& f) {
    if (bad_ || p_ == end_) return false;
    uint64_t tag = 0;
    const uint8_t* p = varint(p_, end_, tag);
    f = Field{};
    if (!p || (tag >> 3) == 0 || (tag >> 3) > 0x1FFFFFFF) {
        bad_ = true;
        return false;
    }
    f.number = (uint32_t)(tag >> 3);
    f.wire = (Wire)(tag & 7);
    switch (f.wire) {
    case Wire::Varint:
        p = varint(p, end_, f.value);
        break;
    case Wire::I64:
        if (end_ - p < 8) p = nullptr;
        else { memcpy(&f.value, p, 8); p += 8; }
        break;
    case Wire::I32:
        if (end_ - p < 4) p = nullptr;
        else { uint32_t v; memcpy(&v, p, 4); f.value = v; p += 4; }
        break;
    case Wire::Len: {
        uint64_t n = 0;
        p = varint(p, end_, n);
        if (p && n <= UINT32_MAX && n <= (uint64_t)(end_ - p)) {
            f.data = p;
            f.size = (uint32_t)n;
            f.value = n;
            p += n;
        } else {
            p = nullptr;
        }
        break;
    }
    default: p = nullptr;   // groups (3, 4) aren't used by the game's messages
    }
    if (!p) {
        bad_ = true;
        return false;
    }
    p_ = p;
    return true;
}

bool valid(const uint8_t* data, size_t size) {
    Reader r(data, size);
    Field f;
    while (r.next(f)) {}
    return !r.bad();
}

bool find(const uint8_t* data, size_t size, uint32_t number, Field& out) {
    Reader r(data, size);
    Field f;
    Field last;
    while (r.next(f))
        if (f.number == number) last = f;
    if (!last.number || r.bad()) return false;
    out = last;
    return true;
}

bool vec(const Field& f, V3& out) {
    if (f.wire != Wire::Len) return false;
    V3 v{};
    Reader r(f.data, f.size);
    Field c;
    while (r.next(c)) {
        if (c.number > 3) continue;
        if (c.wire != Wire::I32 || !std::isfinite(c.f32())) return false;
        if (c.number == 1) v.x = c.f32();
        else if (c.number == 2) v.y = c.f32();
        else if (c.number == 3) v.z = c.f32();
    }
    if (r.bad()) return false;
    out = v;
    return true;
}

void text(const Field& f, char* out, size_t n) {
    if (!out || n == 0) return;
    const size_t k = f.wire == Wire::Len ? (f.size < n - 1 ? f.size : n - 1) : 0;
    if (k) memcpy(out, f.data, k);
    out[k] = 0;
}

File file(mem::Module m, const char* name, const char** why) {
    const auto fail = [&](const char* w) {
        if (why) *why = w;
        return File{};
    };
    const size_t n = name ? strlen(name) : 0;
    if (!m) return fail("no image");
    if (n == 0 || n > 120) return fail("no file name");
    // The name as a string of its own: a zero on each side (the descriptor
    // also holds it, but not between zeros).
    bool malformed = false;
    uint8_t key[128];
    key[0] = 0;
    memcpy(key + 1, name, n);
    key[n + 1] = 0;
    for (uintptr_t at = mem::find_bytes(m, key, n + 2); at; at = mem::find_bytes(m, key, n + 2, at + 1)) {
        uintptr_t slots[8];
        const int k = mem::pointers_to(m, at + 1, slots, 8);
        for (int i = 0; i < k && i < 8; ++i) {
            // DescriptorTable: {bool, bool, int size, descriptor, filename, ...}.
            const uintptr_t table = slots[i] - 0x10;
            const int32_t size = mem::rv<int32_t>(table + 4);
            const uintptr_t data = mem::image_address(m, mem::rv<uintptr_t>(table + 8));
            if (size <= (int32_t)n + 2 || size > (1 << 22) || !data || data + size > m.base + m.size) continue;
            // It begins with its own name: field 1, then the name.
            uint8_t head[128];
            if (!mem::read(data, head, n + 2) || head[0] != 0x0A || head[1] != n || memcmp(head + 2, name, n) != 0)
                continue;
            File f{(const uint8_t*)data, (uint32_t)size};
            if (!valid(f.data, f.size)) { malformed = true; continue; }
            if (why) *why = nullptr;
            return f;
        }
    }
    return fail(malformed ? "its descriptor doesn't read as protobuf" : "no descriptor table names the file");
}

uint32_t field(const File& f, const char* message, const char* name) {
    Field m;
    if (!message_descriptor(f, message, m)) return 0;
    Reader q(m.data, m.size);
    Field d;
    while (q.next(d)) {
        if (d.number != 2 || !named(d, name)) continue;   // DescriptorProto.field
        Field num;
        if (find(d.data, d.size, 3, num) && num.wire == Wire::Varint) return (uint32_t)num.value;
    }
    return 0;
}

bool enum_value(const File& f, const char* enum_name, const char* value, int& out) {
    if (!f) return false;
    Reader r(f.data, f.size);
    Field e;
    while (r.next(e)) {
        if (e.number != 5 || !named(e, enum_name)) continue;   // FileDescriptorProto.enum_type
        Reader q(e.data, e.size);
        Field v;
        while (q.next(v)) {
            if (v.number != 2 || !named(v, value)) continue;   // EnumDescriptorProto.value
            Field num;
            if (!find(v.data, v.size, 2, num) || num.wire != Wire::Varint) return false;
            out = num.i32();
            return true;
        }
        return false;
    }
    return false;
}

void describe(const File& f, const char* message, const uint8_t* data, size_t size, char* out, size_t n) {
    if (!out || n == 0) return;
    out[0] = 0;
    // The message's descriptor.
    Field desc{};
    const bool have = message_descriptor(f, message, desc);
    size_t used = 0;
    const auto put = [&](const char* fmt, auto... a) {
        if (used >= n - 1) return;
        const int w = snprintf(out + used, n - used, fmt, a...);
        if (w > 0) used = std::min(n - 1, used + (size_t)w);
    };
    Reader r(data, size);
    Field v;
    while (r.next(v)) {
        // Its name and type from the descriptor.
        char nm[48] = "";
        char tn[48] = "";
        int type = 0;
        if (have) {
            Reader q(desc.data, desc.size);
            Field d;
            while (q.next(d)) {
                if (d.number != 2 || d.wire != Wire::Len) continue;
                Field num;
                if (!find(d.data, d.size, 3, num) || num.value != v.number) continue;
                Field x;
                if (find(d.data, d.size, 1, x)) text(x, nm, sizeof nm);
                if (find(d.data, d.size, 5, x)) type = (int)x.value;
                if (find(d.data, d.size, 6, x)) text(x, tn, sizeof tn);
                break;
            }
        }
        if (used) put(", ");
        if (*nm) put("%s ", nm);
        else put("#%u ", v.number);
        const bool is_vec = strstr(tn, "CMsgVector") || strstr(tn, "CMsgQAngle");
        V3 p{};
        // A packed numeric field carries bytes. Its length is not a scalar.
        if (v.wire == Wire::Len && type != 9 && type != 11 && type != 12) type = 0;
        switch (type) {
        case 1: put("%.2f", v.f64()); break;                                       // double
        case 2: put("%.2f", v.f32()); break;                                       // float
        case 8: put("%s", v.on() ? "true" : "false"); break;                       // bool
        case 9: { char s[64]; text(v, s, sizeof s); put("\"%s\"", s); break; }     // string
        case 11:                                                                    // message
            if (is_vec && vec(v, p)) put("(%.1f %.1f %.1f)", p.x, p.y, p.z);
            else put("{%u bytes}", v.size);
            break;
        case 12: put("<%u bytes>", v.size); break;                                  // bytes
        case 7: put("0x%X", (unsigned)v.value); break;                              // fixed32: a handle
        case 17: case 18: put("%lld", (long long)v.zigzag()); break;               // sint32, sint64
        case 3: case 5: case 14: case 15: case 16:                                 // int64, int32, enum, sfixed
            put("%lld", type == 5 || type == 14 || type == 15 ? (long long)v.i32() : (long long)v.value);
            break;
        default:
            if (v.wire == Wire::Len) put("<%u bytes>", v.size);
            else put("%llu", (unsigned long long)v.value);
        }
    }
    if (r.bad()) put("%s(malformed)", used ? " " : "");
}

} // namespace gk::game::pb
